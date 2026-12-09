#pragma once
#include <QSettings>
#include <QRect>
#include <QByteArray>
#include <QString>
#include <QStringList>

namespace mynd::settings {

bool autosaveEnabled();
void setAutosaveEnabled(bool on);
bool gpuEffects();                   // experimental: run layer effects through OpenGL (off by default)
void setGpuEffects(bool on);
bool gpu3D();                        // experimental: draw 3D scenes in the previews with OpenGL (exports always use the CPU renderer)
void setGpu3D(bool on);
// Copies every key of `from` into `to` unless `to` already has settings of its own (used once after the MyndCraft -> MyndFrame rename
// so preferences, workspace layouts and onion-skin settings carry over). Returns the number of keys copied.
int migrateSettings(QSettings& from, QSettings& to);
// Called once at startup: migrates the MyndCraft preferences and moves leftover autosaves from the old data folder.
void migrateLegacyAppData();
QString ffmpegPath();                // file or folder chosen in Preferences ('' = look next to the app and on PATH)
void setFfmpegPath(const QString& p);
// MCP server (lets AI apps on this computer drive the open project). Off by default; listens on 127.0.0.1 only, with a bearer token.
bool mcpEnabled();
void setMcpEnabled(bool on);
int mcpPort();                       // default 39281
void setMcpPort(int p);
QString mcpToken();                  // created on first use
QString mcpNewToken();               // replaces the token (existing connections stop working)
QString mcpOutputDir();              // the only place the AI may write files (default: Documents/MyndFrame/AI)
void setMcpOutputDir(const QString& d);
bool audioScrub();                   // play a short snippet of the sound while dragging the playhead (on by default)
void setAudioScrub(bool on);
int autosaveIntervalSeconds();
void setAutosaveIntervalSeconds(int s);
double defaultGridSize();
void setDefaultGridSize(double g);

QStringList recentFiles();
void addRecentFile(const QString& path);
void clearRecentFiles();

// Named custom workspace layouts (QMainWindow::saveState blobs).
QStringList workspaceNames();
QByteArray workspaceState(const QString& name);
void saveWorkspaceState(const QString& name, const QByteArray& state);
void removeWorkspace(const QString& name);

QByteArray windowGeometry();
void setWindowGeometry(const QByteArray& g);
QByteArray presetLayout(const QString& name);   // user's rearranged layout of a built-in workspace
void savePresetLayout(const QString& name, const QByteArray& state);
void removePresetLayout(const QString& name);
QString lastWorkspace();
void setLastWorkspace(const QString& n);

QString autosaveDir();

}  // namespace mynd::settings
