#pragma once

#include <QAction>
#include <QCloseEvent>
#include <QMainWindow>
#include <QMenu>
#include <QSplitter>
#include <QTimer>

#include "../Common/CommonTypes.h"
#include "../Common/MemoryCommon.h"
#include "MemCopy/DlgCopy.h"
#include "MemScanner/MemScanWidget.h"
#include "MemViewer/MemViewerWidget.h"
#include "MemWatcher/MemWatchWidget.h"
#include "StructEditor/StructEditorWidget.h"

class MainWindow : public QMainWindow
{
  Q_OBJECT

public:
  MainWindow();
  ~MainWindow() override;

  MainWindow(const MainWindow&) = delete;
  MainWindow(MainWindow&&) = delete;
  MainWindow& operator=(const MainWindow&) = delete;
  MainWindow& operator=(MainWindow&&) = delete;

  bool isRestartRequested() const;

  void closeEvent(QCloseEvent* event) override;
  void addWatchRequested(u32 address, Common::MemType type, size_t length, bool isUnsigned,
                         Common::MemBase base, bool isBranchAbsolute);
  void addSelectedResultsToWatchList(Common::MemType type, size_t length, bool isUnsigned,
                                     Common::MemBase base, bool isBranchAbsolute);
  void addAllResultsToWatchList(Common::MemType type, size_t length, bool isUnsigned,
                                Common::MemBase base, bool isBranchAbsolute);
  void updateDolphinHookingStatus();
  void onHookAttempt();
  void onUnhook();
  void onCollapseGroupsOnSaveTriggered(bool checked);
  void onAutoHookToggled(bool checked);
  void onHookIfNotHooked();
  void onCheckHookAlive();
  void onOpenMenViewer();
  void onOpenMemViewerWithAddress(u32 address);
  void updateMem2Status();

  void onSplitterMoved(int pos, int index);
  void onOpenWatchFile();
  void onSaveWatchFile();
  void onSaveAsWatchFile();
  void onClearWatchList();
  void onOpenSettings();
  void onImportFromCT();
  void onExportAsCSV();
  void onCopyMemory();
  void onScannerActionToggled(bool checked);
#ifdef __linux__
  void onCreateDesktopEntry();
#endif
  void onAbout();
  void onQuit();

  void onAutoLoadLastFileTriggered(bool checked);
  void onOpenStructEditor();

private:
  void makeMenus();
  void initialiseWidgets();
  void makeLayouts();
  void makeMemViewer();
  void updateStatusBar();
  void makeStructEditor();
  void showPermissionHelp();
  void restart();

  QSplitter* m_splitter{};

  MemWatchWidget* m_watcher{};
  MemScanWidget* m_scanner{};
  MemViewerWidget* m_viewer{};
  DlgCopy* m_copier{};
  StructEditorWidget* m_structEditor{};

  QTimer m_autoHookTimer;
  QTimer m_hookAliveTimer;
  int m_partialHookRehookAttempts{0};
  bool m_permissionHelpShown{false};
  bool m_restartRequested{false};

  QMenu* m_menuFile{};
  QMenu* m_menuEdit{};
  QMenu* m_menuDolphin{};
  QMenu* m_menuView{};
  QMenu* m_menuHelp{};
  QAction* m_actOpenWatchList{};
  QAction* m_actSaveWatchList{};
  QAction* m_actSaveAsWatchList{};
  QAction* m_actClearWatchList{};
  QAction* m_actImportFromCT{};
  QAction* m_actExportAsCSV{};
  QAction* m_actAutoloadLastFile{};
  QAction* m_actCollapseGroupsOnSave{};
  QAction* m_actSettings{};
  QAction* m_actAutoHook{};
  QAction* m_actHook{};
  QAction* m_actUnhook{};
  QAction* m_actMemoryViewer{};
  QAction* m_actCopyMemory{};
  QAction* m_actScanner{};
  QAction* m_actStructEditor{};
  QAction* m_actQuit{};
  QAction* m_actAbout{};
  QLabel* m_statusIcon{};
  QLabel* m_statusLabel{};
};
