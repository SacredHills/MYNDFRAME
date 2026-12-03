#include "Core/SvgExport.h"

#include <QFile>
#include <QSaveFile>
#include <QTextStream>
#include <cmath>

namespace mynd::svg {

QString Report::summary() const {
    QStringList p;
    if (skippedRaster) p << QObject::tr("%n raster layer(s)", nullptr, skippedRaster);
    if (skippedText) p << QObject::tr("%n text layer(s)", nullptr, skippedText);
    if (skippedSymbols) p << QObject::tr("%n symbol layer(s)", nullptr, skippedSymbols);
    if (skipped3D) p << QObject::tr("%n 3D layer(s)", nullptr, skipped3D);
    QString s = p.isEmpty() ? QString() : QObject::tr("Not included: %1.").arg(p.join(", "));
    if (ignoredEffects) s += (s.isEmpty() ? "" : " ") + QObject::tr("Effects, masks, mattes and blend modes were ignored on %n layer(s).", nullptr, ignoredEffects);
    return s;
}

static QString num(double v) {
    if (std::fabs(v) < 1e-9) return "0";
    QString s = QString::number(v, 'f', 4);
    if (s.contains('.')) { while (s.endsWith('0')) s.chop(1); if (s.endsWith('.')) s.chop(1); }
    return s;
}
static QString colorHex(const QColor& c) { return QString("#%1%2%3").arg(c.red(), 2, 16, QChar('0')).arg(c.green(), 2, 16, QChar('0')).arg(c.blue(), 2, 16, QChar('0')); }
static QString xml(QString s) { return s.toHtmlEscaped().replace('"', "&quot;"); }

static QString pathData(const VectorShape& s) {
    const QPainterPath pp = s.path();
    QString d;
    for (int i = 0; i < pp.elementCount(); ++i) {
        const auto e = pp.elementAt(i);
        switch (e.type) {
        case QPainterPath::MoveToElement: d += QString("M%1 %2").arg(num(e.x), num(e.y)); break;
        case QPainterPath::LineToElement: d += QString("L%1 %2").arg(num(e.x), num(e.y)); break;
        case QPainterPath::CurveToElement: {
            const auto c2 = pp.elementAt(i + 1), end = pp.elementAt(i + 2);
            d += QString("C%1 %2 %3 %4 %5 %6").arg(num(e.x), num(e.y), num(c2.x), num(c2.y), num(end.x), num(end.y));
            i += 2; break;
        }
        default: break;
        }
    }
    if (s.closed) d += "Z";
    return d;
}

namespace {
struct Writer {
    QString defs, body;
    int gradId = 0;
    Report* rep;

    QString fillAttr(const VectorShape& s) {
        if (!s.closed || s.fill.type == Paint::None) return " fill=\"none\"";
        if (s.fill.type == Paint::LinearGradient && s.fill.stops.size() >= 2) {
            const QString id = QString("g%1").arg(++gradId);
            defs += QString("<linearGradient id=\"%1\" gradientUnits=\"userSpaceOnUse\" x1=\"%2\" y1=\"%3\" x2=\"%4\" y2=\"%5\">")
                        .arg(id, num(s.fill.gradStart.x()), num(s.fill.gradStart.y()), num(s.fill.gradEnd.x()), num(s.fill.gradEnd.y()));
            for (const auto& st : s.fill.stops)
                defs += QString("<stop offset=\"%1\" stop-color=\"%2\" stop-opacity=\"%3\"/>").arg(num(st.t), colorHex(st.color), num(st.color.alphaF()));
            defs += "</linearGradient>\n";
            return QString(" fill=\"url(#%1)\"").arg(id);
        }
        const QColor c = s.fill.type == Paint::LinearGradient && !s.fill.stops.isEmpty() ? s.fill.stops.first().color : s.fill.color;
        return QString(" fill=\"%1\"%2").arg(colorHex(c), c.alphaF() < 1 ? QString(" fill-opacity=\"%1\"").arg(num(c.alphaF())) : QString());
    }
    QString strokeAttr(const VectorShape& s) {
        if (!s.stroke.enabled || s.stroke.width <= 0 || s.stroke.color.alpha() == 0) return " stroke=\"none\"";
        const char* cap = s.stroke.cap == Qt::FlatCap ? "butt" : s.stroke.cap == Qt::SquareCap ? "square" : "round";
        const char* join = s.stroke.join == Qt::BevelJoin ? "bevel" : s.stroke.join == Qt::MiterJoin || s.stroke.join == Qt::SvgMiterJoin ? "miter" : "round";
        return QString(" stroke=\"%1\" stroke-width=\"%2\" stroke-linecap=\"%3\" stroke-linejoin=\"%4\"%5")
            .arg(colorHex(s.stroke.color), num(s.stroke.width), cap, join,
                 s.stroke.color.alphaF() < 1 ? QString(" stroke-opacity=\"%1\"").arg(num(s.stroke.color.alphaF())) : QString());
    }

    void layer(const Layer& l, int frame, const QPointF& center, int depth) {
        if (l.type == LayerType::Audio || !l.props.visible) return;
        if (l.type == LayerType::Raster) { ++rep->skippedRaster; return; }
        if (l.type == LayerType::Text) { ++rep->skippedText; return; }
        if (l.type == LayerType::Symbol || l.type == LayerType::Animation) { ++rep->skippedSymbols; return; }
        if (l.type == LayerType::Scene3D) { ++rep->skipped3D; return; }
        const LayerXform xf = l.xformAt(frame);
        const double opacity = l.props.opacity * xf.opacity;
        if (opacity <= 0) return;
        if (l.fx.any() || l.props.blend != BlendMode::Normal) ++rep->ignoredEffects;
        ++rep->layers;
        const QString pad(depth * 2, ' ');
        QString attrs = QString(" id=\"%1\"").arg(xml("layer-" + l.id.toString(QUuid::WithoutBraces)));
        if (!l.props.name.isEmpty()) attrs += QString(" data-name=\"%1\"").arg(xml(l.props.name));
        if (!xf.isIdentity()) {
            const QTransform m = xf.matrix(center);
            attrs += QString(" transform=\"matrix(%1 %2 %3 %4 %5 %6)\"").arg(num(m.m11()), num(m.m12()), num(m.m21()), num(m.m22()), num(m.dx()), num(m.dy()));
        }
        if (opacity < 1) attrs += QString(" opacity=\"%1\"").arg(num(opacity));
        body += QString("%1<g%2>\n").arg(pad, attrs);
        if (l.type == LayerType::Vector) {
            for (const VectorShape& s : l.shapesAt(frame)) {
                if (s.nodes.isEmpty()) continue;
                ++rep->shapes;
                body += QString("%1  <path%2 d=\"%3\"%4%5/>\n").arg(pad, s.name.isEmpty() ? QString() : QString(" data-name=\"%1\"").arg(xml(s.name)), pathData(s), fillAttr(s), strokeAttr(s));
            }
        } else {
            for (const auto& c : l.children) layer(*c, frame, center, depth + 1);
        }
        body += pad + "</g>\n";
    }
};
}  // namespace

QByteArray toSvg(const Document& doc, const Options& opt, Report* report) {
    Report local; Report* rep = report ? report : &local;
    *rep = Report{};
    const int frame = opt.frame >= 0 ? opt.frame : doc.currentFrame();
    const int w = doc.comp().width, h = doc.comp().height;
    Writer wr; wr.rep = rep;
    for (const auto& c : doc.root()->children) wr.layer(*c, frame, QPointF(w / 2.0, h / 2.0), 1);
    QString out;
    out += "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
    out += QString("<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"%1\" height=\"%2\" viewBox=\"0 0 %1 %2\">\n").arg(w).arg(h);
    if (!wr.defs.isEmpty()) out += "<defs>\n" + wr.defs + "</defs>\n";
    if (opt.includeBackground && doc.comp().background.alpha() > 0) {
        const QColor bg = doc.comp().background;
        out += QString("<rect width=\"%1\" height=\"%2\" fill=\"%3\"%4/>\n").arg(w).arg(h).arg(colorHex(bg), bg.alphaF() < 1 ? QString(" fill-opacity=\"%1\"").arg(num(bg.alphaF())) : QString());
    }
    out += wr.body + "</svg>\n";
    return out.toUtf8();
}

bool writeSvg(const Document& doc, const QString& path, const Options& opt, Report* report, QString* error) {
    const QByteArray data = toSvg(doc, opt, report);
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size() || !f.commit()) {
        if (error) *error = QObject::tr("Could not write %1.").arg(path);
        return false;
    }
    return true;
}

}  // namespace mynd::svg
