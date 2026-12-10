#include "UI/McpTools.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QImageReader>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <QLinearGradient>
#include <QUndoStack>
#include <cmath>
#include <random>
#include <functional>

#include <QSet>
#include <QTransform>
#include <map>

#include "Audio/AudioClip.h"
#include "Core/Exporter.h"
#include "Core/Settings.h"
#include "Core/SvgExport.h"
#include "Core/VideoExport.h"
#include "Drawing/BrushEngine.h"
#include "Graphics/Compositor.h"
#include "Scene/Document.h"
#include "Scene/Property.h"
#include "Scene/TextContent.h"
#include "UI/EditorSession.h"
#include "UI/MainWindow.h"

namespace mynd {
using mcp::ToolResult;

QString mcpSafeOutputPath(const QString& outputDir, const QString& name, QString* error) {
    const QString n = name.trimmed();
    if (n.isEmpty() || n.contains('/') || n.contains('\\') || n.contains("..") || n.contains(':') || n.startsWith('.')) {
        if (error) *error = "Use a plain file name (no folders or '..'); files are written to the MyndFrame AI output folder.";
        return {};
    }
    QDir d(outputDir);
    if (!d.exists() && !QDir().mkpath(outputDir)) { if (error) *error = "Cannot create the output folder."; return {}; }
    return d.filePath(n);
}

namespace {

QJsonObject schema(const QJsonObject& props, const QStringList& required = {}) {
    QJsonObject o{{"type", "object"}, {"properties", props}};
    if (!required.isEmpty()) { QJsonArray r; for (const QString& s : required) r.append(s); o["required"] = r; }
    return o;
}
QJsonObject num(const QString& d) { return {{"type", "number"}, {"description", d}}; }
QJsonObject integer(const QString& d) { return {{"type", "integer"}, {"description", d}}; }
QJsonObject str(const QString& d) { return {{"type", "string"}, {"description", d}}; }
QJsonObject boolean(const QString& d) { return {{"type", "boolean"}, {"description", d}}; }
QJsonObject oneOf(const QStringList& v, const QString& d) { QJsonArray a; for (const QString& s : v) a.append(s); return {{"type", "string"}, {"enum", a}, {"description", d}}; }
const char* kColorDoc = "Color: '#RRGGBB', '#RRGGBBAA' or a CSS name such as 'tomato'.";

// "#RRGGBB", "#RRGGBBAA" or a named color
bool parseColor(const QJsonValue& v, QColor* out) {
    const QString s = v.toString().trimmed();
    if (s.isEmpty()) return false;
    if (s.startsWith('#') && s.size() == 9) {
        bool ok = false;
        const uint rgba = s.mid(1).toUInt(&ok, 16);
        if (!ok) return false;
        *out = QColor((rgba >> 24) & 255, (rgba >> 16) & 255, (rgba >> 8) & 255, rgba & 255);
        return true;
    }
    QColor c(s);
    if (!c.isValid()) return false;
    *out = c;
    return true;
}
QString hex(const QColor& c) { return c.alpha() == 255 ? c.name(QColor::HexRgb) : c.name(QColor::HexArgb); }

const char* typeName(LayerType t) {
    switch (t) {
    case LayerType::Raster: return "raster"; case LayerType::Vector: return "vector"; case LayerType::Group: return "group";
    case LayerType::Text: return "text"; case LayerType::Animation: return "animation"; case LayerType::Symbol: return "symbol";
    case LayerType::Scene3D: return "scene3d"; case LayerType::Audio: return "audio";
    }
    return "?";
}

void collect(const Layer& l, QVector<const Layer*>& out) { out.append(&l); for (const auto& c : l.children) collect(*c, out); }

struct Ctx {
    MainWindow* win;
    EditorSession* s() const { return win->session(); }
    Document* doc() const { return win->session()->doc(); }

    // A layer given by id or by name; "" / missing = the active layer.
    Layer* layer(const QJsonObject& a, const QString& key, QString* err) const {
        Document* d = doc();
        if (!d) { *err = "No project is open."; return nullptr; }
        const QString ref = a.value(key).toString().trimmed();
        if (ref.isEmpty()) {
            Layer* l = s()->activeLayer();
            if (!l) *err = "No layer given and no layer is active. Call get_project to see the layer ids.";
            return l;
        }
        const QUuid id(ref);
        if (!id.isNull()) { if (Layer* l = d->findLayer(id)) return l; }
        QVector<const Layer*> all; collect(*d->root(), all);
        Layer* found = nullptr; int n = 0;
        for (const Layer* l : all) if (l != d->root() && l->props.name == ref) { found = const_cast<Layer*>(l); ++n; }
        if (n == 1) return found;
        *err = n == 0 ? QString("No layer '%1'. Call get_project to see the layer ids.").arg(ref) : QString("%1 layers are named '%2'; use the layer id.").arg(n).arg(ref);
        return nullptr;
    }
};

QJsonObject layerJson(const Layer& l, int frame) {
    QJsonObject o{{"id", l.id.toString(QUuid::WithoutBraces)}, {"name", l.props.name}, {"type", typeName(l.type)},
                  {"visible", l.props.visible}, {"locked", l.props.locked}};
    if (l.type == LayerType::Vector) {
        o["shapes"] = int(l.shapesAt(frame).size());
        o["hasShapeTween"] = l.hasShapeTween();
    }
    if (l.type == LayerType::Text) o["text"] = l.textContent.text;
    QJsonArray animated;
    for (auto it = l.tracks.begin(); it != l.tracks.end(); ++it) if (!it->keys.isEmpty()) animated.append(it.key());
    if (!animated.isEmpty()) o["animatedProperties"] = animated;
    if (!l.children.empty()) { QJsonArray c; for (const auto& ch : l.children) c.append(layerJson(*ch, frame)); o["children"] = c; }
    return o;
}

ToolResult json(const QJsonObject& o) { return ToolResult::text(QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Indented))); }
ToolResult noProject() { return ToolResult::error("No project is open."); }

QImage renderFrame(Document& d, int frame, int maxWidth) {
    Compositor::Options o; o.frame = frame; o.allowGpu = false; o.scene3dSupersample = 1;
    QImage img = Compositor::render(d, d.canvasRect(), o);
    if (maxWidth > 0 && img.width() > maxWidth) img = img.scaledToWidth(maxWidth, Qt::SmoothTransformation);
    return img;
}


// Catmull-Rom style handles so a point list becomes a smooth Bezier path. tension 0 = straight, 1 = standard.
void smoothNodes(QVector<PathNode>& nodes, bool closed, double tension) {
    const int n = nodes.size();
    if (n < 3 || tension <= 0) return;
    for (int i = 0; i < n; ++i) {
        const bool first = i == 0, last = i == n - 1;
        if (!closed && (first || last)) {
            // open ends: a handle toward the neighbour only
            const QPointF nb = first ? nodes[1].pos : nodes[n - 2].pos;
            const QPointF h = (nb - nodes[i].pos) * (tension / 3.0) * 0.5;
            if (first) nodes[i].out = h; else nodes[i].in = h;
            continue;
        }
        const QPointF prev = nodes[(i + n - 1) % n].pos, next = nodes[(i + 1) % n].pos;
        const QPointF t = (next - prev) * 0.5 * tension / 3.0;
        nodes[i].out = t; nodes[i].in = -t; nodes[i].smooth = true;
    }
}

QString firstText(const ToolResult& r) { for (const QJsonValue& v : r.content) if (v.toObject().value("type").toString() == "text") return v.toObject().value("text").toString(); return {}; }

bool readValue(const PropertyDef& d, const QJsonValue& v, PropValue* out, QString* err) {
    const QJsonArray arr = v.isArray() ? v.toArray() : QJsonArray{v};
    if (arr.size() != d.componentNames.size()) { *err = QString("%1 needs %2 number(s).").arg(d.id).arg(d.componentNames.size()); return false; }
    PropValue pv;
    for (int i = 0; i < arr.size() && i < 4; ++i) {
        if (!arr[i].isDouble()) { *err = "values must be numbers."; return false; }
        const double lo = d.minV.c[i], hi = d.maxV.c[i];
        pv.c[i] = (hi > lo) ? qBound(lo, arr[i].toDouble(), hi) : arr[i].toDouble();
    }
    *out = pv;
    return true;
}
PropValue mixValue(const PropValue& a, const PropValue& b, double t) {
    PropValue r; for (int i = 0; i < 4; ++i) r.c[i] = a.c[i] + (b.c[i] - a.c[i]) * t; return r;
}
QJsonArray valueJson(const PropertyDef& d, const PropValue& v) { QJsonArray a; for (int i = 0; i < d.componentNames.size() && i < 4; ++i) a.append(v.c[i]); return a; }

bool parseEasing(const QString& s, EasePreset* out) {
    const QString e = s.toLower();
    if (e == "linear") *out = EasePreset::Linear; else if (e == "hold") *out = EasePreset::Hold;
    else if (e == "ease_in" || e == "in") *out = EasePreset::EaseIn; else if (e == "ease_out" || e == "out") *out = EasePreset::EaseOut;
    else if (e == "ease_in_out" || e == "inout" || e == "ease") *out = EasePreset::EaseInOut; else return false;
    return true;
}

// A shape given by id, or by its index in list_shapes.
int findShapeIndex(const Layer& l, const QJsonValue& ref) {
    if (ref.isDouble()) { const int i = ref.toInt(); return i >= 0 && i < l.shapes.size() ? i : -1; }
    const QString s = ref.toString().trimmed();
    const QUuid id(s);
    for (int i = 0; i < l.shapes.size(); ++i) if (!id.isNull() ? l.shapes[i].id == id : l.shapes[i].name == s) return i;
    bool ok = false; const int i = s.toInt(&ok);
    return ok && i >= 0 && i < l.shapes.size() ? i : -1;
}
}  // namespace

void registerMcpTools(mcp::Server& server, MainWindow* win) {
    auto C = std::make_shared<Ctx>(Ctx{win});
    auto fns = std::make_shared<std::map<QString, std::function<ToolResult(const QJsonObject&)>>>();
    auto add = [&](const QString& name, const QString& desc, const QJsonObject& sch, bool ro, std::function<ToolResult(const QJsonObject&)> fn) {
        (*fns)[name] = fn;
        server.addTool({name, desc, sch, ro, std::move(fn)});
    };

    add("get_project", "Describes the open project: canvas size, frame rate, length, current frame, background and the layer tree with ids. Call this first and again after changes.",
        schema({}), true, [C](const QJsonObject&) {
            Document* d = C->doc();
            if (!d) return noProject();
            QJsonArray layers;
            for (const auto& l : d->root()->children) layers.append(layerJson(*l, d->currentFrame()));
            QJsonObject o{{"width", d->comp().width}, {"height", d->comp().height},
                          {"fps", double(d->comp().fps.num) / d->comp().fps.den}, {"durationFrames", d->durationFrames()},
                          {"currentFrame", d->currentFrame()}, {"background", hex(d->comp().background)},
                          {"activeLayer", C->s()->activeLayerId().toString(QUuid::WithoutBraces)}, {"layers", layers},
                          {"note", "Layers are listed bottom to top. Coordinates are pixels from the top-left corner of the canvas. Frames start at 0."}};
            return json(o);
        });

    add("new_project", "Starts a new empty project. Refuses when the open project has unsaved changes unless replace_current is true (the changes would be lost).",
        schema({{"width", integer("Canvas width in px (default 1920)")}, {"height", integer("Canvas height in px (default 1080)")},
                {"fps", num("Frames per second (default 24)")}, {"duration_frames", integer("Length in frames (default 48)")},
                {"background", str(kColorDoc)}, {"replace_current", boolean("Discard unsaved changes of the open project")}}),
        false, [C](const QJsonObject& a) {
            if (C->doc() && C->doc()->isModified() && !a.value("replace_current").toBool())
                return ToolResult::error("The open project has unsaved changes. Ask the user, or call again with replace_current=true to discard them.");
            CompositionSettings cs;
            cs.width = qBound(16, a.value("width").toInt(1920), 8192);
            cs.height = qBound(16, a.value("height").toInt(1080), 8192);
            const double fps = qBound(1.0, a.value("fps").toDouble(24), 240.0);
            cs.fps = std::fabs(fps - std::round(fps)) < 1e-6 ? FrameRate{int(std::round(fps)), 1} : FrameRate{int(std::round(fps * 1000)), 1000};
            cs.durationFrames = qBound(1, a.value("duration_frames").toInt(48), kMaxDurationFrames);
            QColor bg = Qt::white;
            if (a.contains("background") && !parseColor(a.value("background"), &bg)) return ToolResult::error("Unknown background color.");
            cs.background = bg;
            C->win->newDocument(cs, true);
            return ToolResult::text(QString("New %1x%2 project, %3 frames.").arg(cs.width).arg(cs.height).arg(cs.durationFrames));
        });

    add("set_project", "Changes the project length, background color or the current frame.",
        schema({{"duration_frames", integer("New length in frames")}, {"background", str(kColorDoc)}, {"current_frame", integer("Move the playhead (frames start at 0)")}}),
        false, [C](const QJsonObject& a) {
            Document* d = C->doc();
            if (!d) return noProject();
            if (a.contains("duration_frames")) d->setDuration(qBound(1, a.value("duration_frames").toInt(), kMaxDurationFrames));
            if (a.contains("background")) {
                QColor bg; if (!parseColor(a.value("background"), &bg)) return ToolResult::error("Unknown background color.");
                d->setBackground(bg);
            }
            if (a.contains("current_frame")) d->setCurrentFrame(a.value("current_frame").toInt());
            return ToolResult::text(QString("Length %1 frames, current frame %2.").arg(d->durationFrames()).arg(d->currentFrame()));
        });

    add("add_layer", "Adds an empty layer above the active layer and makes it active. 'vector' holds editable shapes, 'animation' holds a drawing per frame, 'raster' a single bitmap.",
        schema({{"type", oneOf({"vector", "raster", "animation", "group"}, "Layer type")}, {"name", str("Layer name")}}, {"type"}),
        false, [C](const QJsonObject& a) {
            if (!C->doc()) return noProject();
            static const QMap<QString, LayerType> types = {{"vector", LayerType::Vector}, {"raster", LayerType::Raster}, {"animation", LayerType::Animation}, {"group", LayerType::Group}};
            const QString t = a.value("type").toString();
            if (!types.contains(t)) return ToolResult::error("type must be vector, raster, animation or group.");
            const QString name = a.value("name").toString().trimmed().isEmpty() ? t + " layer" : a.value("name").toString();
            const QUuid id = C->s()->addLayerAboveActive(types[t], name);
            return json({{"id", id.toString(QUuid::WithoutBraces)}, {"name", name}});
        });


    add("paint", "Paints pixels on a raster or animation layer (the current frame's drawing for animation layers) with a real brush engine: soft/hard round brush strokes, "
                 "feathered ellipses, polygons, gradients, erase and smudge. Everything in one call is one undo step. Build a painting by layering many strokes: big soft strokes for "
                 "light and shadow first, then smaller ones for form, then fine ones (fur, highlights). Coordinates are canvas pixels. Colors: '#RRGGBB', '#RRGGBBAA' or CSS names. "
                 "Ops (in 'ops', run in order): "
                 "{type:'stroke', points:[[x,y],...] (at least 2, any number; a single point makes a dab), color, size (px diameter, default 20), opacity (0-1 stroke cap, default 1), "
                 "flow (0-1, default 1), hardness (0-1, default 0.8), spacing (default 0.1), mode:'paint'|'erase'|'smudge'}; "
                 "{type:'ellipse', x, y (center), rx, ry, rotation (deg), color, feather (0-1: 0 hard edge, 1 fully soft), opacity}; "
                 "{type:'polygon', points:[[x,y],...], color, opacity, soften (px of blur-like edge feather, default 0)}; "
                 "{type:'gradient', from:[x,y], to:[x,y], stops:[{offset,color},...], rect:[x,y,w,h] (default whole canvas)}; "
                 "{type:'clear', rect:[x,y,w,h] (default whole layer)}; {type:'scatter', region:{shape:'ellipse', x,y,rx,ry,rotation}|{shape:'polygon', points}|{shape:'rect', x,y,w,h} (default whole canvas; hairs are clipped to it), count (1-30000, default 500), colors:[...] (each hair picks one), color_jitter (0-1 brightness variation, default 0.08), length:[min,max] px, size:[min,max] px (width at the root), opacity:[min,max], direction: degrees (0 = right, 90 = down) | 'radial' (outward from center) | 'tangent', center:[x,y] (for radial/tangent, default region center), angle_jitter (deg, default 15), curve (px of bend), taper (default true), falloff (0-1: hairs fade out over this fraction of the ellipse/rect region's radius, so patches blend in without a hard edge), seed}: the way to get a real painted/furry texture: hundreds to thousands of tapered hairs in a few calls; {type:'grain', amount (0-0.5, default 0.06), rect:[x,y,w,h], seed}: pixel-level noise on everything already painted.",
        schema({{"layer", str("Raster or animation layer id or name (default: the active layer)")},
                {"ops", QJsonObject{{"type", "array"}, {"description", "List of paint operations, see the tool description"}, {"items", QJsonObject{{"type", "object"}}}}}},
               {"ops"}),
        false, [C](const QJsonObject& a) {
            QString err; Layer* l = C->layer(a, "layer", &err);
            if (!l) return ToolResult::error(err);
            if (!l->isPixelLayer()) return ToolResult::error("paint works on raster or animation layers. Create one with add_layer (type 'raster').");
            if (l->props.locked) return ToolResult::error("The layer is locked.");
            const QJsonArray ops = a.value("ops").toArray();
            if (ops.isEmpty()) return ToolResult::error("ops must be a non-empty array.");
            if (ops.size() > 2000) return ToolResult::error("At most 2000 ops per call; split the painting into several calls.");
            QImage* img = C->doc()->editImage(l);
            if (!img || img->isNull()) return ToolResult::error("The layer has no pixels to paint on.");
            const QImage before = img->copy();
            QRect dirty;
            auto pointOf = [](const QJsonValue& v, QPointF* p) {
                const QJsonArray pa = v.toArray();
                if (pa.size() < 2) return false;
                *p = QPointF(pa[0].toDouble(), pa[1].toDouble());
                return true;
            };
            int done = 0;
            for (int i = 0; i < ops.size(); ++i) {
                const QJsonObject op = ops[i].toObject();
                const QString type = op.value("type").toString();
                QColor col(0, 0, 0);
                if (op.contains("color") && !parseColor(op.value("color"), &col)) { *img = before; return ToolResult::error(QString("op %1: unknown color '%2'. %3").arg(i).arg(op.value("color").toString(), kColorDoc)); }
                const double opacity = qBound(0.0, op.contains("opacity") ? op.value("opacity").toDouble() : 1.0, 1.0);
                if (type == "stroke") {
                    const QJsonArray pts = op.value("points").toArray();
                    if (pts.isEmpty()) { *img = before; return ToolResult::error(QString("op %1: stroke needs points.").arg(i)); }
                    BrushSettings bs;
                    bs.size = qBound(0.5, op.contains("size") ? op.value("size").toDouble() : 20.0, 2000.0);
                    bs.opacity = opacity;
                    bs.flow = qBound(0.0, op.contains("flow") ? op.value("flow").toDouble() : 1.0, 1.0);
                    bs.hardness = qBound(0.0, op.contains("hardness") ? op.value("hardness").toDouble() : 0.8, 1.0);
                    bs.spacing = qBound(0.02, op.contains("spacing") ? op.value("spacing").toDouble() : 0.1, 1.0);
                    bs.pressureSize = false;
                    const QString m = op.value("mode").toString("paint");
                    const BrushMode mode = m == "erase" ? BrushMode::Erase : m == "smudge" ? BrushMode::Smudge : BrushMode::Paint;
                    BrushStroke st(img, bs, col, mode);
                    QPointF p;
                    bool first = true;
                    for (const QJsonValue& v : pts) {
                        if (!pointOf(v, &p)) { *img = before; return ToolResult::error(QString("op %1: points must be [x,y] pairs.").arg(i)); }
                        if (first) { st.begin(p); first = false; } else st.addPoint(p);
                    }
                    if (pts.size() == 1) st.addPoint(p);
                    st.end();
                    dirty |= st.dirtyRect();
                } else if (type == "ellipse") {
                    const double rx = op.value("rx").toDouble(), ry = op.contains("ry") ? op.value("ry").toDouble() : rx;
                    if (rx <= 0 || ry <= 0) { *img = before; return ToolResult::error(QString("op %1: ellipse needs rx and ry > 0.").arg(i)); }
                    const double feather = qBound(0.0, op.value("feather").toDouble(0.0), 1.0);
                    const QPointF c(op.value("x").toDouble(), op.value("y").toDouble());
                    QColor c0 = col; c0.setAlphaF(col.alphaF() * opacity);
                    QColor c1 = c0; c1.setAlpha(0);
                    QPainter p(img);
                    p.setRenderHint(QPainter::Antialiasing);
                    p.translate(c); p.rotate(op.value("rotation").toDouble()); p.scale(1.0, ry / rx);
                    QRadialGradient g(QPointF(0, 0), rx);
                    g.setColorAt(0, c0);
                    g.setColorAt(qBound(0.0, 1.0 - feather, 0.999), c0);
                    g.setColorAt(1, feather > 0 ? c1 : c0);
                    p.setPen(Qt::NoPen);
                    p.setBrush(feather > 0 ? QBrush(g) : QBrush(c0));
                    p.drawEllipse(QPointF(0, 0), rx, rx);
                    p.end();
                    const double r = qMax(rx, ry) * 1.05 + 3;
                    dirty |= QRectF(c.x() - r, c.y() - r, 2 * r, 2 * r).toAlignedRect();
                } else if (type == "polygon") {
                    const QJsonArray pts = op.value("points").toArray();
                    QPolygonF poly; QPointF p;
                    for (const QJsonValue& v : pts) {
                        if (!pointOf(v, &p)) { *img = before; return ToolResult::error(QString("op %1: points must be [x,y] pairs.").arg(i)); }
                        poly << p;
                    }
                    if (poly.size() < 3) { *img = before; return ToolResult::error(QString("op %1: polygon needs at least 3 points.").arg(i)); }
                    QColor c0 = col; c0.setAlphaF(col.alphaF() * opacity);
                    const double soften = qBound(0.0, op.value("soften").toDouble(0.0), 200.0);
                    QPainterPath path; path.addPolygon(poly); path.closeSubpath();
                    const QRect box = path.boundingRect().toAlignedRect().adjusted(-int(soften) - 3, -int(soften) - 3, int(soften) + 3, int(soften) + 3).intersected(img->rect());
                    if (soften > 0.5 && !box.isEmpty()) {
                        // Paint the shape on a scratch layer, blur it by box-scaling, then composite: a cheap feathered edge.
                        QImage tmp(box.size(), QImage::Format_ARGB32_Premultiplied); tmp.fill(Qt::transparent);
                        { QPainter tp(&tmp); tp.setRenderHint(QPainter::Antialiasing); tp.translate(-box.topLeft()); tp.setPen(Qt::NoPen); tp.setBrush(c0); tp.drawPath(path); }
                        const double f = qMax(1.0, soften);
                        const QSize small(qMax(1, int(box.width() / f)), qMax(1, int(box.height() / f)));
                        QImage blur = tmp.scaled(small, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).scaled(box.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
                        QPainter ip(img); ip.drawImage(box.topLeft(), blur);
                    } else {
                        QPainter ip(img); ip.setRenderHint(QPainter::Antialiasing); ip.setPen(Qt::NoPen); ip.setBrush(c0); ip.drawPath(path);
                    }
                    dirty |= box;
                } else if (type == "gradient") {
                    QPointF f, t;
                    if (!pointOf(op.value("from"), &f) || !pointOf(op.value("to"), &t)) { *img = before; return ToolResult::error(QString("op %1: gradient needs from [x,y] and to [x,y].").arg(i)); }
                    QLinearGradient g(f, t);
                    const QJsonArray stops = op.value("stops").toArray();
                    if (stops.size() < 2) { *img = before; return ToolResult::error(QString("op %1: gradient needs at least 2 stops.").arg(i)); }
                    for (const QJsonValue& sv : stops) {
                        QColor sc;
                        if (!parseColor(sv.toObject().value("color"), &sc)) { *img = before; return ToolResult::error(QString("op %1: bad gradient stop color. %2").arg(i).arg(kColorDoc)); }
                        sc.setAlphaF(sc.alphaF() * opacity);
                        g.setColorAt(qBound(0.0, sv.toObject().value("offset").toDouble(), 1.0), sc);
                    }
                    QRect r = img->rect();
                    const QJsonArray ra = op.value("rect").toArray();
                    if (ra.size() == 4) r = QRect(int(ra[0].toDouble()), int(ra[1].toDouble()), int(ra[2].toDouble()), int(ra[3].toDouble())).intersected(img->rect());
                    QPainter p(img); p.setPen(Qt::NoPen); p.setBrush(g); p.drawRect(r); p.end();
                    dirty |= r;
                } else if (type == "scatter") {
                    // Thousands of tapered hairs / brush flecks inside a region, following a direction field.
                    const QJsonObject reg = op.value("region").toObject();
                    QPainterPath clip; QRectF bb(img->rect());
                    const QString rs = reg.value("shape").toString();
                    if (rs == "ellipse") {
                        QPainterPath ep; ep.addEllipse(QPointF(reg.value("x").toDouble(), reg.value("y").toDouble()), reg.value("rx").toDouble(), reg.value("ry").toDouble());
                        QTransform tr; tr.translate(reg.value("x").toDouble(), reg.value("y").toDouble()); tr.rotate(reg.value("rotation").toDouble()); tr.translate(-reg.value("x").toDouble(), -reg.value("y").toDouble());
                        clip = tr.map(ep); bb = clip.boundingRect();
                    } else if (rs == "polygon") {
                        QPolygonF poly; QPointF pp;
                        for (const QJsonValue& v : reg.value("points").toArray()) { if (!pointOf(v, &pp)) { *img = before; return ToolResult::error(QString("op %1: region points must be [x,y] pairs.").arg(i)); } poly << pp; }
                        if (poly.size() < 3) { *img = before; return ToolResult::error(QString("op %1: region polygon needs at least 3 points.").arg(i)); }
                        clip.addPolygon(poly); clip.closeSubpath(); bb = clip.boundingRect();
                    } else if (rs == "rect") {
                        clip.addRect(reg.value("x").toDouble(), reg.value("y").toDouble(), reg.value("w").toDouble(), reg.value("h").toDouble()); bb = clip.boundingRect();
                    } else if (!reg.isEmpty()) { *img = before; return ToolResult::error(QString("op %1: region.shape must be ellipse, polygon or rect.").arg(i)); }
                    else clip.addRect(QRectF(img->rect()));
                    const int count = qBound(1, op.value("count").toInt(500), 30000);
                    QVector<QColor> palette;
                    for (const QJsonValue& cv : op.value("colors").toArray()) { QColor pc; if (!parseColor(cv, &pc)) { *img = before; return ToolResult::error(QString("op %1: bad color in colors. %2").arg(i).arg(kColorDoc)); } palette << pc; }
                    if (palette.isEmpty()) palette << col;
                    auto range = [&](const char* key, double lo, double hi, double* a, double* b) {
                        const QJsonValue v = op.value(key);
                        if (v.isArray() && v.toArray().size() >= 2) { *a = v.toArray()[0].toDouble(); *b = v.toArray()[1].toDouble(); }
                        else if (v.isDouble()) { *a = *b = v.toDouble(); } else { *a = lo; *b = hi; }
                        if (*b < *a) std::swap(*a, *b);
                    };
                    double l0, l1, s0, s1, o0, o1;
                    range("length", 20, 40, &l0, &l1); range("size", 2, 5, &s0, &s1); range("opacity", 0.4, 0.8, &o0, &o1);
                    l0 = qBound(1.0, l0, 600.0); l1 = qBound(l0, l1, 600.0); s0 = qBound(0.5, s0, 200.0); s1 = qBound(s0, s1, 200.0);
                    o0 = qBound(0.0, o0, 1.0); o1 = qBound(o0, o1, 1.0);
                    const double jitter = qBound(0.0, op.value("color_jitter").toDouble(0.08), 1.0);
                    const double angJit = op.value("angle_jitter").toDouble(15.0);
                    const double curve = op.value("curve").toDouble(0.0);
                    const bool taper = op.value("taper").toBool(true);
                    const double falloff = qBound(0.0, op.value("falloff").toDouble(0.0), 1.0);
                    const QJsonValue dirv = op.value("direction");
                    const QString dirs = dirv.isString() ? dirv.toString() : QString();
                    const double dirDeg = dirv.isDouble() ? dirv.toDouble() : 90.0;   // 90 = down (canvas y grows downwards)
                    const QPointF cen(op.contains("center") ? op.value("center").toArray().at(0).toDouble() : bb.center().x(), op.contains("center") ? op.value("center").toArray().at(1).toDouble() : bb.center().y());
                    std::mt19937 rng(uint32_t(op.value("seed").toInt(1)));
                    auto U = [&](double lo, double hi) { return std::uniform_real_distribution<double>(lo, hi)(rng); };
                    QPainter p(img);
                    p.setRenderHint(QPainter::Antialiasing);
                    p.setClipPath(clip);
                    p.setPen(Qt::NoPen);
                    for (int k = 0; k < count; ++k) {
                        QPointF st;
                        int tries = 0;
                        do { st = QPointF(U(bb.left(), bb.right()), U(bb.top(), bb.bottom())); } while (!clip.contains(st) && ++tries < 20);
                        if (tries >= 20) continue;
                        double ang;
                        if (dirs == "radial") ang = std::atan2(st.y() - cen.y(), st.x() - cen.x());
                        else if (dirs == "tangent") ang = std::atan2(st.y() - cen.y(), st.x() - cen.x()) + M_PI / 2;
                        else ang = dirDeg * M_PI / 180.0;
                        ang += U(-angJit, angJit) * M_PI / 180.0;
                        const double L = U(l0, l1), W = U(s0, s1);
                        const double bend = U(-curve, curve);
                        const QPointF d(std::cos(ang), std::sin(ang)), nrm(-d.y(), d.x());
                        constexpr int N = 5;
                        QPointF pts[N]; double wd[N];
                        for (int j = 0; j < N; ++j) {
                            const double t = double(j) / (N - 1);
                            pts[j] = st + d * (L * t) + nrm * (bend * 4 * t * (1 - t));
                            wd[j] = taper ? W * std::sin(M_PI * (0.12 + 0.88 * (1 - t))) * 0.5 + 0.15 : W * 0.5;   // fat at the root, thin at the tip
                        }
                        QPolygonF poly;
                        for (int j = 0; j < N; ++j) { const double t = double(j) / (N - 1); const QPointF nn = nrm; (void)t; poly << pts[j] + nn * wd[j]; }
                        for (int j = N - 1; j >= 0; --j) poly << pts[j] - nrm * wd[j];
                        QColor c = palette[std::uniform_int_distribution<int>(0, int(palette.size()) - 1)(rng)];
                        if (jitter > 0) { const double f = 1.0 + U(-jitter, jitter); c = QColor::fromRgbF(qBound(0.0, c.redF() * f, 1.0), qBound(0.0, c.greenF() * f, 1.0), qBound(0.0, c.blueF() * f, 1.0), c.alphaF()); }
                        double edgeW = 1.0;
                        if (falloff > 0 && (rs == "ellipse" || rs == "rect")) {
                            double rn;   // 0 at the centre, 1 at the edge
                            if (rs == "ellipse") {
                                QTransform tr; tr.translate(reg.value("x").toDouble(), reg.value("y").toDouble()); tr.rotate(-reg.value("rotation").toDouble());
                                const QPointF q = tr.inverted().map(st); const double ax = reg.value("rx").toDouble(), ay = reg.value("ry").toDouble();
                                rn = std::sqrt((q.x() * q.x()) / (ax * ax) + (q.y() * q.y()) / (ay * ay));
                            } else {
                                const double dx = qMin(st.x() - bb.left(), bb.right() - st.x()) / (bb.width() * 0.5), dy = qMin(st.y() - bb.top(), bb.bottom() - st.y()) / (bb.height() * 0.5);
                                rn = 1.0 - qMin(dx, dy);
                            }
                            edgeW = qBound(0.0, (1.0 - rn) / falloff, 1.0);
                            edgeW = edgeW * edgeW * (3 - 2 * edgeW);
                            if (edgeW < 0.02) continue;
                        }
                        c.setAlphaF(c.alphaF() * U(o0, o1) * edgeW);
                        p.setBrush(c);
                        p.drawPolygon(poly);
                    }
                    p.end();
                    dirty |= bb.adjusted(-l1, -l1, l1, l1).toAlignedRect();
                } else if (type == "grain") {
                    // Pixel-level texture: random light/dark variation on every painted pixel (keeps alpha).
                    QRect r = img->rect();
                    const QJsonArray ra = op.value("rect").toArray();
                    if (ra.size() == 4) r = QRect(int(ra[0].toDouble()), int(ra[1].toDouble()), int(ra[2].toDouble()), int(ra[3].toDouble())).intersected(img->rect());
                    const double amount = qBound(0.0, op.contains("amount") ? op.value("amount").toDouble() : 0.06, 0.5);
                    std::mt19937 rng(uint32_t(op.value("seed").toInt(1)));
                    std::uniform_real_distribution<double> u(-amount, amount);
                    for (int y = r.top(); y <= r.bottom(); ++y) {
                        QRgb* line = reinterpret_cast<QRgb*>(img->scanLine(y));
                        for (int x = r.left(); x <= r.right(); ++x) {
                            const QRgb px = line[x];
                            const int a = qAlpha(px);
                            if (a == 0) continue;
                            const double f = 1.0 + u(rng);
                            line[x] = qRgba(qBound(0, int(qRed(px) * f), a), qBound(0, int(qGreen(px) * f), a), qBound(0, int(qBlue(px) * f), a), a);   // premultiplied
                        }
                    }
                    dirty |= r;
                } else if (type == "clear") {
                    QRect r = img->rect();
                    const QJsonArray ra = op.value("rect").toArray();
                    if (ra.size() == 4) r = QRect(int(ra[0].toDouble()), int(ra[1].toDouble()), int(ra[2].toDouble()), int(ra[3].toDouble())).intersected(img->rect());
                    QPainter p(img); p.setCompositionMode(QPainter::CompositionMode_Clear); p.fillRect(r, Qt::transparent); p.end();
                    dirty |= r;
                } else {
                    *img = before;
                    return ToolResult::error(QString("op %1: unknown type '%2' (stroke, ellipse, polygon, gradient, clear).").arg(i).arg(type));
                }
                ++done;
            }
            dirty = dirty.intersected(img->rect());
            if (!dirty.isEmpty()) {
                C->doc()->commitRasterPatch(l->id, dirty, before, QObject::tr("Paint"));
                C->doc()->emitContentChanged(dirty);
            }
            return ToolResult::text(QString("Painted %1 ops on '%2'.").arg(done).arg(l->props.name));
        });

    add("import_image", "Puts an image file (PNG/JPG/WebP/BMP) on a new raster layer above the active layer; it is scaled down to fit the canvas and centered. "
                        "The file must be inside the MyndFrame AI output folder (give just its file name).",
        schema({{"file", str("File name inside the AI output folder")}, {"name", str("Layer name (default: the file name)")}}, {"file"}),
        false, [C](const QJsonObject& a) {
            if (!C->doc()) return noProject();
            QString perr;
            const QString path = mcpSafeOutputPath(settings::mcpOutputDir(), a.value("file").toString(), &perr);
            if (path.isEmpty()) return ToolResult::error(perr);
            if (!QFileInfo::exists(path)) return ToolResult::error("No such file in the AI output folder: " + a.value("file").toString());
            QImageReader rd(path); rd.setAutoTransform(true);
            const QImage im = rd.read();
            if (im.isNull()) return ToolResult::error("Cannot read that image: " + rd.errorString());
            const QString name = a.value("name").toString().trimmed().isEmpty() ? QFileInfo(path).completeBaseName() : a.value("name").toString();
            const QUuid id = C->doc()->addImageLayer(im.convertToFormat(QImage::Format_ARGB32_Premultiplied), name);
            C->s()->setActiveLayer(id);
            return json({{"id", id.toString(QUuid::WithoutBraces)}, {"name", name}, {"width", im.width()}, {"height", im.height()}});
        });

    add("set_layer", "Renames a layer, shows/hides or locks it, sets its opacity, or makes it the active layer.",
        schema({{"layer", str("Layer id or name (default: the active layer)")}, {"name", str("New name")}, {"visible", boolean("")}, {"locked", boolean("")},
                {"opacity", num("0-100 percent (a static value; use set_property to animate)")}, {"make_active", boolean("")}}),
        false, [C](const QJsonObject& a) {
            QString err; Layer* l = C->layer(a, "layer", &err);
            if (!l) return ToolResult::error(err);
            const QUuid id = l->id;
            LayerProps p = l->props;
            if (a.contains("name")) p.name = a.value("name").toString();
            if (a.contains("visible")) p.visible = a.value("visible").toBool();
            if (a.contains("locked")) p.locked = a.value("locked").toBool();
            if (p != l->props) C->doc()->setLayerProps(id, p);
            if (a.contains("opacity")) C->s()->setProperties(id, {{"opacity", PropValue::of(qBound(0.0, a.value("opacity").toDouble(), 100.0))}});
            if (a.value("make_active").toBool()) C->s()->setActiveLayer(id);
            return ToolResult::text("Layer updated.");
        });

    add("delete_layer", "Deletes a layer (can be undone with the undo tool).", schema({{"layer", str("Layer id or name")}}, {"layer"}), false, [C](const QJsonObject& a) {
        QString err; Layer* l = C->layer(a, "layer", &err);
        if (!l) return ToolResult::error(err);
        if (l->props.locked) return ToolResult::error("The layer is locked.");
        C->doc()->removeLayer(l->id);
        return ToolResult::text("Layer deleted.");
    });

    QJsonObject shapeProps{
        {"layer", str("Vector layer id or name. Default: the active layer when it is a vector layer, otherwise a new vector layer is created.")},
        {"shape", oneOf({"rectangle", "ellipse", "line", "polygon", "path"}, "rectangle/ellipse: x,y,width,height (top-left corner). line: x,y to x2,y2. polygon: center x,y, radius, sides. path: points.")},
        {"x", num("")}, {"y", num("")}, {"width", num("")}, {"height", num("")}, {"x2", num("Line end x")}, {"y2", num("Line end y")},
        {"radius", num("Polygon radius")}, {"sides", integer("Polygon sides (3 or more)")}, {"rotation", num("Polygon rotation in degrees")},
        {"points", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}}},
                    {"description", "For shape=path: [[x,y], [x,y], ...] joined by straight lines"}}},
        {"closed", boolean("Close the path (fills it). Default true for path with 3+ points.")},
        {"curve", oneOf({"straight", "smooth"}, "For shape=path: 'smooth' turns the points into a smooth curve through every point (Catmull-Rom); default 'straight'.")},
        {"tension", num("For curve=smooth: 0 (straight) to 1 (default) or more for rounder curves")},
        {"fill", str(QString("Fill color, or 'none'. ") + kColorDoc)},
        {"gradient", QJsonObject{{"type", "object"}, {"description", "Linear gradient fill: {from:[x,y], to:[x,y], stops:[{offset:0..1, color}, ...]}"}}},
        {"stroke", str(QString("Outline color, or 'none'. ") + kColorDoc)}, {"stroke_width", num("Outline width in px (default 2)")},
        {"name", str("Shape name")}};
    add("add_shape", "Draws a vector shape on a vector layer (editable afterwards in MyndFrame).", schema(shapeProps, {"shape"}), false, [C](const QJsonObject& a) {
        Document* d = C->doc();
        if (!d) return noProject();
        const QString kind = a.value("shape").toString();
        auto n = [&](const char* k, double def = 0) { return a.value(k).isUndefined() ? def : a.value(k).toDouble(def); };
        VectorShape sh;
        if (kind == "rectangle") sh = VectorShape::makeRect(QRectF(n("x"), n("y"), n("width", 100), n("height", 100)));
        else if (kind == "ellipse") sh = VectorShape::makeEllipse(QRectF(n("x"), n("y"), n("width", 100), n("height", 100)));
        else if (kind == "line") sh = VectorShape::makeLine({n("x"), n("y")}, {n("x2"), n("y2")});
        else if (kind == "polygon") sh = VectorShape::makePolygon({n("x"), n("y")}, n("radius", 50), a.value("sides").toInt(5), n("rotation", -90) * M_PI / 180.0);
        else if (kind == "path") {
            const QJsonArray pts = a.value("points").toArray();
            if (pts.size() < 2) return ToolResult::error("A path needs at least 2 points.");
            if (pts.size() > 10000) return ToolResult::error("Too many points (max 10000).");
            sh.name = "Path";
            for (const QJsonValue& v : pts) {
                const QJsonArray p = v.toArray();
                if (p.size() != 2) return ToolResult::error("Each point must be [x, y].");
                PathNode node; node.pos = {p[0].toDouble(), p[1].toDouble()};
                sh.nodes.append(node);
            }
            sh.closed = a.contains("closed") ? a.value("closed").toBool() : pts.size() >= 3;
            if (a.value("curve").toString() == "smooth") smoothNodes(sh.nodes, sh.closed, qBound(0.0, a.value("tension").toDouble(1.0), 3.0));
        } else return ToolResult::error("shape must be rectangle, ellipse, line, polygon or path.");
        if (kind == "rectangle" || kind == "ellipse") { if (n("width", 100) <= 0 || n("height", 100) <= 0) return ToolResult::error("width and height must be positive."); }
        if (a.contains("name")) sh.name = a.value("name").toString();

        sh.fill.type = Paint::Solid; sh.fill.color = QColor(0x4a, 0x90, 0xd9);
        sh.stroke.enabled = true; sh.stroke.color = QColor(0x22, 0x22, 0x22); sh.stroke.width = 2;
        if (!sh.closed) sh.fill.type = Paint::None;
        if (a.contains("fill")) {
            if (a.value("fill").toString().toLower() == "none") sh.fill.type = Paint::None;
            else { QColor c; if (!parseColor(a.value("fill"), &c)) return ToolResult::error("Unknown fill color."); sh.fill.type = Paint::Solid; sh.fill.color = c; }
        }
        if (a.contains("gradient")) {
            const QJsonObject g = a.value("gradient").toObject();
            const QJsonArray from = g.value("from").toArray(), to = g.value("to").toArray(), stops = g.value("stops").toArray();
            if (from.size() != 2 || to.size() != 2 || stops.size() < 2) return ToolResult::error("gradient needs from [x,y], to [x,y] and at least 2 stops.");
            sh.fill.type = Paint::LinearGradient;
            sh.fill.gradStart = {from[0].toDouble(), from[1].toDouble()};
            sh.fill.gradEnd = {to[0].toDouble(), to[1].toDouble()};
            sh.fill.stops.clear();
            for (const QJsonValue& v : stops) {
                QColor c; if (!parseColor(v.toObject().value("color"), &c)) return ToolResult::error("Unknown gradient stop color.");
                sh.fill.stops.append({qBound(0.0, v.toObject().value("offset").toDouble(), 1.0), c});
            }
        }
        if (a.contains("stroke")) {
            if (a.value("stroke").toString().toLower() == "none") sh.stroke.enabled = false;
            else { QColor c; if (!parseColor(a.value("stroke"), &c)) return ToolResult::error("Unknown stroke color."); sh.stroke.enabled = true; sh.stroke.color = c; }
        }
        if (a.contains("stroke_width")) { sh.stroke.width = qBound(0.0, a.value("stroke_width").toDouble(), 500.0); if (sh.stroke.width == 0) sh.stroke.enabled = false; }
        if (kind == "line") sh.fill.type = Paint::None;

        QString err;
        Layer* l = nullptr;
        if (a.contains("layer")) { l = C->layer(a, "layer", &err); if (!l) return ToolResult::error(err); if (l->type != LayerType::Vector) return ToolResult::error("That layer is not a vector layer."); }
        else if (Layer* act = C->s()->activeLayer(); act && act->type == LayerType::Vector) l = act;
        else l = d->findLayer(C->s()->addLayerAboveActive(LayerType::Vector, "Shapes"));
        if (!l) return ToolResult::error("Could not create a layer.");
        if (l->props.locked) return ToolResult::error("The layer is locked.");
        ShapeList list = l->shapes;
        list.append(sh);
        d->setShapes(l->id, list, QObject::tr("Add %1").arg(sh.name));
        return json({{"layer", l->id.toString(QUuid::WithoutBraces)}, {"shape", sh.id.toString(QUuid::WithoutBraces)}});
    });

    add("add_text", "Adds a text layer.", schema({{"text", str("The text (may contain newlines)")}, {"x", num("Left edge in px")}, {"y", num("Top edge in px")},
                {"size", num("Font size in px (default 48)")}, {"color", str(kColorDoc)}, {"font", str("Font family (default: the app font)")},
                {"bold", boolean("")}, {"italic", boolean("")}, {"align", oneOf({"left", "center", "right"}, "")},
                {"box_width", num("Wrap to this width in px (0 = no wrapping)")}, {"name", str("Layer name")}}, {"text"}),
        false, [C](const QJsonObject& a) {
            if (!C->doc()) return noProject();
            TextContent t;
            t.text = a.value("text").toString();
            if (t.text.trimmed().isEmpty()) return ToolResult::error("text is empty.");
            t.pos = {a.value("x").toDouble(0), a.value("y").toDouble(0)};
            t.sizePx = qBound(1.0, a.value("size").toDouble(48), 2000.0);
            t.family = a.value("font").toString();
            t.bold = a.value("bold").toBool(); t.italic = a.value("italic").toBool();
            t.boxWidth = qMax(0.0, a.value("box_width").toDouble(0));
            const QString al = a.value("align").toString();
            t.align = al == "center" ? TextAlign::Center : al == "right" ? TextAlign::Right : TextAlign::Left;
            QColor c = Qt::black;
            if (a.contains("color") && !parseColor(a.value("color"), &c)) return ToolResult::error("Unknown color.");
            t.color = c;
            const QString name = a.value("name").toString().isEmpty() ? t.text.left(24) : a.value("name").toString();
            const QUuid id = C->s()->addTextLayerAboveActive(t, name);
            return json({{"id", id.toString(QUuid::WithoutBraces)}, {"name", name}});
        });

    add("list_properties", "Lists the animatable layer properties (id, unit, components, range). Use these ids with set_property.", schema({}), true, [](const QJsonObject&) {
        QJsonArray a;
        for (const PropertyDef& d : layerPropertyDefs()) {
            QJsonArray comps; for (const QString& c : d.componentNames) comps.append(c);
            a.append(QJsonObject{{"id", d.id}, {"label", d.label}, {"unit", d.unit}, {"components", comps}, {"default", d.def.c[0]},
                                 {"min", d.minV.c[0]}, {"max", d.maxV.c[0]}});
        }
        return json({{"properties", a}, {"note", "position and anchor are pixel offsets from the layer's untransformed place; scale and opacity are percentages; rotation is in degrees."}});
    });

    add("set_property", "Sets a layer property at a frame. With keyframe=true it creates a keyframe there (the property animates between keyframes). "
                        "Example: keyframe transform.position [0,0] at frame 0 and [400,0] at frame 24 to slide a layer right. See list_properties.",
        schema({{"layer", str("Layer id or name (default: the active layer)")}, {"property", str("Property id, e.g. transform.position")},
                {"value", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}, {"description", "One number per component, e.g. [x, y]; a single number for scalar properties"}}},
                {"frame", integer("Frame to set it at (default: the current frame)")}, {"keyframe", boolean("Create/update a keyframe at that frame")}}, {"property", "value"}),
        false, [C](const QJsonObject& a) {
            QString err; Layer* l = C->layer(a, "layer", &err);
            if (!l) return ToolResult::error(err);
            const PropertyDef* d = findPropertyDef(a.value("property").toString());
            if (!d) return ToolResult::error("Unknown property. Call list_properties.");
            QJsonArray v = a.value("value").isArray() ? a.value("value").toArray() : QJsonArray{a.value("value")};
            if (v.size() != d->componentNames.size()) return ToolResult::error(QString("%1 needs %2 number(s).").arg(d->id).arg(d->componentNames.size()));
            PropValue pv;
            for (int i = 0; i < v.size() && i < 4; ++i) {
                if (!v[i].isDouble()) return ToolResult::error("value must contain numbers.");
                const double lo = d->minV.c[i], hi = d->maxV.c[i];
                pv.c[i] = (hi > lo) ? qBound(lo, v[i].toDouble(), hi) : v[i].toDouble();
            }
            if (a.contains("frame")) C->doc()->setCurrentFrame(a.value("frame").toInt());
            const bool prev = C->s()->autoKey();
            if (a.value("keyframe").toBool() != prev) C->s()->setAutoKey(a.value("keyframe").toBool());
            const bool ok = C->s()->setProperties(l->id, {{d->id, pv}});
            if (C->s()->autoKey() != prev) C->s()->setAutoKey(prev);
            return ok ? ToolResult::text(QString("%1 set at frame %2.").arg(d->id).arg(C->doc()->currentFrame())) : ToolResult::error("Nothing changed (same value, or the layer is locked).");
        });

    add("render_frame", "Renders a frame and returns it as an image so you can check the result. Use it after making changes.",
        schema({{"frame", integer("Frame to render (default: the current frame)")}, {"max_width", integer("Scale down to this width in px (default 960)")}}), true, [C](const QJsonObject& a) {
            Document* d = C->doc();
            if (!d) return noProject();
            const int f = a.contains("frame") ? qBound(0, a.value("frame").toInt(), d->durationFrames() - 1) : d->currentFrame();
            ToolResult r;
            r.addImage(renderFrame(*d, f, qBound(64, a.value("max_width").toInt(960), 4096)));
            r.addText(QString("Frame %1 of %2.").arg(f).arg(d->durationFrames()));
            return r;
        });

    add("export", "Exports into the MyndFrame AI output folder (the user can open it). Formats: png (one frame), svg (vector layers of one frame), gif, png_sequence "
                  "(a folder), mp4, webm, mov (video, needs ffmpeg installed). Returns the path of the result.",
        schema({{"format", oneOf({"png", "svg", "gif", "png_sequence", "mp4", "webm", "mov"}, "")}, {"filename", str("Plain file name without folders, e.g. intro.mp4 (png_sequence: the folder name)")},
                {"first_frame", integer("Default 0")}, {"last_frame", integer("Default: the last frame")}, {"frame", integer("png/svg: the frame (default: current)")},
                {"transparent_background", boolean("gif/png_sequence: keep the background transparent")}}, {"format", "filename"}),
        false, [C](const QJsonObject& a) {
            Document* d = C->doc();
            if (!d) return noProject();
            QString err;
            const QString dir = settings::mcpOutputDir();
            const QString fmt = a.value("format").toString();
            QString name = a.value("filename").toString().trimmed();
            const QString ext = fmt == "png_sequence" ? QString() : fmt;
            if (!ext.isEmpty() && !name.endsWith("." + ext, Qt::CaseInsensitive)) name += "." + ext;
            const QString path = mcpSafeOutputPath(dir, name, &err);
            if (path.isEmpty()) return ToolResult::error(err);
            const int last = d->durationFrames() - 1;
            exporter::ExportOptions eo;
            eo.firstFrame = qBound(0, a.value("first_frame").toInt(0), last);
            eo.lastFrame = qBound(eo.firstFrame, a.value("last_frame").toInt(last), last);
            eo.transparentBackground = a.value("transparent_background").toBool();
            const int one = a.contains("frame") ? qBound(0, a.value("frame").toInt(), last) : d->currentFrame();
            bool ok = false;
            if (fmt == "png") {
                Compositor::Options o; o.frame = one; o.allowGpu = false; o.scene3dSupersample = 2; o.includeBackground = !eo.transparentBackground;
                ok = Compositor::render(*d, d->canvasRect(), o).save(path, "PNG");
                if (!ok) err = "Could not write the PNG.";
            } else if (fmt == "svg") {
                svg::Options so; so.frame = one;
                svg::Report rep;
                ok = svg::writeSvg(*d, path, so, &rep, &err);
                if (ok && !rep.summary().isEmpty()) return ToolResult::text("Saved " + path + "\n" + rep.summary());
            } else if (fmt == "gif") {
                ok = exporter::writeGif(*d, path, eo, &err);
            } else if (fmt == "png_sequence") {
                if (!QDir(path).exists() && !QDir().mkpath(path)) return ToolResult::error("Cannot create the folder.");
                ok = exporter::writePngSequence(*d, path, "frame", eo, nullptr, &err);
            } else {
                video::VideoOptions vo;
                vo.ffmpegPath = settings::ffmpegPath();
                vo.preset = fmt == "mp4" ? "h264-mp4" : fmt == "webm" ? "vp9-webm" : "prores-mov";
                vo.firstFrame = eo.firstFrame; vo.lastFrame = eo.lastFrame;
                ok = video::writeVideo(*d, path, vo, &err);
            }
            return ok ? ToolResult::text("Saved " + path) : ToolResult::error(err.isEmpty() ? "Export failed." : err);
        });

    add("save_project", "Saves the project as a .studio file into the MyndFrame AI output folder.", schema({{"filename", str("Plain file name, e.g. scene.studio")}}, {"filename"}), false, [C](const QJsonObject& a) {
        if (!C->doc()) return noProject();
        QString name = a.value("filename").toString().trimmed(), err;
        if (!name.endsWith(".studio", Qt::CaseInsensitive)) name += ".studio";
        const QString path = mcpSafeOutputPath(settings::mcpOutputDir(), name, &err);
        if (path.isEmpty()) return ToolResult::error(err);
        return C->win->saveFile(path, &err) ? ToolResult::text("Saved " + path) : ToolResult::error(err);
    });


    // ---------------------------------------------------------------- keyframes
    add("get_keyframes", "Lists the keyframes of a layer: for every animated property the frame, value and interpolation of each key. Use it to check or reuse an animation.",
        schema({{"layer", str("Layer id or name (default: the active layer)")}, {"property", str("Only this property id (default: all animated ones)")}}), true, [C](const QJsonObject& a) {
            QString err; Layer* l = C->layer(a, "layer", &err);
            if (!l) return ToolResult::error(err);
            QJsonObject props;
            for (auto it = l->tracks.begin(); it != l->tracks.end(); ++it) {
                if (it->keys.isEmpty() || (a.contains("property") && it.key() != a.value("property").toString())) continue;
                const PropertyDef* d = findPropertyDef(it.key());
                if (!d) continue;
                QJsonArray keys;
                for (const Keyframe& k : it->keys)
                    keys.append(QJsonObject{{"frame", k.frame}, {"value", valueJson(*d, k.value)}, {"in", interpKey(k.in)}, {"out", interpKey(k.out)}});
                props[it.key()] = keys;
            }
            return json({{"layer", l->props.name}, {"keyframes", props}});
        });

    add("set_keyframes", "Creates many keyframes on one property in one call (one undo step). Give 'keys' (explicit [frame, value] pairs) and/or a 'pattern' that generates them. "
                         "Values are like set_property: a number, or [x,y] for two-component properties. Patterns: "
                         "{type:'oscillate', a, b, period (frames per full cycle), start, end}: alternates a and b (wiggle, flap, bob, blink); "
                         "{type:'ramp', from_frame, to_frame, from, to, easing}: one move; "
                         "{type:'overshoot', from_frame, to_frame, from, to, overshoot (fraction of the distance, default 0.15)}: goes past the target and settles back (bouncy pop). "
                         "easing is linear, hold, ease_in, ease_out or ease_in_out. Set hold=true to make every key a hard cut (value holds until the next key).",
        schema({{"layer", str("Layer id or name (default: the active layer)")}, {"property", str("Property id, e.g. transform.rotation")},
                {"keys", QJsonObject{{"type", "array"}, {"description", "[[frame, value], ...] e.g. [[0,0],[12,30]] or for position [[0,[0,0]],[12,[100,0]]]"}, {"items", QJsonObject{{"type", "array"}}}}},
                {"pattern", QJsonObject{{"type", "object"}, {"description", "Generator, see the tool description"}}},
                {"easing", oneOf({"linear", "hold", "ease_in", "ease_out", "ease_in_out"}, "Interpolation applied to every key created")},
                {"hold", boolean("Every key holds its value until the next key (hard cuts)")}}, {"property"}),
        false, [C](const QJsonObject& a) {
            QString err; Layer* l = C->layer(a, "layer", &err);
            if (!l) return ToolResult::error(err);
            if (l->props.locked) return ToolResult::error("The layer is locked.");
            const PropertyDef* d = findPropertyDef(a.value("property").toString());
            if (!d) return ToolResult::error("Unknown property. Call list_properties.");
            const int dur = C->doc()->durationFrames();
            QVector<QPair<int, PropValue>> keys;
            for (const QJsonValue& kv : a.value("keys").toArray()) {
                const QJsonArray e = kv.toArray();
                if (e.size() < 2 || !e[0].isDouble()) return ToolResult::error("Each key must be [frame, value] (value: number or [x,y]).");
                PropValue pv; QString verr;
                QJsonArray rest; for (int q = 1; q < e.size(); ++q) rest.append(e[q]);
                const QJsonValue val = (e.size() == 2) ? e[1] : QJsonValue(rest);
                if (!readValue(*d, val, &pv, &verr)) return ToolResult::error(verr);
                keys.append({e[0].toInt(), pv});
            }
            if (a.contains("pattern")) {
                const QJsonObject pt = a.value("pattern").toObject();
                const QString type = pt.value("type").toString();
                PropValue va, vb; QString verr;
                if (type == "oscillate") {
                    if (!readValue(*d, pt.value("a"), &va, &verr) || !readValue(*d, pt.value("b"), &vb, &verr)) return ToolResult::error("oscillate needs a and b. " + verr);
                    const double period = pt.value("period").toDouble(12);
                    const int start = pt.value("start").toInt(0), end = pt.value("end").toInt(dur - 1);
                    if (period < 2) return ToolResult::error("period must be at least 2 frames.");
                    if (end <= start) return ToolResult::error("end must be after start.");
                    if (double(end - start) / (period / 2) > 5000) return ToolResult::error("That would create more than 5000 keys.");
                    for (int k = 0;; ++k) {
                        const int f = start + int(std::lround(k * period / 2.0));
                        if (f > end) break;
                        keys.append({f, k % 2 == 0 ? va : vb});
                    }
                } else if (type == "ramp" || type == "overshoot") {
                    if (!readValue(*d, pt.value("from"), &va, &verr) || !readValue(*d, pt.value("to"), &vb, &verr)) return ToolResult::error(type + " needs from and to. " + verr);
                    const int f0 = pt.value("from_frame").toInt(0), f1 = pt.value("to_frame").toInt(f0 + 12);
                    if (f1 <= f0) return ToolResult::error("to_frame must be after from_frame.");
                    keys.append({f0, va});
                    if (type == "overshoot") {
                        const double over = pt.value("overshoot").toDouble(0.15);
                        const int fp = f0 + qMax(1, int(std::lround((f1 - f0) * 0.7)));
                        if (fp < f1) keys.append({fp, mixValue(va, vb, 1.0 + over)}); 
                        // clampValue is applied again when the key is stored
                    }
                    keys.append({f1, vb});
                } else return ToolResult::error("pattern.type must be oscillate, ramp or overshoot.");
            }
            if (keys.isEmpty()) return ToolResult::error("Give 'keys' or a 'pattern'.");
            if (keys.size() > 20000) return ToolResult::error("Too many keys (max 20000).");
            EasePreset ease = EasePreset::Linear; bool useEase = false;
            if (a.contains("easing")) { if (!parseEasing(a.value("easing").toString(), &ease)) return ToolResult::error("easing must be linear, hold, ease_in, ease_out or ease_in_out."); useEase = true; }
            if (a.value("hold").toBool()) { ease = EasePreset::Hold; useEase = true; }
            PropertyTracks t = l->tracks;
            PropertyTrack& tr = t[d->id];
            for (const auto& k : keys) {
                if (k.first < 0) return ToolResult::error("Frames start at 0.");
                PropValue v = k.second;
                for (int i = 0; i < d->componentNames.size() && i < 4; ++i) { const double lo = d->minV.c[i], hi = d->maxV.c[i]; if (hi > lo) v.c[i] = qBound(lo, v.c[i], hi); }
                tr.setKey(*d, k.first, v);
            }
            if (useEase) for (const auto& k : keys) tr.applyEase(k.first, ease, ease == EasePreset::Hold ? false : true, true);
            C->doc()->editTracks(l->id, t, QObject::tr("Set Keyframes"));
            return ToolResult::text(QString("%1 keyframe(s) on %2 / %3.").arg(keys.size()).arg(l->props.name, d->id));
        });

    // ---------------------------------------------------------------- shapes
    add("list_shapes", "Lists the shapes of a vector layer with index, id, name, bounds, fill and stroke, so they can be changed with update_shape or removed with delete_shape.",
        schema({{"layer", str("Vector layer id or name (default: the active layer)")}}), true, [C](const QJsonObject& a) {
            QString err; Layer* l = C->layer(a, "layer", &err);
            if (!l) return ToolResult::error(err);
            if (l->type != LayerType::Vector) return ToolResult::error("That layer is not a vector layer.");
            QJsonArray arr;
            for (int i = 0; i < l->shapes.size(); ++i) {
                const VectorShape& sh = l->shapes[i];
                const QRectF b = sh.bounds();
                arr.append(QJsonObject{{"index", i}, {"id", sh.id.toString(QUuid::WithoutBraces)}, {"name", sh.name}, {"closed", sh.closed}, {"nodes", sh.nodes.size()},
                                       {"bounds", QJsonArray{b.x(), b.y(), b.width(), b.height()}},
                                       {"fill", sh.fill.type == Paint::None ? QString("none") : sh.fill.type == Paint::Solid ? hex(sh.fill.color) : QString("gradient")},
                                       {"stroke", sh.stroke.enabled ? hex(sh.stroke.color) : QString("none")}, {"stroke_width", sh.stroke.width}});
            }
            return json({{"layer", l->props.name}, {"shapes", arr}});
        });

    add("update_shape", "Changes one existing shape of a vector layer without redrawing the layer: rename, recolor, move, scale, rotate or replace its points. One undo step.",
        schema({{"layer", str("Vector layer id or name (default: the active layer)")}, {"shape", str("Shape id, name or index from list_shapes")},
                {"name", str("New name")}, {"fill", str(QString("Fill color or 'none'. ") + kColorDoc)}, {"stroke", str("Outline color or 'none'")}, {"stroke_width", num("")},
                {"move", QJsonObject{{"type", "array"}, {"description", "[dx, dy] in px"}, {"items", QJsonObject{{"type", "number"}}}}},
                {"scale", QJsonObject{{"type", "array"}, {"description", "[sx, sy] factors about the shape's center (1 = unchanged)"}, {"items", QJsonObject{{"type", "number"}}}}},
                {"rotate", num("Degrees about the shape's center (clockwise)")},
                {"points", QJsonObject{{"type", "array"}, {"description", "Replace the shape with this point list [[x,y],...]"}, {"items", QJsonObject{{"type", "array"}}}}},
                {"curve", oneOf({"straight", "smooth"}, "With points: smooth curve through them")}, {"closed", boolean("With points: close the path")}}, {"shape"}),
        false, [C](const QJsonObject& a) {
            QString err; Layer* l = C->layer(a, "layer", &err);
            if (!l) return ToolResult::error(err);
            if (l->type != LayerType::Vector) return ToolResult::error("That layer is not a vector layer.");
            if (l->props.locked) return ToolResult::error("The layer is locked.");
            const int i = findShapeIndex(*l, a.value("shape"));
            if (i < 0) return ToolResult::error("No such shape. Call list_shapes.");
            ShapeList list = l->shapes;
            VectorShape& sh = list[i];
            if (a.contains("name")) sh.name = a.value("name").toString();
            if (a.contains("fill")) {
                if (a.value("fill").toString().toLower() == "none") sh.fill.type = Paint::None;
                else { QColor c; if (!parseColor(a.value("fill"), &c)) return ToolResult::error("Unknown fill color."); sh.fill.type = Paint::Solid; sh.fill.color = c; }
            }
            if (a.contains("stroke")) {
                if (a.value("stroke").toString().toLower() == "none") sh.stroke.enabled = false;
                else { QColor c; if (!parseColor(a.value("stroke"), &c)) return ToolResult::error("Unknown stroke color."); sh.stroke.enabled = true; sh.stroke.color = c; }
            }
            if (a.contains("stroke_width")) { sh.stroke.width = qBound(0.0, a.value("stroke_width").toDouble(), 500.0); sh.stroke.enabled = sh.stroke.width > 0; }
            if (a.contains("points")) {
                QVector<PathNode> nodes;
                for (const QJsonValue& v : a.value("points").toArray()) {
                    const QJsonArray p = v.toArray();
                    if (p.size() != 2) return ToolResult::error("Each point must be [x, y].");
                    PathNode n; n.pos = {p[0].toDouble(), p[1].toDouble()}; nodes.append(n);
                }
                if (nodes.size() < 2) return ToolResult::error("A path needs at least 2 points.");
                sh.nodes = nodes;
                sh.closed = a.contains("closed") ? a.value("closed").toBool() : nodes.size() >= 3;
                if (a.value("curve").toString() == "smooth") smoothNodes(sh.nodes, sh.closed, 1.0);
            }
            const QRectF b = sh.bounds();
            QTransform t;
            bool xf = false;
            const QJsonArray sc = a.value("scale").toArray();
            if (sc.size() == 2 || a.contains("rotate")) {
                t.translate(b.center().x(), b.center().y());
                if (a.contains("rotate")) t.rotate(a.value("rotate").toDouble());
                if (sc.size() == 2) t.scale(sc[0].toDouble(1), sc[1].toDouble(1));
                t.translate(-b.center().x(), -b.center().y());
                xf = true;
            }
            if (xf) sh.transform(t);
            const QJsonArray mv = a.value("move").toArray();
            if (mv.size() == 2) sh.translate({mv[0].toDouble(), mv[1].toDouble()});
            if (list == l->shapes) return ToolResult::error("Nothing changed.");
            C->doc()->setShapes(l->id, list, QObject::tr("Edit %1").arg(sh.name));
            return ToolResult::text("Shape updated.");
        });

    add("delete_shape", "Removes shapes from a vector layer (one undo step).", schema({{"layer", str("Vector layer id or name (default: the active layer)")},
        {"shapes", QJsonObject{{"type", "array"}, {"description", "Shape ids, names or indices from list_shapes"}, {"items", QJsonObject{}}}}}, {"shapes"}), false, [C](const QJsonObject& a) {
            QString err; Layer* l = C->layer(a, "layer", &err);
            if (!l) return ToolResult::error(err);
            if (l->type != LayerType::Vector) return ToolResult::error("That layer is not a vector layer.");
            if (l->props.locked) return ToolResult::error("The layer is locked.");
            QSet<int> kill;
            for (const QJsonValue& v : a.value("shapes").toArray()) { const int i = findShapeIndex(*l, v); if (i < 0) return ToolResult::error("No such shape. Call list_shapes."); kill.insert(i); }
            if (kill.isEmpty()) return ToolResult::error("shapes is empty.");
            ShapeList list;
            for (int i = 0; i < l->shapes.size(); ++i) if (!kill.contains(i)) list.append(l->shapes[i]);
            C->doc()->setShapes(l->id, list, QObject::tr("Delete Shapes"));
            return ToolResult::text(QString("Deleted %1 shape(s).").arg(kill.size()));
        });

    // ---------------------------------------------------------------- layers
    add("duplicate_layer", "Duplicates a layer (shapes, keyframes and all) right above it.", schema({{"layer", str("Layer id or name (default: the active layer)")}, {"name", str("Name of the copy")}}), false, [C](const QJsonObject& a) {
        QString err; Layer* l = C->layer(a, "layer", &err);
        if (!l) return ToolResult::error(err);
        const QUuid id = C->doc()->duplicateLayer(l->id);
        if (id.isNull()) return ToolResult::error("Could not duplicate that layer.");
        if (a.contains("name") && !a.value("name").toString().isEmpty()) { Layer* c = C->doc()->findLayer(id); LayerProps p = c->props; p.name = a.value("name").toString(); C->doc()->setLayerProps(id, p); }
        return json({{"id", id.toString(QUuid::WithoutBraces)}, {"name", C->doc()->findLayer(id)->props.name}});
    });

    add("mirror_layer", "Duplicates a VECTOR layer as its left/right mirror image (shapes flipped, and its position, anchor and rotation keyframes mirrored too, so a right arm becomes a matching left arm). "
                        "Set in_place=true to flip the layer itself instead of making a copy.",
        schema({{"layer", str("Vector layer id or name (default: the active layer)")}, {"axis_x", num("Canvas x of the mirror line in px (default: the canvas center)")},
                {"name", str("Name of the mirrored layer")}, {"in_place", boolean("Flip the layer itself")}}), false, [C](const QJsonObject& a) {
            QString err; Layer* l = C->layer(a, "layer", &err);
            if (!l) return ToolResult::error(err);
            if (l->type != LayerType::Vector) return ToolResult::error("mirror_layer works on vector layers. For other layers set transform.scale to [-100, 100] with the anchor on the mirror line.");
            Document* d = C->doc();
            const double cx = d->comp().width / 2.0;
            const double axis = a.contains("axis_x") ? a.value("axis_x").toDouble() : cx;
            const bool inPlace = a.value("in_place").toBool();
            d->undoStack()->beginMacro(QObject::tr("Mirror Layer"));
            QUuid id = l->id;
            if (!inPlace) {
                id = d->duplicateLayer(l->id);
                if (id.isNull()) { d->undoStack()->endMacro(); return ToolResult::error("Could not duplicate that layer."); }
            }
            Layer* m = d->findLayer(id);
            QTransform t; t.translate(axis, 0); t.scale(-1, 1); t.translate(-axis, 0);
            ShapeList list = m->shapes;
            for (VectorShape& sh : list) sh.transform(t);
            d->setShapes(id, list, QObject::tr("Mirror Shapes"));
            PropertyTracks tr = m->tracks;
            auto flipTrack = [&](const char* pid, const std::function<void(PropValue&)>& f) {
                if (!tr.contains(pid)) return;
                PropertyTrack& pt = tr[pid];
                f(pt.base);
                for (Keyframe& k : pt.keys) {
                    f(k.value);
                    k.spatialIn.setX(-k.spatialIn.x()); k.spatialOut.setX(-k.spatialOut.x());
                }
            };
            flipTrack("transform.position", [](PropValue& v) { v.c[0] = -v.c[0]; });
            flipTrack("transform.anchor", [&](PropValue& v) { v.c[0] = 2 * (axis - cx) - v.c[0]; });
            flipTrack("transform.rotation", [](PropValue& v) { v.c[0] = -v.c[0]; });
            d->editTracks(id, tr, QObject::tr("Mirror Keyframes"));
            if (!inPlace) {
                LayerProps p = d->findLayer(id)->props;
                p.name = a.value("name").toString().isEmpty() ? l->props.name + " mirrored" : a.value("name").toString();
                d->setLayerProps(id, p);
            }
            d->undoStack()->endMacro();
            return json({{"id", id.toString(QUuid::WithoutBraces)}, {"name", d->findLayer(id)->props.name}});
        });

    add("group_layers", "Puts layers into a new group, the way to parent them: moving, rotating or scaling the group (or keyframing its transform) carries every layer inside with it. "
                        "Example: group the hammer with the hand so one rotation swings both. Use set_pivot_at_point on the group to choose the point it turns around.",
        schema({{"layers", QJsonObject{{"type", "array"}, {"description", "Layer ids or names (at least 1)"}, {"items", QJsonObject{{"type", "string"}}}}}, {"name", str("Group name")}}, {"layers"}), false, [C](const QJsonObject& a) {
            Document* d = C->doc();
            if (!d) return noProject();
            QVector<QUuid> ids;
            for (const QJsonValue& v : a.value("layers").toArray()) {
                QString err; Layer* l = C->layer(QJsonObject{{"layer", v.toString()}}, "layer", &err);
                if (!l) return ToolResult::error(err);
                if (l->props.locked) return ToolResult::error(QString("Layer '%1' is locked.").arg(l->props.name));
                ids.append(l->id);
            }
            if (ids.isEmpty()) return ToolResult::error("layers is empty.");
            d->undoStack()->beginMacro(QObject::tr("Group Layers"));
            const QUuid gid = d->groupLayer(ids[0]);
            if (gid.isNull()) { d->undoStack()->endMacro(); return ToolResult::error("Could not group."); }
            for (int i = 1; i < ids.size(); ++i) d->moveLayer(ids[i], gid, int(d->findLayer(gid)->children.size()));
            if (a.contains("name") && !a.value("name").toString().isEmpty()) { LayerProps p = d->findLayer(gid)->props; p.name = a.value("name").toString(); d->setLayerProps(gid, p); }
            d->undoStack()->endMacro();
            return json({{"id", gid.toString(QUuid::WithoutBraces)}, {"name", d->findLayer(gid)->props.name}});
        });

    add("set_pivot_at_point", "Sets the point a layer rotates and scales around to a canvas pixel position (shoulder, hinge, head base), without moving the layer's content. "
                              "Use it before keyframing rotation. Do it while the layer's position is at its start value.",
        schema({{"layer", str("Layer id or name (default: the active layer)")}, {"x", num("Canvas x in px")}, {"y", num("Canvas y in px")}}, {"x", "y"}), false, [C](const QJsonObject& a) {
            QString err; Layer* l = C->layer(a, "layer", &err);
            if (!l) return ToolResult::error(err);
            Document* d = C->doc();
            const int frame = d->currentFrame();
            d->setCurrentFrame(0);
            const bool prev = C->s()->autoKey();
            if (prev) C->s()->setAutoKey(false);
            const bool ok = C->s()->setProperties(l->id, {{"transform.anchor", PropValue::of(a.value("x").toDouble() - d->comp().width / 2.0, a.value("y").toDouble() - d->comp().height / 2.0)}});
            if (prev) C->s()->setAutoKey(true);
            d->setCurrentFrame(frame);
            return ok ? ToolResult::text("Pivot set.") : ToolResult::error("Nothing changed (already there, or the layer is locked).");
        });

    // ---------------------------------------------------------------- rendering, audio, batch
    add("render_frames", "Renders several frames into one contact-sheet image (each labeled with its frame number) to check motion in a single look. Give 'frames', or first/last/count for evenly spaced ones.",
        schema({{"frames", QJsonObject{{"type", "array"}, {"description", "Frame numbers, at most 24"}, {"items", QJsonObject{{"type", "integer"}}}}},
                {"first_frame", integer("")}, {"last_frame", integer("")}, {"count", integer("Number of evenly spaced frames from first to last (default 8)")},
                {"columns", integer("Columns of the sheet (default 4)")}, {"cell_width", integer("Width of one frame in px (default 360)")}}), true, [C](const QJsonObject& a) {
            Document* d = C->doc();
            if (!d) return noProject();
            const int last = d->durationFrames() - 1;
            QVector<int> fr;
            if (a.contains("frames")) { for (const QJsonValue& v : a.value("frames").toArray()) fr.append(qBound(0, v.toInt(), last)); }
            else {
                const int f0 = qBound(0, a.value("first_frame").toInt(0), last), f1 = qBound(f0, a.value("last_frame").toInt(last), last);
                const int n = qBound(1, a.value("count").toInt(8), 24);
                for (int i = 0; i < n; ++i) fr.append(n == 1 ? f0 : f0 + int(std::lround(double(f1 - f0) * i / (n - 1))));
            }
            if (fr.isEmpty() || fr.size() > 24) return ToolResult::error("Give 1 to 24 frames.");
            const int cols = qBound(1, a.value("columns").toInt(4), 8), cw = qBound(80, a.value("cell_width").toInt(360), 960);
            const int ch = qMax(1, int(std::lround(double(cw) * d->comp().height / d->comp().width)));
            const int rows = (fr.size() + cols - 1) / cols;
            QImage sheet(cols * cw, rows * ch, QImage::Format_ARGB32_Premultiplied);
            sheet.fill(QColor(40, 40, 40));
            QPainter p(&sheet);
            for (int i = 0; i < fr.size(); ++i) {
                const QImage im = renderFrame(*d, fr[i], cw);
                const QPoint o((i % cols) * cw, (i / cols) * ch);
                p.drawImage(o, im);
                p.setPen(Qt::NoPen); p.setBrush(QColor(0, 0, 0, 170));
                p.drawRect(QRect(o, QSize(54, 18)));
                p.setPen(Qt::white); p.drawText(QRect(o, QSize(54, 18)), Qt::AlignCenter, QString::number(fr[i]));
            }
            p.end();
            ToolResult r;
            r.addImage(sheet);
            QStringList l; for (int f : fr) l << QString::number(f);
            r.addText("Frames: " + l.join(", "));
            return r;
        });

    add("add_audio", "Puts an audio file (WAV always; MP3/OGG/FLAC when the build can decode them) on a new audio layer so it plays with the animation and is included in video exports. "
                     "The file must be inside the MyndFrame AI output folder (give just its file name).",
        schema({{"file", str("File name inside the AI output folder")}, {"start_frame", integer("Frame where the sound starts (default 0)")}}, {"file"}), false, [C](const QJsonObject& a) {
            Document* d = C->doc();
            if (!d) return noProject();
            QString perr;
            const QString path = mcpSafeOutputPath(settings::mcpOutputDir(), a.value("file").toString(), &perr);
            if (path.isEmpty()) return ToolResult::error(perr);
            if (!QFileInfo::exists(path)) return ToolResult::error("No such file in the AI output folder: " + a.value("file").toString());
            QString derr;
            AudioClipPtr clip = decodeAudioFile(path, &derr);
            if (!clip) return ToolResult::error("Cannot read that audio: " + derr);
            const QUuid id = C->s()->addAudioLayerAboveActive(clip, qMax(0, a.value("start_frame").toInt(0)));
            if (id.isNull()) return ToolResult::error("Could not add the audio layer.");
            return json({{"id", id.toString(QUuid::WithoutBraces)}, {"seconds", clip->duration()}});
        });

    add("batch", "Runs several tool calls in order as ONE undo step; if any call fails, everything done so far in the batch is undone and the error says which call failed. "
                 "Use it to build a whole character or scene in one go. Not allowed inside a batch: batch, new_project, undo, redo, render_frame, render_frames, export, save_project.",
        schema({{"calls", QJsonObject{{"type", "array"}, {"description", "[{tool:'add_shape', arguments:{...}}, ...] (at most 500)"}, {"items", QJsonObject{{"type", "object"}}}}}}, {"calls"}), false, [C, fns](const QJsonObject& a) {
            Document* d = C->doc();
            if (!d) return noProject();
            const QJsonArray calls = a.value("calls").toArray();
            if (calls.isEmpty()) return ToolResult::error("calls is empty.");
            if (calls.size() > 500) return ToolResult::error("At most 500 calls per batch.");
            static const QSet<QString> banned = {"batch", "new_project", "undo", "redo", "render_frame", "render_frames", "export", "save_project"};
            for (int i = 0; i < calls.size(); ++i) {
                const QString t = calls[i].toObject().value("tool").toString();
                if (!fns->count(t)) return ToolResult::error(QString("call %1: unknown tool '%2'.").arg(i).arg(t));
                if (banned.contains(t)) return ToolResult::error(QString("call %1: '%2' cannot be used inside a batch.").arg(i).arg(t));
            }
            QUndoStack* us = d->undoStack();
            const int before = us->index();
            us->beginMacro(QObject::tr("AI Batch"));
            QJsonArray results;
            for (int i = 0; i < calls.size(); ++i) {
                const QJsonObject c = calls[i].toObject();
                const ToolResult r = (*fns)[c.value("tool").toString()](c.value("arguments").toObject());
                if (r.isError) {
                    us->endMacro();
                    while (us->index() > before && us->canUndo()) us->undo();
                    return ToolResult::error(QString("Batch stopped at call %1 (%2): %3 Nothing was changed.").arg(i).arg(c.value("tool").toString(), firstText(r)));
                }
                results.append(firstText(r));
            }
            us->endMacro();
            return json({{"calls", calls.size()}, {"results", results}});
        });

    auto stepTool = [&](const QString& name, bool undo) {
        add(name, undo ? "Undoes the last change(s) in the project." : "Redoes change(s) that were undone.", schema({{"steps", integer("How many (default 1)")}}), false, [C, undo](const QJsonObject& a) {
            Document* d = C->doc();
            if (!d) return noProject();
            const int n = qBound(1, a.value("steps").toInt(1), 100);
            int done = 0;
            for (; done < n && (undo ? d->undoStack()->canUndo() : d->undoStack()->canRedo()); ++done) undo ? d->undoStack()->undo() : d->undoStack()->redo();
            return ToolResult::text(QString("%1 step(s).").arg(done));
        });
    };
    stepTool("undo", true);
    stepTool("redo", false);
}

}  // namespace mynd
