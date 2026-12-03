#pragma once
#include <QString>
#include <QStringList>
#include <QVector>
#include <functional>

#include "Core/Ffmpeg.h"
#include "Scene/Document.h"

namespace mynd::video {

// A video format the exporter can ask ffmpeg for. Whether this machine's ffmpeg can actually do it depends on its encoders (see usable()).
struct Preset {
    QString id;               // "h264-mp4"
    QString label;            // shown in the dialog
    QString extension;        // "mp4"
    QString videoEncoder;     // required ffmpeg encoder name
    bool alpha = false;       // can carry a transparent background
    bool audio = true;
    bool hasQuality = true;   // the quality slider applies
};
const QVector<Preset>& presets();
const Preset* findPreset(const QString& id);
// True when `info` lists the encoder the preset needs (and, for presets with sound, an audio encoder for it).
bool usable(const Preset& p, const ffmpeg::Info& info);

struct VideoOptions {
    QString ffmpegPath;
    QString preset = "h264-mp4";
    int firstFrame = 0, lastFrame = 0;   // inclusive
    int quality = 75;                    // 0 (small) .. 100 (best); mapped to the encoder's CRF
    int videoKbps = 0;                   // > 0: aim for this average video bitrate (kbit/s) instead of constant quality
    int audioKbps = 192;                 // audio bitrate for AAC / Opus (ignored for PCM)
    int outWidth = 0, outHeight = 0;     // 0 = the composition size; odd sizes are rounded up to even for the chroma-subsampled codecs
    int fpsNum = 0, fpsDen = 1;          // 0 = the composition's frame rate
    bool includeAudio = true;            // mix the audio layers in (ignored when there is nothing audible)
    bool transparent = false;            // keep the background transparent (alpha presets only)
    std::function<bool(int, int)> progress;   // (framesDone, framesTotal); return false to cancel
};

// The ffmpeg command line (without the executable) for these options. Exposed so it can be checked without running ffmpeg.
// `audioFile` is the temporary WAV that carries the mix ('' = no audio).
QStringList buildArguments(const Preset& p, const VideoOptions& o, FrameRate compFps, QSize compSize, const QString& audioFile, const QString& outFile, const ffmpeg::Info& info);

// Renders every frame with the CPU compositor, streams them to ffmpeg and writes `path` (through a temporary name, so a failed or cancelled
// export never leaves a broken file behind). Returns false and fills *error (ffmpeg's own message when it failed).
bool writeVideo(const Document& doc, const QString& path, const VideoOptions& opt, QString* error = nullptr);

}  // namespace mynd::video
