#include "Core/Ffmpeg.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>

namespace mynd::ffmpeg {

QString find(const QString& customPath) {
    auto ok = [](const QString& p) { QFileInfo fi(p); return fi.isFile() && fi.isExecutable(); };
    if (!customPath.isEmpty()) {
        if (ok(customPath)) return QFileInfo(customPath).absoluteFilePath();
        QFileInfo fi(customPath);
        if (fi.isDir()) for (const char* n : {"ffmpeg", "ffmpeg.exe"}) if (ok(fi.absoluteFilePath() + "/" + n)) return fi.absoluteFilePath() + "/" + n;
    }
    const QString app = QCoreApplication::applicationDirPath();
    if (!app.isEmpty()) for (const char* n : {"ffmpeg", "ffmpeg.exe"}) if (ok(app + "/" + n)) return app + "/" + n;
    const QString onPath = QStandardPaths::findExecutable("ffmpeg");
    if (!onPath.isEmpty()) return onPath;
    return QStandardPaths::findExecutable("ffmpeg", {"/opt/homebrew/bin", "/usr/local/bin", "/opt/local/bin", "/usr/bin"});
}

bool probe(const QString& exe, Info* out, QString* error) {
    auto fail = [&](const QString& m) { if (error) *error = m; return false; };
    if (exe.isEmpty()) return fail("ffmpeg was not found");
    auto run = [&](const QStringList& args, QByteArray* text) {
        QProcess p;
        p.setProcessChannelMode(QProcess::MergedChannels);
        p.start(exe, args);
        if (!p.waitForStarted(8000)) return false;
        if (!p.waitForFinished(20000)) { p.kill(); p.waitForFinished(2000); return false; }
        *text = p.readAll();
        return p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0;
    };
    QByteArray ver, enc;
    if (!run({"-hide_banner", "-version"}, &ver)) return fail("Could not run " + exe);
    if (!run({"-hide_banner", "-encoders"}, &enc)) return fail("ffmpeg did not list its encoders");
    Info info;
    info.version = QString::fromUtf8(ver).split('\n').value(0).trimmed();
    static const QRegularExpression line(R"(^\s*[VAS][A-Z.]{5}\s+(\S+)\s)");
    for (const QString& l : QString::fromUtf8(enc).split('\n')) {
        const auto m = line.match(l);
        if (m.hasMatch()) info.encoders.insert(m.captured(1));
    }
    if (info.encoders.isEmpty()) return fail("ffmpeg listed no encoders");
    if (out) *out = info;
    return true;
}

}  // namespace mynd::ffmpeg
