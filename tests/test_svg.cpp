#include <QtTest>
#include <QXmlStreamReader>
#include <QTemporaryDir>

#include "TestEnv.h"
#include "Core/SvgExport.h"
#include "Scene/Document.h"

using namespace mynd;

class TestSvg : public QObject {
    Q_OBJECT
    static std::unique_ptr<Document> doc() {
        CompositionSettings cs; cs.width = 64; cs.height = 48; cs.durationFrames = 10; cs.fps = {24, 1}; cs.background = Qt::white;
        return std::make_unique<Document>(cs);
    }
private slots:
    void wellFormedWithShapesGradientAndOpacity() {
        auto d = doc();
        const QUuid v = d->addLayer(LayerType::Vector, "art & <soul>");
        VectorShape r = VectorShape::makeRect(QRectF(5, 5, 20, 20));
        r.fill.color = QColor(0, 160, 0); r.stroke.enabled = false;
        VectorShape e = VectorShape::makeEllipse(QRectF(10, 10, 30, 20));
        e.fill.type = Paint::LinearGradient; e.fill.gradStart = {0, 0}; e.fill.gradEnd = {40, 0}; e.fill.stops = {{0, Qt::black}, {1, Qt::white}};
        e.stroke.color = QColor(255, 0, 0, 128); e.stroke.width = 3;
        VectorShape ln = VectorShape::makeLine({0, 0}, {10, 10});                    // open path: no fill
        d->setShapes(v, {r, e, ln}, "x");
        LayerProps p = d->findLayer(v)->props; p.opacity = 0.5; d->setLayerProps(v, p);

        svg::Report rep;
        const QByteArray out = svg::toSvg(*d, {}, &rep);
        QCOMPARE(rep.shapes, 3);
        QVERIFY(rep.summary().isEmpty());
        int paths = 0, gradients = 0, stops = 0; bool root = false, opacity = false, closedZ = false, openNoZ = false;
        QXmlStreamReader xr(out);
        while (!xr.atEnd()) {
            xr.readNext();
            if (!xr.isStartElement()) continue;
            const QString n = xr.name().toString();
            const auto a = xr.attributes();
            if (n == "svg") root = a.value("viewBox").toString() == "0 0 64 48" && a.value("width").toString() == "64";
            else if (n == "path") {
                ++paths;
                const QString dd = a.value("d").toString();
                if (a.value("fill").toString() == "#00a000") closedZ = dd.endsWith('Z');
                if (a.value("fill").toString() == "none") openNoZ = !dd.contains('Z');
            }
            else if (n == "linearGradient") ++gradients;
            else if (n == "stop") ++stops;
            else if (n == "g" && a.value("opacity").toString() == "0.5") opacity = true;
        }
        QVERIFY2(!xr.hasError(), qPrintable(xr.errorString()));
        QVERIFY(root && opacity && closedZ && openNoZ);
        QCOMPARE(paths, 3); QCOMPARE(gradients, 1); QCOMPARE(stops, 2);
        QVERIFY(out.contains("stroke-opacity=\"0.50"));
        QVERIFY(out.contains("art &amp; &lt;soul&gt;"));
    }
    void reportsSkippedLayersAndWritesFile() {
        auto d = doc();
        d->addLayer(LayerType::Raster, "r");
        d->addLayer(LayerType::Text, "t");
        const QUuid v = d->addLayer(LayerType::Vector, "v");
        d->setShapes(v, {VectorShape::makeRect(QRectF(1, 1, 5, 5))}, "x");
        QTemporaryDir t;
        svg::Report rep; QString err;
        QVERIFY2(svg::writeSvg(*d, t.filePath("o.svg"), {}, &rep, &err), qPrintable(err));
        QCOMPARE(rep.skippedRaster, 1); QCOMPARE(rep.skippedText, 1); QCOMPARE(rep.shapes, 1);
        QVERIFY(rep.summary().contains("raster"));
        QVERIFY(QFileInfo(t.filePath("o.svg")).size() > 100);
        QVERIFY(!svg::writeSvg(*d, t.filePath("no/such/dir/o.svg"), {}, nullptr, &err));
    }
};

QTEST_MAIN(TestSvg)
#include "test_svg.moc"
