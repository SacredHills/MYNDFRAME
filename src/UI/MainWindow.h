#pragma once
#include <QAction>
#include <QActionGroup>
#include <QComboBox>
#include <QLabel>
#include <QMainWindow>
#include <QPointer>
class QDragEnterEvent;
class QDropEvent;
#include <memory>

#include "Core/Autosave.h"
#include "Core/ProjectIO.h"
#include "UI/CanvasView.h"
#include "UI/AnimationActions.h"
#include "UI/SymbolActions.h"
#include "UI/Scene3DActions.h"
#include "UI/Scene3DPanel.h"
#include "UI/Viewport3D.h"
#include "UI/EditorSession.h"
#include "UI/Panels.h"
#include "UI/Workspaces.h"

namespace mynd {
namespace mcp { class Server; }

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    MainWindow();
    ~MainWindow() override;

    Document* document() const { return m_doc.get(); }
    EditorSession* session() const { return m_session; }
    CanvasView* canvas() const { return m_canvas; }
    ads::CDockWidget* dock(const QString& key) const { return m_docks.value(key); }   // "canvas", "layers", "timeline", ...
    ads::CDockManager* dockManager() const { return m_dockManager; }
    CanvasView* openCanvasWindow();    // another view of the document in its own movable window (any screen); the main canvas stays in every workspace
    int canvasWindowCount() const { int n = 0; for (const auto& c : m_extraCanvases) if (c) ++n; return n; }
    LayerPanel* layerPanel() const { return m_layers; }
    WorkspaceManager* workspaces() const { return m_workspaces; }
    AnimationActions* animation() const { return m_anim; }
    SymbolActions* symbols() const { return m_symbolActions; }
    Scene3DActions* scene3d() const { return m_scene3dActions; }
    Viewport3D* viewport3d() const { return m_viewport3d; }
    Scene3DPanel* scene3dPanel() const { return m_scene3dPanel; }
    class EffectsPanel* effectsPanel() const { return m_effectsPanel; }
    void show3DPanels();
    Autosaver* autosaver() const { return m_autosave; }
    // Starts or stops the MCP server according to the preferences (AI apps on this computer can then drive the open project).
    void applyMcpSettings();
    mynd::mcp::Server* mcpServer() const { return m_mcp; }

    // Non-interactive API (used by menu handlers after dialogs, by tests and by command line).
    void newDocument(const CompositionSettings& s, bool withLayer = true);
    bool openFile(const QString& path, QString* error = nullptr);
    bool importImage(const QString& path, QString* error = nullptr);
    // Decodes an audio file (WAV, MP3, ... see Audio/AudioClip.h) into a new audio layer starting at the playhead.
    bool importAudio(const QString& path, QString* error = nullptr);
    // Writes the mix of all audible layers for the whole composition as a 16-bit stereo 48 kHz WAV.
    bool exportAudioMixdown(const QString& path, QString* error = nullptr);
    static bool isAudioFile(const QString& path);
    bool saveFile(const QString& path, QString* error = nullptr);
    bool exportImage(const QString& path, QString* error = nullptr);
    void adoptDocument(std::unique_ptr<Document> d);
    // Interactive helpers
    bool maybeSave();
    void offerRecovery();

protected:
    void closeEvent(QCloseEvent*) override;
    void dragEnterEvent(QDragEnterEvent*) override;
    void dropEvent(QDropEvent*) override;

private:
    mynd::mcp::Server* m_mcp = nullptr;
    void buildActions();
    void buildMenus();
    void buildEffectMenus(class QMenu* layerMenu);
    void buildToolbars();
    void buildDocks();
    void bindUndo();
    void updateTitle();
    void updateActionStates();
    void showLayerContextMenu(const QPoint& globalPos);
    void actNew();
    void actOpen();
    bool actSave();
    bool actSaveAs();
    void actExport();
    void actExportAnimation();
    void actImport();
    void actImportAudio();
    void actExportAudio();
    void actPreferences();
    void applyGpuSetting();
    void actAbout();
    void rebuildWorkspaceMenu();
    void mutateShapes(const QString& text, const std::function<void(ShapeList&, const QSet<QUuid>&)>& fn);
    void updateRecentMenu();
    void adjustBrushSize(double factor);

    std::unique_ptr<Document> m_doc;
    EditorSession* m_session;
    CanvasView* m_canvas;
    ads::CDockManager* m_dockManager = nullptr;
    QList<QPointer<CanvasView>> m_extraCanvases;
    QAction* aDetachCanvas = nullptr;
    LayerPanel* m_layers;
    WorkspaceManager* m_workspaces = nullptr;
    AnimationActions* m_anim = nullptr;
    SymbolActions* m_symbolActions = nullptr;
    Scene3DActions* m_scene3dActions = nullptr;
    Viewport3D* m_viewport3d = nullptr;
    Scene3DPanel* m_scene3dPanel = nullptr;
    class EffectsPanel* m_effectsPanel = nullptr;
    QLabel* m_crumb = nullptr;
    QToolButton* m_crumbExit = nullptr;
    QAction* m_crumbExitAction = nullptr;
    QAction* m_crumbAction = nullptr;
    void updateBreadcrumb();
    Autosaver* m_autosave;
    QMap<QString, ads::CDockWidget*> m_docks;
    QActionGroup* m_toolGroup;
    QMap<ToolId, QAction*> m_toolActions;
    QAction *aNew, *aOpen, *aSave, *aSaveAs, *aExport, *aExportAnim, *aImport, *aImportAudio, *aExportAudio, *aPrefs, *aQuit;
    QAction *aUndo, *aRedo, *aSelAll, *aDeselect, *aDeleteSel;
    QAction *aZoomIn, *aZoomOut, *aFit, *aActual, *aRotL, *aRotR, *aRotReset, *aGrid, *aRulers, *aGuides, *aMaskLines, *aSnap, *aClearGuides;
    QAction *aGroupShapes, *aUngroupShapes, *aFront, *aForward, *aBackward, *aBack;
    QAction *aNewRaster, *aNewVector, *aNewGroup, *aDup, *aDelLayer, *aGroupLayer, *aUngroupLayer, *aUp, *aDown, *aToggleVis, *aToggleLock, *aCopyLayer, *aCutLayer, *aPasteLayer, *aRenameLayer, *aTopLayer, *aBottomLayer;
    QMenu *m_recentMenu, *m_workspaceMenu;
    QComboBox* m_wsCombo;
    QLabel *m_zoomLabel, *m_posLabel, *m_layerLabel;
    QList<QMetaObject::Connection> m_undoConns;
};

}  // namespace mynd
