#include <QtTest>
#include <QJsonDocument>
#include <QTcpSocket>
#include <QTemporaryDir>

#include "TestEnv.h"
#include "Core/Settings.h"
#include "Mcp/McpServer.h"
#include "UI/McpTools.h"
#include "UI/MainWindow.h"
#include "UI/Workspaces.h"

using namespace mynd;
using namespace mynd::mcp;

// Model Context Protocol server: the protocol, the local HTTP transport and the MyndFrame tools.
class TestMcp : public QObject {
    Q_OBJECT
    static QJsonObject req(int id, const QString& method, const QJsonObject& params = {}) {
        return {{"jsonrpc", "2.0"}, {"id", id}, {"method", method}, {"params", params}};
    }
    // minimal HTTP client against the in-process server (needs the event loop, so it polls)
    struct Http { int code = 0; QByteArray body; };
    Http post(quint16 port, const QByteArray& body, const QByteArray& extraHeaders = {}, const QByteArray& method = "POST", const QByteArray& host = {}, const QByteArray& path = "/mcp") {
        QTcpSocket s;
        s.connectToHost("127.0.0.1", port);
        if (!s.waitForConnected(2000)) return {};
        QByteArray r = method + " " + path + " HTTP/1.1\r\nHost: " + (host.isEmpty() ? "127.0.0.1:" + QByteArray::number(port) : host) + "\r\n" + extraHeaders +
                       "Content-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body;
        s.write(r);
        QByteArray resp;
        QElapsedTimer t; t.start();
        while (t.elapsed() < 5000 && (s.state() != QAbstractSocket::UnconnectedState || s.bytesAvailable())) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
            s.waitForReadyRead(20);
            resp += s.readAll();
        }
        resp += s.readAll();
        Http h; h.code = resp.mid(9, 3).toInt();
        const int he = resp.indexOf("\r\n\r\n");
        if (he >= 0) h.body = resp.mid(he + 4);
        return h;
    }
    static QJsonObject call(Server& srv, const QString& tool, const QJsonObject& args) {
        const auto r = srv.handleMessage(req(1, "tools/call", {{"name", tool}, {"arguments", args}}));
        return r ? r->value("result").toObject() : QJsonObject{{"rpcError", true}};
    }
    static QString textOf(const QJsonObject& res) { for (const QJsonValue& v : res.value("content").toArray()) if (v.toObject().value("type") == "text") return v.toObject().value("text").toString(); return {}; }

private slots:
    void protocolBasics() {
        Server srv;
        srv.setServerInfo("t", "1", "hello");
        srv.addTool({"echo", "Echoes", QJsonObject{{"type", "object"}}, true, [](const QJsonObject& a) { return ToolResult::text(a.value("x").toString()); }});
        const auto init = srv.handleMessage(req(1, "initialize", {{"protocolVersion", "2025-03-26"}}));
        QVERIFY(init);
        QCOMPARE(init->value("result").toObject().value("protocolVersion").toString(), QString("2025-03-26"));
        QCOMPARE(init->value("result").toObject().value("instructions").toString(), QString("hello"));
        QVERIFY(init->value("result").toObject().value("capabilities").toObject().contains("tools"));
        QCOMPARE(srv.handleMessage(req(2, "initialize", {{"protocolVersion", "1999-01-01"}}))->value("result").toObject().value("protocolVersion").toString(), QString("2025-06-18"));
        QVERIFY(!srv.handleMessage({{"jsonrpc", "2.0"}, {"method", "notifications/initialized"}}));          // notification: no answer
        QVERIFY(srv.handleMessage(req(3, "ping"))->contains("result"));
        const auto list = srv.handleMessage(req(4, "tools/list"))->value("result").toObject().value("tools").toArray();
        QCOMPARE(list.size(), 1);
        QCOMPARE(list[0].toObject().value("name").toString(), QString("echo"));
        QCOMPARE(srv.handleMessage(req(5, "nope"))->value("error").toObject().value("code").toInt(), -32601);
        QCOMPARE(srv.handleMessage(req(6, "tools/call", {{"name", "missing"}}))->value("error").toObject().value("code").toInt(), -32602);
        QCOMPARE(textOf(call(srv, "echo", {{"x", "hi"}})), QString("hi"));
    }

    void httpTransportChecksTokenHostOriginAndPath() {
        Server srv;
        srv.addTool({"echo", "Echoes", QJsonObject{{"type", "object"}}, true, [](const QJsonObject&) { return ToolResult::text("pong"); }});
        QVERIFY(srv.listen(0, "s3cret"));
        const quint16 p = srv.port();
        const QByteArray body = QJsonDocument(req(1, "tools/call", {{"name", "echo"}})).toJson(QJsonDocument::Compact);
        const QByteArray auth = "Authorization: Bearer s3cret\r\n";
        QCOMPARE(post(p, body).code, 401);                                                                       // no token
        QCOMPARE(post(p, body, "Authorization: Bearer wrong\r\n").code, 401);
        const Http ok = post(p, body, auth);
        QCOMPARE(ok.code, 200);
        QVERIFY(QString::fromUtf8(ok.body).contains("pong"));
        QCOMPARE(post(p, body, auth, "POST", "evil.example.com").code, 403);                                    // DNS rebinding
        QCOMPARE(post(p, body, auth + "Origin: https://evil.example.com\r\n").code, 403);
        QCOMPARE(post(p, body, auth + "Origin: http://localhost:3000\r\n").code, 200);
        QCOMPARE(post(p, body, auth, "GET").code, 405);
        QCOMPARE(post(p, body, auth, "POST", {}, "/other").code, 404);
        QCOMPARE(post(p, "{not json", auth).code, 400);
        QCOMPARE(post(p, "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}", auth).code, 202);
        const Http batch = post(p, "[" + body + "," + body + "]", auth);
        QCOMPARE(QJsonDocument::fromJson(batch.body).array().size(), 2);
        srv.close();
        QVERIFY(!srv.isListening());
    }

    void outputPathsStayInsideTheOutputFolder() {
        QTemporaryDir d; QString err;
        QVERIFY(!mcpSafeOutputPath(d.path(), "../x.png", &err).isEmpty() == false);
        QVERIFY(mcpSafeOutputPath(d.path(), "a/b.png", &err).isEmpty());
        QVERIFY(mcpSafeOutputPath(d.path(), "a\\b.png", &err).isEmpty());
        QVERIFY(mcpSafeOutputPath(d.path(), "C:evil.png", &err).isEmpty());
        QVERIFY(mcpSafeOutputPath(d.path(), ".hidden", &err).isEmpty());
        QVERIFY(mcpSafeOutputPath(d.path(), "", &err).isEmpty());
        QCOMPARE(mcpSafeOutputPath(d.path(), "ok.png", &err), QDir(d.path()).filePath("ok.png"));
    }

    void toolsMakeAnimateRenderAndExport() {
        QTemporaryDir out;
        const QString oldDir = settings::mcpOutputDir();
        settings::setMcpOutputDir(out.path());
        for (const QString& n : WorkspaceManager::presetNames()) settings::removePresetLayout(n);
        MainWindow w;
        CompositionSettings cs; cs.width = 200; cs.height = 120; cs.durationFrames = 24; cs.fps = {24, 1}; cs.background = Qt::white;
        w.newDocument(cs, false);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        Server srv;
        registerMcpTools(srv, &w);
        QVERIFY(srv.tools().size() >= 12);
        Document* doc = w.document();

        // modified project is protected
        call(srv, "add_layer", {{"type", "vector"}, {"name", "Art"}});
        QVERIFY(doc->isModified());
        QVERIFY(call(srv, "new_project", {}).value("isError").toBool());

        QCOMPARE(doc->root()->children.size(), size_t(1));
        const QJsonObject shape = call(srv, "add_shape", {{"shape", "rectangle"}, {"x", 20}, {"y", 20}, {"width", 60}, {"height", 40}, {"fill", "#ff0000"}, {"stroke", "none"}});
        QVERIFY2(!shape.value("isError").toBool(), qPrintable(textOf(shape)));
        QVERIFY(call(srv, "add_shape", {{"shape", "ellipse"}, {"x", 100}, {"y", 20}, {"width", 60}, {"height", 60}, {"fill", "tomato"}}).value("isError").toBool() == false);
        QVERIFY(call(srv, "add_shape", {{"shape", "rectangle"}, {"fill", "notacolor"}}).value("isError").toBool());
        QVERIFY(call(srv, "add_shape", {{"shape", "hexagon"}}).value("isError").toBool());
        QVERIFY(call(srv, "add_shape", {{"shape", "path"}, {"points", QJsonArray{QJsonArray{0, 100}, QJsonArray{50, 90}, QJsonArray{100, 110}}}, {"closed", false}}).value("isError").toBool() == false);
        QCOMPARE(doc->root()->children[0]->shapes.size(), 3);
        const QJsonObject text = call(srv, "add_text", {{"text", "Hello"}, {"x", 10}, {"y", 80}, {"size", 20}, {"color", "#0000ff"}});
        QVERIFY(!text.value("isError").toBool());

        // the red rectangle is really drawn
        const QJsonObject img = call(srv, "render_frame", {{"frame", 0}});
        QJsonObject imgItem;
        for (const QJsonValue& v : img.value("content").toArray()) if (v.toObject().value("type") == "image") imgItem = v.toObject();
        QCOMPARE(imgItem.value("mimeType").toString(), QString("image/png"));
        const QImage rendered = QImage::fromData(QByteArray::fromBase64(imgItem.value("data").toString().toLatin1()), "PNG");
        QCOMPARE(rendered.size(), QSize(200, 120));
        QCOMPARE(rendered.pixelColor(50, 40), QColor(255, 0, 0));

        // keyframes through set_property: the layer slides to the right
        const QString layerId = doc->root()->children[0]->id.toString(QUuid::WithoutBraces);
        QVERIFY(!call(srv, "set_property", {{"layer", "Art"}, {"property", "transform.position"}, {"value", QJsonArray{0, 0}}, {"frame", 0}, {"keyframe", true}}).value("isError").toBool());
        QVERIFY(!call(srv, "set_property", {{"layer", layerId}, {"property", "transform.position"}, {"value", QJsonArray{100, 0}}, {"frame", 20}, {"keyframe", true}}).value("isError").toBool());
        QVERIFY(call(srv, "set_property", {{"layer", "Art"}, {"property", "transform.position"}, {"value", QJsonArray{1}}}).value("isError").toBool());   // wrong component count
        QVERIFY(call(srv, "set_property", {{"layer", "Art"}, {"property", "nope"}, {"value", 1}}).value("isError").toBool());
        QCOMPARE(doc->root()->children[0]->tracks["transform.position"].keys.size(), 2);
        auto red = [&](int f, int x) {
            const QJsonObject r = call(srv, "render_frame", {{"frame", f}});
            for (const QJsonValue& v : r.value("content").toArray()) if (v.toObject().value("type") == "image")
                return QImage::fromData(QByteArray::fromBase64(v.toObject().value("data").toString().toLatin1()), "PNG").pixelColor(x, 40) == QColor(255, 0, 0);
            return false;
        };
        QVERIFY(red(0, 50)); QVERIFY(!red(20, 50)); QVERIFY(red(20, 150));

        // project info
        const QString info = textOf(call(srv, "get_project", {}));
        QVERIFY(info.contains("\"width\": 200") && info.contains("Art") && info.contains("transform.position"));

        // exports go to the output folder and nowhere else
        QVERIFY(!call(srv, "export", {{"format", "png"}, {"filename", "frame.png"}, {"frame", 0}}).value("isError").toBool());
        QVERIFY(QFileInfo(out.filePath("frame.png")).size() > 100);
        QVERIFY(!call(srv, "export", {{"format", "svg"}, {"filename", "art.svg"}, {"frame", 0}}).value("isError").toBool());
        QVERIFY(QFileInfo(out.filePath("art.svg")).size() > 100);
        QVERIFY(!call(srv, "export", {{"format", "gif"}, {"filename", "a.gif"}, {"last_frame", 3}}).value("isError").toBool());
        QVERIFY(QFileInfo(out.filePath("a.gif")).size() > 100);
        QVERIFY(call(srv, "export", {{"format", "png"}, {"filename", "../escape.png"}}).value("isError").toBool());
        QVERIFY(call(srv, "export", {{"format", "png"}, {"filename", "/tmp/escape.png"}}).value("isError").toBool());
        QVERIFY(!QFileInfo(QDir(out.path()).filePath("../escape.png")).exists());
        QVERIFY(!call(srv, "save_project", {{"filename", "scene"}}).value("isError").toBool());
        QVERIFY(QFileInfo(out.filePath("scene.studio")).size() > 100);

        // undo walks back through the AI's changes
        const int before = int(doc->root()->children[0]->shapes.size());
        call(srv, "add_shape", {{"layer", "Art"}, {"shape", "line"}, {"x", 0}, {"y", 0}, {"x2", 10}, {"y2", 10}});
        QCOMPARE(int(doc->root()->children[0]->shapes.size()), before + 1);
        call(srv, "undo", {});
        QCOMPARE(int(doc->root()->children[0]->shapes.size()), before);
        call(srv, "delete_layer", {{"layer", "Art"}});
        QVERIFY(!call(srv, "set_layer", {{"layer", "Art"}, {"name", "x"}}).value("isError").toBool() == false);   // gone
        call(srv, "undo", {});
        QVERIFY(!call(srv, "set_layer", {{"layer", "Art"}, {"opacity", 50}, {"visible", true}}).value("isError").toBool());

        // a clean project may be replaced
        doc->undoStack()->clear(); doc->markSaved();
        QVERIFY(!call(srv, "new_project", {{"width", 320}, {"height", 240}, {"duration_frames", 12}, {"background", "#112233"}}).value("isError").toBool());
        QCOMPARE(w.document()->comp().width, 320);
        settings::setMcpOutputDir(oldDir);
        w.document()->undoStack()->clear(); w.document()->markSaved();
        w.close();
    }

    void paintAndImportImage() {
        QTemporaryDir out;
        const QString oldDir = settings::mcpOutputDir();
        settings::setMcpOutputDir(out.path());
        for (const QString& n : WorkspaceManager::presetNames()) settings::removePresetLayout(n);
        MainWindow w;
        CompositionSettings cs; cs.width = 200; cs.height = 120; cs.durationFrames = 12; cs.fps = {24, 1}; cs.background = Qt::white;
        w.newDocument(cs, false);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        Server srv;
        registerMcpTools(srv, &w);
        Document* doc = w.document();

        // paint refuses vector layers
        call(srv, "add_layer", {{"type", "vector"}, {"name", "V"}});
        QVERIFY(call(srv, "paint", {{"ops", QJsonArray{QJsonObject{{"type", "clear"}}}}}).value("isError").toBool());
        call(srv, "add_layer", {{"type", "raster"}, {"name", "Paint"}});
        Layer* l = nullptr;
        for (const auto& c : doc->root()->children) if (c->props.name == "Paint") l = c.get();
        QVERIFY(l);

        const QJsonArray ops{
            QJsonObject{{"type", "gradient"}, {"from", QJsonArray{0, 0}}, {"to", QJsonArray{0, 120}},
                        {"stops", QJsonArray{QJsonObject{{"offset", 0}, {"color", "#0000ff"}}, QJsonObject{{"offset", 1}, {"color", "#ff0000"}}}}},
            QJsonObject{{"type", "ellipse"}, {"x", 100}, {"y", 60}, {"rx", 30}, {"ry", 20}, {"color", "#00ff00"}},
            QJsonObject{{"type", "stroke"}, {"points", QJsonArray{QJsonArray{10, 10}, QJsonArray{60, 10}}}, {"color", "#ffffff"}, {"size", 8}, {"hardness", 1}},
            QJsonObject{{"type", "polygon"}, {"points", QJsonArray{QJsonArray{150, 90}, QJsonArray{190, 90}, QJsonArray{170, 115}}}, {"color", "#ffff00"}},
        };
        const QJsonObject r = call(srv, "paint", {{"layer", "Paint"}, {"ops", ops}});
        QVERIFY2(!r.value("isError").toBool(), qPrintable(textOf(r)));
        QVERIFY(textOf(r).contains("4 ops"));
        const QImage* img = &l->raster;
        QVERIFY(qBlue(img->pixel(5, 3)) > 200 && qRed(img->pixel(5, 3)) < 40);              // gradient top is blue
        QVERIFY(qRed(img->pixel(195, 100)) > 150);                                           // bottom is red-ish
        QCOMPARE(QColor(img->pixel(100, 60)).green(), 255);                                  // ellipse centre
        QVERIFY(qGreen(img->pixel(35, 10)) > 200 && qBlue(img->pixel(35, 10)) > 200);       // white stroke
        QCOMPARE(QColor(img->pixel(170, 98)).red(), 255);                                    // yellow polygon

        // feathered ellipse and erase
        QVERIFY(!call(srv, "paint", {{"ops", QJsonArray{QJsonObject{{"type", "ellipse"}, {"x", 30}, {"y", 90}, {"rx", 20}, {"color", "#000000"}, {"feather", 1}}}}}).value("isError").toBool());
        QVERIFY(QColor(img->pixel(30, 90)).value() < 20);
        QVERIFY(!call(srv, "paint", {{"ops", QJsonArray{QJsonObject{{"type", "stroke"}, {"points", QJsonArray{QJsonValue(QJsonArray{100, 60})}}, {"size", 30}, {"hardness", 1}, {"mode", "erase"}}}}}).value("isError").toBool());
        QVERIFY(qAlpha(img->pixel(100, 60)) < 10);

        // one call is one undo step; a bad op changes nothing
        const QImage snapshot = *img;
        QVERIFY(call(srv, "paint", {{"ops", QJsonArray{QJsonObject{{"type", "ellipse"}, {"x", 20}, {"y", 20}, {"rx", 10}, {"color", "#abcdef"}},
                                                      QJsonObject{{"type", "bogus"}}}}}).value("isError").toBool());
        QCOMPARE(*img, snapshot);
        QVERIFY(call(srv, "paint", {{"ops", QJsonArray{QJsonObject{{"type", "stroke"}, {"points", QJsonArray{QJsonValue(QJsonArray{1, 1})}}, {"color", "notacolor"}}}}}).value("isError").toBool());
        QVERIFY(!call(srv, "paint", {{"ops", QJsonArray{QJsonObject{{"type", "ellipse"}, {"x", 20}, {"y", 20}, {"rx", 10}, {"color", "#123456"}}}}}).value("isError").toBool());
        QVERIFY(*img != snapshot);
        call(srv, "undo", {});
        QCOMPARE(*img, snapshot);

        // import_image: file must live in the output folder
        QImage png(40, 30, QImage::Format_ARGB32); png.fill(QColor("#ff00ff"));
        QVERIFY(png.save(out.filePath("pic.png")));
        QVERIFY(call(srv, "import_image", {{"file", "../pic.png"}}).value("isError").toBool());
        QVERIFY(call(srv, "import_image", {{"file", "missing.png"}}).value("isError").toBool());
        const int layersBefore = int(doc->root()->children.size());
        const QJsonObject imp = call(srv, "import_image", {{"file", "pic.png"}, {"name", "Pic"}});
        QVERIFY2(!imp.value("isError").toBool(), qPrintable(textOf(imp)));
        QCOMPARE(int(doc->root()->children.size()), layersBefore + 1);
        QCOMPARE(doc->root()->children.back()->props.name, QString("Pic"));
        settings::setMcpOutputDir(oldDir);
        w.document()->undoStack()->clear(); w.document()->markSaved();
        w.close();
    }

    void scatterAndGrainMakeTexture() {
        QTemporaryDir out;
        const QString oldDir = settings::mcpOutputDir();
        settings::setMcpOutputDir(out.path());
        for (const QString& n : WorkspaceManager::presetNames()) settings::removePresetLayout(n);
        MainWindow w;
        CompositionSettings cs; cs.width = 300; cs.height = 200; cs.durationFrames = 4; cs.fps = {24, 1}; cs.background = Qt::white;
        w.newDocument(cs, false);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        Server srv;
        registerMcpTools(srv, &w);
        call(srv, "add_layer", {{"type", "raster"}, {"name", "P"}});
        Layer* l = w.document()->root()->children.back().get();
        const QJsonObject region{{"shape", "ellipse"}, {"x", 150}, {"y", 100}, {"rx", 80}, {"ry", 60}};
        const QJsonObject sc{{"type", "scatter"}, {"region", region}, {"count", 800}, {"colors", QJsonArray{"#e8b055", "#a8671f", "#fad88a"}},
                             {"length", QJsonArray{10, 20}}, {"size", QJsonArray{2, 4}}, {"direction", "radial"}, {"seed", 3}};
        const QJsonObject r = call(srv, "paint", {{"ops", QJsonArray{sc}}});
        QVERIFY2(!r.value("isError").toBool(), qPrintable(textOf(r)));
        int inside = 0, outside = 0, distinct = 0;
        QSet<QRgb> seen;
        for (int y = 0; y < 200; ++y) for (int x = 0; x < 300; ++x) {
            if (qAlpha(l->raster.pixel(x, y)) == 0) continue;
            const double dx = (x - 150) / 95.0, dy = (y - 100) / 75.0;   // hairs may stick out a little at the edge, never far
            if (dx * dx + dy * dy <= 1.0) ++inside; else ++outside;
            seen.insert(l->raster.pixel(x, y));
        }
        distinct = seen.size();
        QVERIFY(inside > 3000);
        QCOMPARE(outside, 0);          // hairs are clipped to the region
        QVERIFY(distinct > 30);        // varied colors
        // same seed = same picture
        const QImage first = l->raster;
        call(srv, "paint", {{"ops", QJsonArray{QJsonObject{{"type", "clear"}}}}});
        call(srv, "paint", {{"ops", QJsonArray{sc}}});
        QCOMPARE(l->raster, first);
        // falloff fades the patch out toward its edge: the rim is lighter than the middle
        call(srv, "paint", {{"ops", QJsonArray{QJsonObject{{"type", "clear"}}}}});
        QJsonObject soft = sc; soft["falloff"] = 1.0; soft["count"] = 350; soft["colors"] = QJsonArray{"#000000"}; soft["opacity"] = QJsonArray{1, 1};
        QVERIFY(!call(srv, "paint", {{"ops", QJsonArray{soft}}}).value("isError").toBool());
        auto meanAlpha = [&](int cx, int cy, int r) { double a = 0; int n = 0; for (int y = cy - r; y <= cy + r; ++y) for (int x = cx - r; x <= cx + r; ++x) { a += qAlpha(l->raster.pixel(x, y)); ++n; } return a / n; };
        QVERIFY(meanAlpha(150 + 30, 100, 10) > meanAlpha(150 + 62, 100, 8) + 30);
        call(srv, "paint", {{"ops", QJsonArray{QJsonObject{{"type", "clear"}}}}});
        call(srv, "paint", {{"ops", QJsonArray{sc}}});
        // grain changes colors but not coverage
        const QImage beforeGrain = l->raster;
        QVERIFY(!call(srv, "paint", {{"ops", QJsonArray{QJsonObject{{"type", "grain"}, {"amount", 0.2}}}}}).value("isError").toBool());
        QVERIFY(l->raster != beforeGrain);
        for (int y = 0; y < 200; y += 7) for (int x = 0; x < 300; x += 5) QCOMPARE(qAlpha(l->raster.pixel(x, y)), qAlpha(beforeGrain.pixel(x, y)));
        // errors
        QVERIFY(call(srv, "paint", {{"ops", QJsonArray{QJsonObject{{"type", "scatter"}, {"region", QJsonObject{{"shape", "star"}}}}}}}).value("isError").toBool());
        if (qEnvironmentVariableIsSet("MYND_DUMP")) l->raster.save(qEnvironmentVariable("MYND_DUMP"));
        settings::setMcpOutputDir(oldDir);
        w.document()->undoStack()->clear(); w.document()->markSaved();
        w.close();
    }
};

QTEST_MAIN(TestMcp)
#include "test_mcp.moc"
