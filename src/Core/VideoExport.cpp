#include "Core/VideoExport.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QPainter>
#include <QProcess>
#include <QTemporaryDir>
#include <algorithm>
#include <cmath>

#include "Audio/AudioMixer.h"
#include "Graphics/Compositor.h"

namespace mynd::video {

const QVector<Preset>& presets() {
    static const QVector<Preset> v = {
        {"h264-mp4", "MP4 — H.264 (works everywhere)", "mp4", "libx264", false, true, true},
        {"h265-mp4", "MP4 — H.265 / HEVC (smaller)", "mp4", "libx265", false, true, true},
        {"vp9-webm", "WebM — VP9", "webm", "libvpx-vp9", false, true, true},
        {"vp9alpha-webm", "WebM — VP9 with transparency", "webm", "libvpx-vp9", true, true, true},
        {"prores-mov", "MOV — Apple ProRes 422 HQ (editing)", "mov", "prores_ks", false, true, false},
        {"prores4444-mov", "MOV — Apple ProRes 4444 with transparency", "mov", "prores_ks", true, true, false},
        {"webp-anim", "Animated WebP (no sound)", "webp", "libwebp_anim", true, false, true},
    };
    return v;
}
const Preset* findPreset(const QString& id) {
    for (const Preset& p : presets()) if (p.id == id) return &p;
    return nullptr;
}

static QString audioEncoderFor(const Preset& p, const ffmpeg::Info& info) {
    if (!p.audio) return {};
    if (p.extension == "mp4") return info.encoders.contains("aac") ? "aac" : QString();
    if (p.extension == "webm") return info.encoders.contains("libopus") ? "libopus" : info.encoders.contains("libvorbis") ? "libvorbis" : QString();
    return info.encoders.contains("pcm_s16le") ? "pcm_s16le" : QString();           // mov
}
// libwebp is listed as "libwebp" (stills) and "libwebp_anim" (animations) depending on the build
static bool hasEncoder(const Preset& p, const ffmpeg::Info& info) {
    if (p.videoEncoder == "libwebp_anim") return info.encoders.contains("libwebp_anim") || info.encoders.contains("libwebp");
    return info.encoders.contains(p.videoEncoder);
}
bool usable(const Preset& p, const ffmpeg::Info& info) {
    return hasEncoder(p, info);        // a missing audio encoder only drops the sound
}

static int crfFor(const Preset& p, int quality) {
    const int q = std::clamp(quality, 0, 100);
    if (p.videoEncoder == "libvpx-vp9") return int(std::lround(50 - q * 0.30));          // 20 (best) .. 50
    if (p.videoEncoder == "libx265") return int(std::lround(38 - q * 0.20));             // 18 .. 38
    return int(std::lround(35 - q * 0.19));                                              // x264: 16 .. 35
}

QStringList buildArguments(const Preset& p, const VideoOptions& o, FrameRate compFps, QSize compSize, const QString& audioFile, const QString& outFile, const ffmpeg::Info& info) {
    int w = o.outWidth > 0 ? o.outWidth : compSize.width();
    int h = o.outHeight > 0 ? o.outHeight : compSize.height();
    w += w & 1; h += h & 1;                                                              // even sizes: required by 4:2:0 / 4:2:2 chroma
    const FrameRate outFps = (o.fpsNum > 0 && o.fpsDen > 0) ? FrameRate{o.fpsNum, o.fpsDen} : compFps;
    QStringList a = {"-hide_banner", "-nostats", "-loglevel", "error", "-y",
                     "-f", "rawvideo", "-pix_fmt", "bgra", "-s", QString("%1x%2").arg(compSize.width()).arg(compSize.height()),
                     "-framerate", QString("%1/%2").arg(compFps.num).arg(compFps.den), "-i", "-"};
    const bool withAudio = !audioFile.isEmpty() && !audioEncoderFor(p, info).isEmpty();
    if (withAudio) a << "-i" << audioFile;
    QStringList vf;
    if (w != compSize.width() || h != compSize.height()) vf << QString("scale=%1:%2:flags=lanczos").arg(w).arg(h);
    if (outFps.num != compFps.num || outFps.den != compFps.den) vf << QString("fps=%1/%2").arg(outFps.num).arg(outFps.den);
    const bool keepAlpha = p.alpha && o.transparent;
    const int crf = crfFor(p, o.quality);
    // Rate control: constant quality (CRF) by default, or an average bitrate when one was asked for.
    const bool useRate = o.videoKbps > 0 && p.hasQuality;
    const QString rate = QString("%1k").arg(o.videoKbps);
    if (p.id == "h264-mp4") {
        a << "-c:v" << "libx264" << "-preset" << "medium";
        if (useRate) a << "-b:v" << rate << "-maxrate" << QString("%1k").arg(o.videoKbps * 3 / 2) << "-bufsize" << QString("%1k").arg(o.videoKbps * 2);
        else a << "-crf" << QString::number(crf);
        a << "-pix_fmt" << "yuv420p" << "-movflags" << "+faststart";
    } else if (p.id == "h265-mp4") {
        a << "-c:v" << "libx265" << "-preset" << "medium";
        if (useRate) a << "-b:v" << rate; else a << "-crf" << QString::number(crf);
        a << "-pix_fmt" << "yuv420p" << "-tag:v" << "hvc1" << "-movflags" << "+faststart";
    } else if (p.videoEncoder == "libvpx-vp9") {
        a << "-c:v" << "libvpx-vp9" << "-b:v" << (useRate ? rate : QString("0"));
        if (!useRate) a << "-crf" << QString::number(crf);
        a << "-row-mt" << "1" << "-pix_fmt" << (keepAlpha ? "yuva420p" : "yuv420p");
        if (keepAlpha) a << "-auto-alt-ref" << "0";
    }
    else if (p.id == "prores-mov") a << "-c:v" << "prores_ks" << "-profile:v" << "3" << "-vendor" << "apl0" << "-pix_fmt" << "yuv422p10le";
    else if (p.id == "prores4444-mov") a << "-c:v" << "prores_ks" << "-profile:v" << "4" << "-vendor" << "apl0" << "-pix_fmt" << (keepAlpha ? "yuva444p10le" : "yuv444p10le");
    else if (p.id == "webp-anim") a << "-c:v" << (info.encoders.contains("libwebp_anim") ? "libwebp_anim" : "libwebp") << "-q:v" << QString::number(std::clamp(o.quality, 0, 100)) << "-loop" << "0" << "-pix_fmt" << (keepAlpha ? "yuva420p" : "yuv420p");
    if (!vf.isEmpty()) a << "-vf" << vf.join(',');
    if (withAudio) {
        a << "-c:a" << audioEncoderFor(p, info);
        if (p.extension != "mov") a << "-b:a" << QString("%1k").arg(std::clamp(o.audioKbps, 32, 512));
        a << "-ar" << "48000";
    } else {
        a << "-an";
    }
    a << outFile;
    return a;
}

bool writeVideo(const Document& doc, const QString& path, const VideoOptions& opt, QString* error) {
    auto fail = [&](const QString& m) { if (error) *error = m; return false; };
    const Preset* preset = findPreset(opt.preset);
    if (!preset) return fail("Unknown video format.");
    if (opt.firstFrame < 0 || opt.lastFrame < opt.firstFrame) return fail("Invalid frame range.");
    const QString exe = ffmpeg::find(opt.ffmpegPath);
    if (exe.isEmpty()) return fail("ffmpeg was not found. Install it, or set its location in Preferences > Export.");
    ffmpeg::Info info; QString perr;
    if (!ffmpeg::probe(exe, &info, &perr)) return fail(perr);
    if (!hasEncoder(*preset, info)) return fail(QString("This ffmpeg cannot encode %1 (missing encoder %2).").arg(preset->label, preset->videoEncoder));
    const QSize size = doc.canvasRect().size();
    if (size.isEmpty()) return fail("The composition has no size.");
    const int count = opt.lastFrame - opt.firstFrame + 1;
    const bool keepAlpha = preset->alpha && opt.transparent;

    // Sound: mix the audio layers of the range into a temporary WAV for ffmpeg to mux.
    QTemporaryDir tmp;
    QString audioFile;
    if (opt.includeAudio && preset->audio) {
        const AudioScene sc = audioSceneOf(*doc.sceneRoot(), doc.sceneComp().fps, doc.sceneComp().durationFrames);
        if (!sc.sources.empty() && tmp.isValid()) {
            audioFile = tmp.filePath("mix.wav");
            QFile f(audioFile);
            const QByteArray wav = encodeWav(renderAudioRange(sc, opt.firstFrame, opt.lastFrame), true);
            if (!f.open(QIODevice::WriteOnly) || f.write(wav) != wav.size()) return fail("Could not write the temporary audio file.");
        }
    }

    // Write to a temporary name next to the target and move it into place only when ffmpeg succeeded.
    const QFileInfo target(path);
    const QString partial = target.absoluteDir().filePath("." + target.completeBaseName() + ".partial." + (target.suffix().isEmpty() ? preset->extension : target.suffix()));
    QFile::remove(partial);
    const QStringList args = buildArguments(*preset, opt, doc.comp().fps, size, audioFile, partial, info);
    QProcess proc;
    proc.setProcessChannelMode(QProcess::MergedChannels);
    proc.start(exe, args);
    if (!proc.waitForStarted(10000)) return fail("Could not start ffmpeg: " + proc.errorString());
    QByteArray log;
    auto drain = [&] { log += proc.readAll(); if (log.size() > 16000) log.remove(0, log.size() - 8000); };
    auto cleanup = [&] { QFile::remove(partial); };
    auto ffmpegMessage = [&](const QString& fallback) {
        drain();
        const QStringList lines = QString::fromUtf8(log).split('\n', Qt::SkipEmptyParts);
        return lines.isEmpty() ? fallback : lines.mid(std::max<qsizetype>(0, lines.size() - 6)).join('\n');
    };

    for (int i = 0; i < count; ++i) {
        Compositor::Options co;
        co.allowGpu = false;                     // final output always comes from the CPU renderer
        co.includeBackground = !keepAlpha;
        co.scene3dSupersample = 2;
        co.frame = opt.firstFrame + i;
        QImage img = Compositor::render(doc, doc.canvasRect(), co);
        if (!keepAlpha) {                        // opaque output: flatten onto white if the background itself is transparent
            QImage flat(img.size(), QImage::Format_RGB32);
            flat.fill(Qt::white);
            QPainter p(&flat); p.drawImage(0, 0, img); p.end();
            img = flat.convertToFormat(QImage::Format_ARGB32);
        } else {
            img = img.convertToFormat(QImage::Format_ARGB32);      // straight (not premultiplied) alpha, as ffmpeg expects
        }
        if (img.size() != size) return cleanup(), proc.kill(), fail("Internal error: frame size changed during export.");
        const qint64 bytes = img.sizeInBytes();
        if (proc.write(reinterpret_cast<const char*>(img.constBits()), bytes) != bytes || !proc.waitForBytesWritten(120000)) {
            proc.waitForFinished(3000);
            const QString m = ffmpegMessage("ffmpeg stopped accepting frames.");
            cleanup();
            return fail("ffmpeg failed: " + m);
        }
        drain();
        if (opt.progress && !opt.progress(i + 1, count)) { proc.kill(); proc.waitForFinished(3000); cleanup(); return fail("Export cancelled."); }
    }
    proc.closeWriteChannel();
    while (!proc.waitForFinished(500)) { drain(); if (proc.state() == QProcess::NotRunning) break; }
    drain();
    if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0) {
        const QString m = ffmpegMessage("ffmpeg exited with an error.");
        cleanup();
        return fail("ffmpeg failed: " + m);
    }
    QFile::remove(path);
    if (!QFile::rename(partial, path)) { cleanup(); return fail("Could not write " + path + "."); }
    return true;
}

}  // namespace mynd::video
