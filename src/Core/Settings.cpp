#include "Core/Settings.h"
#include <QUuid>

#include <QDir>
#include <QSettings>
#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>

namespace mynd::settings {

static QSettings& s() {
    static QSettings inst(QSettings::NativeFormat, QSettings::UserScope, "MyndFrame", "MyndFrame");
    return inst;
}

bool autosaveEnabled() { return s().value("autosave/enabled", true).toBool(); }
void setAutosaveEnabled(bool on) { s().setValue("autosave/enabled", on); }
bool gpuEffects() { return s().value("render/gpuEffects", false).toBool(); }
void setGpuEffects(bool on) { s().setValue("render/gpuEffects", on); }
bool gpu3D() { return s().value("render/gpu3d", false).toBool(); }
void setGpu3D(bool on) { s().setValue("render/gpu3d", on); }
int migrateSettings(QSettings& from, QSettings& to) {
    if (!to.allKeys().isEmpty()) return 0;
    int n = 0;
    for (const QString& k : from.allKeys()) { to.setValue(k, from.value(k)); ++n; }
    to.sync();
    return n;
}

void migrateLegacyAppData() {
    QSettings old(QSettings::NativeFormat, QSettings::UserScope, "MyndCraft", "MyndCraft");
    migrateSettings(old, s());
    // Autosaves written by the old build live under the old application name; bring them along so crash recovery still finds them.
    const QString newBase = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    const QString oldApp = QCoreApplication::applicationName(), oldOrg = QCoreApplication::organizationName();
    QCoreApplication::setApplicationName("MyndCraft"); QCoreApplication::setOrganizationName("MyndCraft");
    const QString oldBase = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QCoreApplication::setApplicationName(oldApp); QCoreApplication::setOrganizationName(oldOrg);
    if (oldBase.isEmpty() || newBase.isEmpty() || oldBase == newBase) return;
    const QDir src(oldBase + "/autosave");
    if (!src.exists()) return;
    QDir dst(newBase + "/autosave");
    dst.mkpath(".");
    for (const QFileInfo& fi : src.entryInfoList(QDir::Files)) {
        if (!dst.exists(fi.fileName())) QFile::copy(fi.absoluteFilePath(), dst.filePath(fi.fileName()));
    }
}

QString ffmpegPath() { return s().value("export/ffmpegPath").toString(); }
void setFfmpegPath(const QString& p) { s().setValue("export/ffmpegPath", p); }
bool mcpEnabled() { return s().value("mcp/enabled", false).toBool(); }
void setMcpEnabled(bool on) { s().setValue("mcp/enabled", on); }
int mcpPort() { return qBound(1024, s().value("mcp/port", 39281).toInt(), 65535); }
void setMcpPort(int p) { s().setValue("mcp/port", qBound(1024, p, 65535)); }
QString mcpNewToken() {
    const QString t = QUuid::createUuid().toString(QUuid::Id128) + QUuid::createUuid().toString(QUuid::Id128).left(16);
    s().setValue("mcp/token", t);
    return t;
}
QString mcpToken() { const QString t = s().value("mcp/token").toString(); return t.size() >= 32 ? t : mcpNewToken(); }
QString mcpOutputDir() {
    const QString d = s().value("mcp/outputDir").toString();
    return d.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + "/MyndFrame/AI" : d;
}
void setMcpOutputDir(const QString& d) { s().setValue("mcp/outputDir", d); }
bool audioScrub() { return s().value("audio/scrub", true).toBool(); }
void setAudioScrub(bool on) { s().setValue("audio/scrub", on); }
int autosaveIntervalSeconds() { return qBound(10, s().value("autosave/interval", 120).toInt(), 3600); }
void setAutosaveIntervalSeconds(int v) { s().setValue("autosave/interval", qBound(10, v, 3600)); }
double defaultGridSize() { return qBound(2.0, s().value("canvas/gridSize", 50.0).toDouble(), 1000.0); }
void setDefaultGridSize(double g) { s().setValue("canvas/gridSize", g); }

QStringList recentFiles() { return s().value("recent").toStringList(); }
void addRecentFile(const QString& p) {
    QStringList l = recentFiles();
    l.removeAll(p);
    l.prepend(p);
    while (l.size() > 10) l.removeLast();
    s().setValue("recent", l);
}
void clearRecentFiles() { s().remove("recent"); }

QStringList workspaceNames() {
    s().beginGroup("workspaces");
    QStringList k = s().childKeys();
    s().endGroup();
    return k;
}
QByteArray workspaceState(const QString& n) { return s().value("workspaces/" + n).toByteArray(); }
void saveWorkspaceState(const QString& n, const QByteArray& st) { s().setValue("workspaces/" + n, st); s().sync(); }
void removeWorkspace(const QString& n) { s().remove("workspaces/" + n); }

QByteArray windowGeometry() { return s().value("window/geometry").toByteArray(); }
void setWindowGeometry(const QByteArray& g) { s().setValue("window/geometry", g); s().sync(); }
QByteArray presetLayout(const QString& n) { return s().value("presetLayouts/" + n).toByteArray(); }
void savePresetLayout(const QString& n, const QByteArray& st) { s().setValue("presetLayouts/" + n, st); s().sync(); }
void removePresetLayout(const QString& n) { s().remove("presetLayouts/" + n); }
QString lastWorkspace() { return s().value("window/workspace", "Drawing").toString(); }
void setLastWorkspace(const QString& n) { s().setValue("window/workspace", n); s().sync(); }

QString autosaveDir() {
    QString base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (base.isEmpty()) base = QDir::homePath() + "/.myndframe";
    QDir d(base + "/autosave");
    d.mkpath(".");
    return d.absolutePath();
}

}  // namespace mynd::settings
