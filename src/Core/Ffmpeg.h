#pragma once
#include <QSet>
#include <QString>

namespace mynd::ffmpeg {

// Where an ffmpeg executable can be found: the path set in Preferences, then next to the application (a portable build can ship its
// own), then PATH and the usual install folders (GUI apps on macOS do not inherit the shell's PATH). Empty when there is none.
// ffmpeg is NOT bundled with MyndFrame: its licence (LGPL/GPL depending on the build) is the user's choice to take on.
QString find(const QString& customPath = {});

struct Info {
    QString version;                 // first line of `ffmpeg -version`
    QSet<QString> encoders;          // names such as "libx264", "prores_ks", "aac"
};
// Runs `ffmpeg -version` and `-encoders`. Returns false (and *error) when it cannot be started or answers nonsense.
bool probe(const QString& exe, Info* out, QString* error = nullptr);

}  // namespace mynd::ffmpeg
