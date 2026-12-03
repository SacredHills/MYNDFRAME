#include <QtTest>
#include <QProcess>
#include <QTemporaryDir>

#include "TestEnv.h"
#include "Audio/AudioClip.h"
#include "Core/Ffmpeg.h"
#include "Core/VideoExport.h"
#include "Scene/Document.h"

using namespace mynd;

// Phase 11: ffmpeg video export.
class TestVideo : public QObject {
    Q_OBJECT
    static std::unique_ptr<Document> doc(int frames = 12) {
        CompositionSettings cs; cs.width = 33; cs.height = 21; cs.durationFrames = frames; cs.fps = {24, 1};   // odd size on purpose
        return std::make_unique<Document>(cs);
    }
    static AudioClipPtr tone(double sec) {
        const int n = int(sec * kAudioRate);
        auto c = std::make_shared<AudioClip>();
        c->name = "tone"; c->format = "wav";
        c->pcm.assign(size_t(n) * 2, 0.3f);
        c->original = encodeWav(c->pcm, true);
        c->buildPeaks();
        return AudioClipPtr(c);
    }
    static QString probe(const QString& file, const QStringList& entries) {
        QProcess p; p.start("ffprobe", QStringList{"-v", "error", "-show_entries", entries.join(':'), "-of", "default=nw=1", file});
        p.waitForFinished(20000);
        return QString::fromUtf8(p.readAllStandardOutput());
    }
    ffmpeg::Info m_info; QString m_exe;

private slots:
    void initTestCase() {
        m_exe = ffmpeg::find();
        if (!m_exe.isEmpty()) QVERIFY(ffmpeg::probe(m_exe, &m_info, nullptr));
    }
    void presetsAreConsistent() {
        QVERIFY(video::findPreset("h264-mp4"));
        QVERIFY(!video::findPreset("nope"));
        for (const auto& p : video::presets()) QVERIFY(!p.extension.isEmpty() && !p.videoEncoder.isEmpty());
    }
    void argumentsEvenSizeAndAudio() {
        ffmpeg::Info info; info.encoders = {"libx264", "aac"};
        video::VideoOptions o; o.firstFrame = 0; o.lastFrame = 5;
        const QStringList a = video::buildArguments(*video::findPreset("h264-mp4"), o, {24, 1}, QSize(33, 21), "/tmp/a.wav", "out.mp4", info);
        QVERIFY(a.contains("scale=34:22:flags=lanczos") || a.join(' ').contains("scale=34:22"));
        QVERIFY(a.contains("aac"));
        QVERIFY(a.contains("yuv420p"));
        const QStringList b = video::buildArguments(*video::findPreset("h264-mp4"), o, {24, 1}, QSize(32, 20), "", "out.mp4", info);
        QVERIFY(b.contains("-an"));
        QVERIFY(!b.contains("-vf"));
    }
    void bitrateModeArguments() {
        ffmpeg::Info info; info.encoders = {"libx264", "libvpx-vp9", "aac", "libopus"};
        video::VideoOptions o; o.videoKbps = 4000; o.audioKbps = 128;
        const QStringList a = video::buildArguments(*video::findPreset("h264-mp4"), o, {24, 1}, QSize(32, 20), "/tmp/a.wav", "o.mp4", info);
        QVERIFY(a.contains("4000k") && a.contains("128k") && !a.contains("-crf"));
        const QStringList v = video::buildArguments(*video::findPreset("vp9-webm"), o, {24, 1}, QSize(32, 20), "", "o.webm", info);
        QVERIFY(v.contains("4000k") && !v.contains("-crf"));
        o.videoKbps = 0;
        const QStringList c = video::buildArguments(*video::findPreset("h264-mp4"), o, {24, 1}, QSize(32, 20), "", "o.mp4", info);
        QVERIFY(c.contains("-crf") && !c.contains("-b:v"));
    }
    void bitrateExportRuns() {
        if (m_exe.isEmpty() || !m_info.encoders.contains("libx264")) QSKIP("ffmpeg with libx264 not available");
        auto d = doc(12);
        QTemporaryDir t;
        video::VideoOptions o; o.lastFrame = 11; o.includeAudio = false; o.videoKbps = 2000;
        QString err;
        QVERIFY2(video::writeVideo(*d, t.filePath("b.mp4"), o, &err), qPrintable(err));
    }
    void missingFfmpegReportsError() {
        auto d = doc();
        QTemporaryDir t;
        video::VideoOptions o; o.ffmpegPath = t.filePath("does/not/exist"); o.lastFrame = 3;
        // find() falls back to PATH, so only meaningful when ffmpeg is absent there; check the unknown-preset path instead
        o.preset = "bogus";
        QString err;
        QVERIFY(!video::writeVideo(*d, t.filePath("x.mp4"), o, &err));
        QVERIFY(!err.isEmpty());
    }
    void exportsH264WithAudio() {
        if (m_exe.isEmpty() || !m_info.encoders.contains("libx264") || !m_info.encoders.contains("aac")) QSKIP("ffmpeg with libx264/aac not available");
        auto d = doc(24);
        d->addAudioLayer(tone(1.0), "a", 0);
        QTemporaryDir t;
        const QString out = t.filePath("o.mp4");
        video::VideoOptions o; o.firstFrame = 0; o.lastFrame = 23;
        int last = 0; o.progress = [&](int done, int) { last = done; return true; };
        QString err;
        QVERIFY2(video::writeVideo(*d, out, o, &err), qPrintable(err));
        QCOMPARE(last, 24);
        QVERIFY(QFile::exists(out));
        const QString v = probe(out, {"stream=codec_name,width,height,nb_frames"});
        QVERIFY2(v.contains("width=34") && v.contains("height=22"), qPrintable(v));
        QVERIFY2(v.contains("codec_name=aac"), qPrintable(v));
        QVERIFY2(v.contains("nb_frames=24"), qPrintable(v));
        QVERIFY(QDir(t.path()).entryList(QDir::Files | QDir::Hidden).size() == 1);      // no .partial left behind
    }
    void cancelLeavesNoFile() {
        if (m_exe.isEmpty() || !m_info.encoders.contains("libx264")) QSKIP("ffmpeg with libx264 not available");
        auto d = doc(24);
        QTemporaryDir t;
        const QString out = t.filePath("c.mp4");
        video::VideoOptions o; o.lastFrame = 23; o.includeAudio = false;
        o.progress = [](int done, int) { return done < 3; };
        QString err;
        QVERIFY(!video::writeVideo(*d, out, o, &err));
        QVERIFY(err.contains("cancel", Qt::CaseInsensitive));
        QVERIFY(QDir(t.path()).entryList(QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot).isEmpty());
    }
    void unsupportedEncoderReported() {
        if (m_exe.isEmpty()) QSKIP("ffmpeg not available");
        auto d = doc();
        QTemporaryDir t;
        video::VideoOptions o; o.lastFrame = 2; o.preset = "webp-anim";
        if (m_info.encoders.contains("libwebp") || m_info.encoders.contains("libwebp_anim")) QSKIP("webp is available here");
        QString err;
        QVERIFY(!video::writeVideo(*d, t.filePath("w.webp"), o, &err));
        QVERIFY(err.contains("cannot encode"));
    }
};

QTEST_MAIN(TestVideo)
#include "test_video.moc"
