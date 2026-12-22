#include "MainWindow.h"

#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QShortcut>
#include <QStatusBar>
#include <QString>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <string>
#include <vector>

#include "../DolphinProcess/DolphinAccessor.h"
#include "../MemoryWatch/MemWatchEntry.h"
#include "GUICommon.h"
#include "Settings/DlgSettings.h"
#include "Settings/SConfig.h"

#ifdef __linux__
#include <QFile>
#include <QtEndian>
#include <linux/capability.h>
#include <sys/xattr.h>
#include <unistd.h>

#include "DesktopEntry.h"
#endif

namespace
{
// A running AppImage is mounted read-only and nosuid, so setcap cannot apply to it.
bool isAppImage()
{
  const QString appDir{QFileInfo(qEnvironmentVariable("APPDIR")).canonicalFilePath()};
  return !qEnvironmentVariableIsEmpty("APPIMAGE") && !appDir.isEmpty() &&
         QCoreApplication::applicationFilePath().startsWith(appDir + '/');
}

QString permissionFixCommand()
{
  if (isAppImage())
    return "echo 0 | sudo tee /proc/sys/kernel/yama/ptrace_scope";

  QString path{QCoreApplication::applicationFilePath()};
  path.replace("'", "'\\''");
  return "sudo setcap cap_sys_ptrace=eip '" + path + "'";
}

// True when setcap has been applied to the executable but this process predates it: file
// capabilities are only granted on exec.
bool isCapabilityPendingRestart()
{
#ifdef __linux__
  constexpr quint32 ptraceBit{1U << CAP_SYS_PTRACE};

  QFile status("/proc/self/status");
  if (!status.open(QIODevice::ReadOnly | QIODevice::Text))
    return false;
  while (!status.atEnd())
  {
    const QByteArray line{status.readLine()};
    if (line.startsWith("CapEff:") && (line.mid(7).trimmed().toULongLong(nullptr, 16) & ptraceBit))
      return false;
  }

  const QByteArray path{QFile::encodeName(QCoreApplication::applicationFilePath())};
  vfs_ns_cap_data data{};
  const ssize_t size{getxattr(path.constData(), "security.capability", &data, sizeof(data))};
  if (size < static_cast<ssize_t>(offsetof(vfs_ns_cap_data, data[0].inheritable)))
    return false;

  return (qFromLittleEndian(data.magic_etc) & VFS_CAP_FLAGS_EFFECTIVE) &&
         (qFromLittleEndian(data.data[0].permitted) & ptraceBit);
#else
  return false;
#endif
}

bool isPtraceScopeRelaxed()
{
#ifdef __linux__
  QFile file("/proc/sys/kernel/yama/ptrace_scope");
  return file.open(QIODevice::ReadOnly | QIODevice::Text) && file.readAll().trimmed() == "0";
#else
  return false;
#endif
}
}  // namespace

MainWindow::MainWindow()
{
  setWindowTitle(QApplication::applicationName() + " " + QApplication::applicationVersion());
  setWindowIcon(QIcon(":/logo.svg"));
  initialiseWidgets();
  makeLayouts();
  makeMenus();
  DolphinComm::DolphinAccessor::init();
  makeMemViewer();
  makeStructEditor();

  m_autoHookTimer.setInterval(1000);
  connect(&m_autoHookTimer, &QTimer::timeout, this, &MainWindow::onHookIfNotHooked);

  // Short enough that Dolphin can't stop and boot again between two checks.
  m_hookAliveTimer.setInterval(10);
  connect(&m_hookAliveTimer, &QTimer::timeout, this, &MainWindow::onCheckHookAlive);

  if (SConfig::getInstance().getMainWindowGeometry().size())
    restoreGeometry(SConfig::getInstance().getMainWindowGeometry());
  if (SConfig::getInstance().getMainWindowState().size())
    restoreState(SConfig::getInstance().getMainWindowState());

  GUICommon::changeApplicationStyle(
      static_cast<GUICommon::ApplicationStyle>(SConfig::getInstance().getTheme()));
  m_actAutoloadLastFile->setChecked(SConfig::getInstance().getAutoloadLastFile());

  // Connect struct updates to mem watch widget
  connect(m_structEditor, &StructEditorWidget::updateStructName, m_watcher,
          &MemWatchWidget::onUpdateStructName);
  connect(m_structEditor, &StructEditorWidget::updateStructDetails, m_watcher,
          &MemWatchWidget::onUpdateStructDetails);
  connect(m_structEditor, &StructEditorWidget::structAddedRemoved, m_watcher,
          &MemWatchWidget::onStructDefAddRemove);

  // Connect load/save structs on load/save watch file
  connect(m_watcher, &MemWatchWidget::loadStructDefsFromJson, m_structEditor,
          &StructEditorWidget::readStructTreeFromFile);
  connect(m_watcher, &MemWatchWidget::writeStructDefTreeToJson, m_structEditor,
          &StructEditorWidget::writeStructDefTreeToJson);

  if (m_actAutoloadLastFile->isChecked() && !SConfig::getInstance().getLastLoadedFile().isEmpty())
  {
    m_watcher->setStructDefs(m_structEditor->getStructDefs(), m_structEditor->getStructMap());
    m_watcher->openWatchFile(SConfig::getInstance().getLastLoadedFile());
  }
  else
  {
    m_structEditor->restoreStructTreeFromSettings(SConfig::getInstance().getStructDefs());
    m_watcher->setStructDefs(m_structEditor->getStructDefs(), m_structEditor->getStructMap());
    m_watcher->restoreWatchModel(SConfig::getInstance().getWatchModel());
  }

  m_actCollapseGroupsOnSave->setChecked(SConfig::getInstance().getCollapseGroupsOnSave());
  m_viewer->setStructDefs(m_structEditor->getStructDefs());
  m_actAutoHook->setChecked(SConfig::getInstance().getAutoHook());

  if (m_actAutoHook->isChecked())
    onHookAttempt();
  else
    onUnhook();
}

MainWindow::~MainWindow()
{
  delete m_copier;
  delete m_viewer;
  delete m_watcher;
  delete m_structEditor;
  DolphinComm::DolphinAccessor::free();
}

void MainWindow::makeMenus()
{
  m_actOpenWatchList = new QAction(tr("&Open..."), this);
  m_actSaveWatchList = new QAction(tr("&Save"), this);
  m_actSaveAsWatchList = new QAction(tr("&Save as..."), this);
  m_actClearWatchList = new QAction(tr("&Clear watchlist and structs"), this);
  m_actImportFromCT = new QAction(tr("&Import from Cheat Engine's CT file..."), this);
  m_actExportAsCSV = new QAction(tr("&Export as CSV..."), this);
  m_actAutoloadLastFile = new QAction(tr("Auto-load last file"), this);
  m_actAutoloadLastFile->setCheckable(true);
  m_actCollapseGroupsOnSave = new QAction(tr("Collapse Groups on save"), this);
  m_actCollapseGroupsOnSave->setCheckable(true);
  QAction* const actOpenConfigDir{new QAction(tr("Open Configuration Directory..."), this)};

  m_actOpenWatchList->setShortcut(Qt::Modifier::CTRL | Qt::Key::Key_O);
  m_actSaveWatchList->setShortcut(Qt::Modifier::CTRL | Qt::Key::Key_S);
  m_actSaveAsWatchList->setShortcut(Qt::Modifier::CTRL | Qt::Modifier::SHIFT | Qt::Key::Key_S);
  m_actImportFromCT->setShortcut(Qt::Modifier::CTRL | Qt::Key::Key_I);

  m_actSettings = new QAction(tr("&Settings"), this);

  m_actAutoHook = new QAction(tr("&Auto-hook"), this);
  m_actAutoHook->setCheckable(true);
  m_actHook = new QAction(tr("&Hook"), this);
  m_actUnhook = new QAction(tr("&Unhook"), this);

  m_actMemoryViewer = new QAction(tr("&Memory Viewer"), this);
  m_actCopyMemory = new QAction(tr("&Copy Memory Range"), this);
  m_actScanner = new QAction(tr("&Scanner"), this);
  m_actScanner->setShortcut(QKeySequence("F3"));
  m_actScanner->setCheckable(true);
  QTimer::singleShot(0, [this]() {
    QSignalBlocker signalBlocker(m_actScanner);
    m_actScanner->setChecked(m_splitter->sizes()[0] > 0);
  });
  m_actStructEditor = new QAction(tr("Struct &Editor"), this);

  m_actQuit = new QAction(tr("&Quit"), this);
  m_actAbout = new QAction(tr("&About"), this);
  connect(m_actOpenWatchList, &QAction::triggered, this, &MainWindow::onOpenWatchFile);
  connect(m_actSaveWatchList, &QAction::triggered, this, &MainWindow::onSaveWatchFile);
  connect(m_actSaveAsWatchList, &QAction::triggered, this, &MainWindow::onSaveAsWatchFile);
  connect(m_actClearWatchList, &QAction::triggered, this, &MainWindow::onClearWatchList);
  connect(m_actImportFromCT, &QAction::triggered, this, &MainWindow::onImportFromCT);
  connect(m_actExportAsCSV, &QAction::triggered, this, &MainWindow::onExportAsCSV);
  connect(actOpenConfigDir, &QAction::triggered, this, []() {
    const QString filepath{SConfig::getInstance().getSettingsFilepath()};
    const QFileInfo fileInfo{filepath};
    const QUrl url{QUrl::fromLocalFile(fileInfo.absolutePath())};
    QDesktopServices::openUrl(url);
  });

  connect(m_actAutoloadLastFile, &QAction::triggered, this,
          &MainWindow::onAutoLoadLastFileTriggered);

  connect(m_actCollapseGroupsOnSave, &QAction::triggered, this,
          &MainWindow::onCollapseGroupsOnSaveTriggered);

  connect(m_actSettings, &QAction::triggered, this, &MainWindow::onOpenSettings);

  connect(m_actAutoHook, &QAction::toggled, this, &MainWindow::onAutoHookToggled);
  connect(m_actHook, &QAction::triggered, this, &MainWindow::onHookAttempt);
  connect(m_actUnhook, &QAction::triggered, this, &MainWindow::onUnhook);

  connect(m_actMemoryViewer, &QAction::triggered, this, &MainWindow::onOpenMenViewer);
  connect(m_actCopyMemory, &QAction::triggered, this, &MainWindow::onCopyMemory);
  connect(m_actScanner, &QAction::toggled, this, &MainWindow::onScannerActionToggled);
  connect(m_actStructEditor, &QAction::triggered, this, &MainWindow::onOpenStructEditor);

  connect(m_actQuit, &QAction::triggered, this, &MainWindow::onQuit);
  connect(m_actAbout, &QAction::triggered, this, &MainWindow::onAbout);

  m_menuFile = menuBar()->addMenu(tr("&File"));
  m_menuFile->addAction(m_actOpenWatchList);
  m_menuFile->addAction(m_actSaveWatchList);
  m_menuFile->addAction(m_actSaveAsWatchList);
  m_menuFile->addAction(m_actClearWatchList);
  m_menuFile->addSeparator();
  m_menuFile->addAction(m_actImportFromCT);
  m_menuFile->addAction(m_actExportAsCSV);
  m_menuFile->addSeparator();
  m_menuFile->addAction(m_actAutoloadLastFile);
  m_menuFile->addAction(m_actCollapseGroupsOnSave);
  m_menuFile->addSeparator();
  m_menuFile->addAction(actOpenConfigDir);
#ifdef __linux__
  m_menuFile->addAction(tr("Create Desktop Entry..."), this, &MainWindow::onCreateDesktopEntry);
#endif
  m_menuFile->addSeparator();
  m_menuFile->addAction(m_actQuit);

  m_menuEdit = menuBar()->addMenu(tr("&Edit"));
  m_menuEdit->addAction(m_actSettings);

  m_menuDolphin = menuBar()->addMenu(tr("&Dolphin"));
  m_menuDolphin->addAction(m_actAutoHook);
  m_menuDolphin->addSeparator();
  m_menuDolphin->addAction(m_actHook);
  m_menuDolphin->addAction(m_actUnhook);

  m_menuView = menuBar()->addMenu(tr("&View"));
  m_menuView->addAction(m_actMemoryViewer);
  m_menuView->addAction(m_actCopyMemory);
  m_menuView->addAction(m_actScanner);
  m_menuView->addAction(m_actStructEditor);

  m_menuHelp = menuBar()->addMenu(tr("&Help"));
  m_menuHelp->addAction(m_actAbout);
}

void MainWindow::initialiseWidgets()
{
  m_scanner = new MemScanWidget();
  m_scanner->setShowThreshold(
      static_cast<size_t>(SConfig::getInstance().getScannerShowThreshold()));
  connect(m_scanner, &MemScanWidget::requestAddWatchEntry, this, &MainWindow::addWatchRequested);
  connect(m_scanner, &MemScanWidget::requestAddAllResultsToWatchList, this,
          &MainWindow::addAllResultsToWatchList);
  connect(m_scanner, &MemScanWidget::requestAddSelectedResultsToWatchList, this,
          &MainWindow::addSelectedResultsToWatchList);

  m_watcher = new MemWatchWidget(this);

  connect(m_scanner, &MemScanWidget::mustUnhook, this, &MainWindow::onUnhook);
  connect(m_watcher, &MemWatchWidget::mustUnhook, this, &MainWindow::onUnhook);

  m_copier = new DlgCopy(this);
}

void MainWindow::makeLayouts()
{
  QFrame* separatorline = new QFrame();
  separatorline->setFrameShape(QFrame::HLine);

  m_splitter = new QSplitter(Qt::Vertical);
  m_splitter->addWidget(m_scanner);
  m_splitter->addWidget(m_watcher);

  if (SConfig::getInstance().getSplitterState().size())
    m_splitter->restoreState(SConfig::getInstance().getSplitterState());

  connect(m_splitter, &QSplitter::splitterMoved, this, &MainWindow::onSplitterMoved);

  m_statusIcon = new QLabel;
  m_statusLabel = new QLabel;

  QWidget* statusWidget{new QWidget};
  QHBoxLayout* statusLayout{new QHBoxLayout(statusWidget)};
  statusLayout->setContentsMargins(0, 0, 0, 0);
  statusLayout->setContentsMargins(statusLayout->spacing(), 0, 0, 0);
  statusLayout->addWidget(m_statusIcon);
  statusLayout->addWidget(m_statusLabel);

  QStatusBar* const statusBar{new QStatusBar};
  statusBar->addWidget(statusWidget);

  setCentralWidget(m_splitter);
  setStatusBar(statusBar);
}

void MainWindow::makeMemViewer()
{
  m_viewer = new MemViewerWidget(nullptr);
  m_viewer->setWindowIcon(windowIcon());
  connect(m_viewer, &MemViewerWidget::mustUnhook, this, &MainWindow::onUnhook);
  connect(m_viewer, &MemViewerWidget::addWatchRequested, m_watcher, &MemWatchWidget::addWatchEntry);
  m_viewer->setWatchModel(m_watcher->getWatchModel());
  connect(m_watcher, &MemWatchWidget::goToAddressInViewer, this,
          &MainWindow::onOpenMemViewerWithAddress);
}

void MainWindow::addSelectedResultsToWatchList(Common::MemType type, size_t length, bool isUnsigned,
                                               Common::MemBase base, bool isBranchAbsolute)
{
  QModelIndexList selection = m_scanner->getSelectedResults();
  std::vector<MemWatchEntry*> entries;
  entries.reserve(selection.count());
  for (int i = 0; i < selection.count(); i++)
  {
    u32 address = m_scanner->getResultListModel()->getResultAddress(selection.at(i).row());
    entries.push_back(new MemWatchEntry(tr("No label"), address, type, base, isUnsigned, length,
                                        false, isBranchAbsolute));
  }
  m_watcher->addWatchEntries(entries);
}

void MainWindow::addAllResultsToWatchList(Common::MemType type, size_t length, bool isUnsigned,
                                          Common::MemBase base, bool isBranchAbsolute)
{
  const size_t count = m_scanner->getResultCount();
  std::vector<MemWatchEntry*> entries;
  entries.reserve(count);
  for (size_t i = 0; i < count; ++i)
  {
    u32 address = m_scanner->getResultAddressAt(static_cast<int>(i));
    entries.push_back(new MemWatchEntry(tr("No label"), address, type, base, isUnsigned, length,
                                        false, isBranchAbsolute));
  }
  m_watcher->addWatchEntries(entries);
}

void MainWindow::addWatchRequested(u32 address, Common::MemType type, size_t length,
                                   bool isUnsigned, Common::MemBase base, bool isBranchAbsolute)
{
  MemWatchEntry* newEntry = new MemWatchEntry(tr("No label"), address, type, base, isUnsigned,
                                              length, false, isBranchAbsolute);
  m_watcher->addWatchEntry(newEntry);
}

void MainWindow::onOpenMenViewer()
{
  m_viewer->show();
  m_viewer->raise();
}

void MainWindow::onOpenMemViewerWithAddress(u32 address)
{
  m_viewer->goToAddress(address);
  m_viewer->show();
}

void MainWindow::updateMem2Status()
{
  updateStatusBar();
  m_viewer->onMEM2StatusChanged(DolphinComm::DolphinAccessor::isMEM2Present());
}

void MainWindow::updateDolphinHookingStatus()
{
  updateStatusBar();
  switch (DolphinComm::DolphinAccessor::getStatus())
  {
  case DolphinComm::DolphinAccessor::DolphinStatus::hooked:
  {
    m_scanner->setEnabled(true);
    m_copier->setEnabled(true);
    m_actMemoryViewer->setEnabled(true);
    m_actCopyMemory->setEnabled(true);
    m_actHook->setEnabled(false);
    m_actUnhook->setEnabled(!m_actAutoHook->isChecked());
    break;
  }
  case DolphinComm::DolphinAccessor::DolphinStatus::notRunning:
  {
    m_scanner->setDisabled(true);
    m_copier->setDisabled(true);
    m_actMemoryViewer->setDisabled(true);
    m_actCopyMemory->setDisabled(true);
    m_actHook->setEnabled(!m_actAutoHook->isChecked());
    m_actUnhook->setEnabled(false);
    break;
  }
  case DolphinComm::DolphinAccessor::DolphinStatus::noEmu:
  case DolphinComm::DolphinAccessor::DolphinStatus::noPermission:
  {
    m_scanner->setDisabled(true);
    m_copier->setDisabled(true);
    m_actMemoryViewer->setDisabled(true);
    m_actCopyMemory->setDisabled(true);
    m_actHook->setEnabled(!m_actAutoHook->isChecked());
    m_actUnhook->setEnabled(false);
    break;
  }
  case DolphinComm::DolphinAccessor::DolphinStatus::unHooked:
  {
    m_scanner->setDisabled(true);
    m_copier->setDisabled(true);
    m_actMemoryViewer->setDisabled(true);
    m_actCopyMemory->setDisabled(true);
    m_actHook->setEnabled(!m_actAutoHook->isChecked());
    m_actUnhook->setEnabled(false);
    break;
  }
  }
}

void MainWindow::onHookAttempt()
{
  DolphinComm::DolphinAccessor::hook();
  updateDolphinHookingStatus();
  if (DolphinComm::DolphinAccessor::getStatus() ==
          DolphinComm::DolphinAccessor::DolphinStatus::noPermission &&
      !m_permissionHelpShown)
  {
    m_permissionHelpShown = true;
    // Deferred so the main window is visible behind the dialog when this happens at startup.
    QTimer::singleShot(0, this, &MainWindow::showPermissionHelp);
  }
  if (DolphinComm::DolphinAccessor::getStatus() ==
      DolphinComm::DolphinAccessor::DolphinStatus::hooked)
  {
    m_scanner->getUpdateTimer()->start(SConfig::getInstance().getScannerUpdateTimerMs());
    m_watcher->getUpdateTimer()->start(SConfig::getInstance().getWatcherUpdateTimerMs());
    m_watcher->getFreezeTimer()->start(SConfig::getInstance().getFreezeTimerMs());
    m_viewer->getUpdateTimer()->start(SConfig::getInstance().getViewerUpdateTimerMs());
    m_viewer->hookStatusChanged(true);
    // Values are only repainted when they change, so redraw what was shown while unhooked
    m_watcher->update();
    m_hookAliveTimer.start();
    updateMem2Status();
  }
}

void MainWindow::onCheckHookAlive()
{
  if (DolphinComm::DolphinAccessor::getStatus() ==
          DolphinComm::DolphinAccessor::DolphinStatus::hooked &&
      !DolphinComm::DolphinAccessor::isHookAlive())
  {
    onUnhook();
  }
}

void MainWindow::showPermissionHelp()
{
  const QString text{isAppImage() ?
                         tr("Dolphin Memory Engine needs permission to read Dolphin's memory. Run "
                            "this command in a terminal (lasts until reboot):") :
                         tr("Dolphin Memory Engine needs permission to read Dolphin's memory. Run "
                            "this command in a terminal:")};

  QDialog dialog(this);
  dialog.setWindowTitle(tr("Missing permission"));

  QLabel* const lblText{new QLabel(text)};
  lblText->setWordWrap(true);

  QLineEdit* const txbCommand{new QLineEdit(permissionFixCommand())};
  txbCommand->setReadOnly(true);
  txbCommand->setCursorPosition(0);
  txbCommand->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
  const QFontMetrics metrics{txbCommand->fontMetrics()};
  txbCommand->setMinimumWidth(
      std::min(metrics.horizontalAdvance(txbCommand->text()), metrics.averageCharWidth() * 80) +
      metrics.averageCharWidth() * 4);

  QLabel* const lblNote{
      new QLabel(tr("See the <a href=\"%1\">README</a> for more troubleshooting steps if this "
                    "doesn't work for you.")
                     .arg("https://github.com/aldelaro5/dolphin-memory-engine#troubleshooting"))};
  lblNote->setWordWrap(true);
  lblNote->setOpenExternalLinks(true);

  QDialogButtonBox* const buttonBox{new QDialogButtonBox(QDialogButtonBox::Close)};
  QPushButton* const btnCopy{
      buttonBox->addButton(tr("Copy Command"), QDialogButtonBox::ActionRole)};
  QPushButton* const btnRestart{buttonBox->addButton(tr("Restart"), QDialogButtonBox::AcceptRole)};
  btnRestart->setVisible(false);
  connect(btnCopy, &QPushButton::clicked, &dialog,
          [txbCommand] { QGuiApplication::clipboard()->setText(txbCommand->text()); });
  connect(buttonBox, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  connect(buttonBox, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

  const bool appImage{isAppImage()};
  QTimer pollTimer;
  const auto checkPermissionGranted{[&] {
    if (appImage ? !isPtraceScopeRelaxed() : !isCapabilityPendingRestart())
      return;
    pollTimer.stop();
    lblText->setText(appImage ? tr("Success! Dolphin Memory Engine can now be used.") :
                                tr("Success! Restart to use Dolphin Memory Engine."));
    lblText->setWordWrap(false);
    txbCommand->setVisible(false);
    lblNote->setVisible(false);
    btnCopy->setVisible(false);
    QPushButton* const btnDefault{appImage ? buttonBox->button(QDialogButtonBox::Close) :
                                             btnRestart};
    btnDefault->setVisible(true);
    btnDefault->setDefault(true);
    btnDefault->setFocus();
    dialog.setWindowTitle(tr("Permission granted"));
    dialog.layout()->setSizeConstraint(QLayout::SetFixedSize);
  }};
  connect(&pollTimer, &QTimer::timeout, &dialog, checkPermissionGranted);

  QVBoxLayout* const layout{new QVBoxLayout(&dialog)};
  layout->addWidget(lblText);
  layout->addWidget(txbCommand);
  layout->addWidget(lblNote);
  layout->addWidget(buttonBox);

  // If ptrace_scope is already relaxed, something else is blocking access
  if (!appImage || !isPtraceScopeRelaxed())
  {
    checkPermissionGranted();
    pollTimer.start(1000);
  }

  if (dialog.exec() == QDialog::Accepted)
    restart();
}

void MainWindow::restart()
{
  m_restartRequested = true;
  if (!close())
    m_restartRequested = false;
}

bool MainWindow::isRestartRequested() const
{
  return m_restartRequested;
}

void MainWindow::onUnhook()
{
  m_hookAliveTimer.stop();
  m_scanner->getUpdateTimer()->stop();
  m_watcher->getUpdateTimer()->stop();
  m_watcher->getFreezeTimer()->stop();
  m_viewer->getUpdateTimer()->stop();
  m_viewer->hookStatusChanged(false);
  DolphinComm::DolphinAccessor::unHook();
  updateDolphinHookingStatus();
  m_watcher->update();

  m_partialHookRehookAttempts = 0;
}

void MainWindow::onAutoLoadLastFileTriggered(const bool checked)
{
  if (checked)
    return;
  if (!m_watcher->warnIfUnsavedChanges())
    return;
  m_watcher->clearWatchList();
  m_watcher->restoreWatchModel(SConfig::getInstance().getWatchModel());
  updateStatusBar();
}

void MainWindow::onCollapseGroupsOnSaveTriggered(const bool checked)
{
  SConfig::getInstance().setCollapseGroupsOnSave(checked);
}

void MainWindow::onAutoHookToggled(const bool checked)
{
  if (checked)
  {
    m_autoHookTimer.start();
    onHookAttempt();
  }
  else
  {
    m_autoHookTimer.stop();
  }

  updateDolphinHookingStatus();
}

void MainWindow::onHookIfNotHooked()
{
  if (DolphinComm::DolphinAccessor::getStatus() !=
      DolphinComm::DolphinAccessor::DolphinStatus::hooked)
  {
    onHookAttempt();
  }
  else
  {
    // Occasionally, DME can successfully hook to Dolphin before the game ID has been written to
    // memory, leading to a partial hook status. To mitigate this scenario, there will be a few
    // attempts to rehook.
    static constexpr int MAX_PARTIAL_HOOK_REHOOK_ATTEMPTS{5};
    if (m_partialHookRehookAttempts < MAX_PARTIAL_HOOK_REHOOK_ATTEMPTS &&
        !DolphinComm::DolphinAccessor::isGameIDValid())
    {
      ++m_partialHookRehookAttempts;
      onHookAttempt();
    }
  }
}

void MainWindow::onSplitterMoved(const int pos, const int index)
{
  (void)pos;
  (void)index;

  SConfig::getInstance().setSplitterState(m_splitter->saveState());

  const QList<int> currentSizes{m_splitter->sizes()};
  const int totalSize{std::accumulate(currentSizes.begin(), currentSizes.end(), 0)};
  const double scannerSize{static_cast<double>(currentSizes[0])};
  const bool scannerVisible{scannerSize > 0};
  if (scannerVisible)
  {
    const double scannerFactor{scannerSize / static_cast<double>(totalSize)};
    m_splitter->setProperty("previous_scanner_factor", scannerFactor);
  }

  {
    QSignalBlocker signalBlocker(m_actScanner);
    m_actScanner->setChecked(scannerVisible);
  }
}

void MainWindow::onOpenWatchFile()
{
  if (m_watcher->warnIfUnsavedChanges())
    m_watcher->openWatchFile(QString());
  updateStatusBar();
}

void MainWindow::onSaveWatchFile()
{
  m_watcher->saveWatchFile();
  updateStatusBar();
}

void MainWindow::onSaveAsWatchFile()
{
  m_watcher->saveAsWatchFile();
  updateStatusBar();
}

void MainWindow::onClearWatchList()
{
  m_watcher->clearWatchList();
  updateStatusBar();
}

void MainWindow::onImportFromCT()
{
  m_watcher->importFromCTFile();
}

void MainWindow::onExportAsCSV()
{
  m_watcher->exportWatchListAsCSV();
}

void MainWindow::onCopyMemory()
{
  m_copier->show();
  m_copier->raise();
}

void MainWindow::onScannerActionToggled(const bool checked)
{
  const QList<int> currentSizes{m_splitter->sizes()};
  const int totalSize{std::accumulate(currentSizes.begin(), currentSizes.end(), 0)};

  QList<int> sizes;
  if (!checked)
  {
    const double scannerSize{static_cast<double>(currentSizes[0])};
    const double scannerFactor{scannerSize / static_cast<double>(totalSize)};
    m_splitter->setProperty("previous_scanner_factor", scannerFactor);

    sizes << 0 << totalSize;
  }
  else
  {
    const QVariant scannerFactorVariant{m_splitter->property("previous_scanner_factor")};
    const double scannerFactor{scannerFactorVariant.isValid() ? scannerFactorVariant.toDouble() :
                                                                0.5};
    const int scannerSize{static_cast<int>(std::round(scannerFactor * totalSize))};

    sizes << scannerSize << totalSize - scannerSize;
  }

  m_splitter->setSizes(sizes);

  SConfig::getInstance().setSplitterState(m_splitter->saveState());
}

void MainWindow::onOpenSettings()
{
  DlgSettings* dlg = new DlgSettings(this);
  int dlgResult = dlg->exec();
  delete dlg;
  if (dlgResult == QDialog::Accepted)
  {
    m_scanner->getUpdateTimer()->stop();
    m_watcher->getUpdateTimer()->stop();
    m_watcher->getFreezeTimer()->stop();
    m_viewer->getUpdateTimer()->stop();
    if (DolphinComm::DolphinAccessor::getStatus() ==
        DolphinComm::DolphinAccessor::DolphinStatus::hooked)
    {
      m_scanner->getUpdateTimer()->start(SConfig::getInstance().getScannerUpdateTimerMs());
      m_watcher->getUpdateTimer()->start(SConfig::getInstance().getWatcherUpdateTimerMs());
      m_watcher->getFreezeTimer()->start(SConfig::getInstance().getFreezeTimerMs());
      m_viewer->getUpdateTimer()->start(SConfig::getInstance().getViewerUpdateTimerMs());
    }
    m_scanner->setShowThreshold(
        static_cast<size_t>(SConfig::getInstance().getScannerShowThreshold()));
  }
}

#ifdef __linux__
void MainWindow::onCreateDesktopEntry()
{
  const QString title{tr("Create Desktop Entry")};

  if (geteuid() == 0)
  {
    QMessageBox::warning(this, title, tr("Not available when running as root"));
    return;
  }

  QString question{tr("Add a desktop entry for easier access such as from your system menu?")};
  if (QFile::exists(DesktopEntry::filePath()))
    question += "\n\n" + tr("The existing entry will be replaced.");
  if (QMessageBox::question(this, title, question, QMessageBox::Ok | QMessageBox::Cancel,
                            QMessageBox::Ok) != QMessageBox::Ok)
    return;

  const QString executable{isAppImage() ? qEnvironmentVariable("APPIMAGE") :
                                          QCoreApplication::applicationFilePath()};
  const QString error{DesktopEntry::create(executable)};
  if (error.isEmpty())
    QMessageBox::information(this, title,
                             tr("Desktop entry created:\n%1").arg(DesktopEntry::filePath()));
  else
    QMessageBox::critical(this, title, error);
}
#endif

void MainWindow::onAbout()
{
  const int fontHeight{fontMetrics().height()};

  QLabel* const logo_label{new QLabel};
  logo_label->setPixmap(windowIcon().pixmap(fontHeight * 10, fontHeight * 10));
  logo_label->setContentsMargins(fontHeight, 0, fontHeight, 0);

  QLabel* const text_label{new QLabel(
      QStringLiteral(R"(
<p><font size="+3">%APPLICATION%</font></p>

<p><small>%QT_VERSION%</small></p>

<br/>

<p>%ABOUT_DESC%</p>
<p>%LICENSE_DESC%</p>

<br/>

<p>
<a href='%URL%'>%SOURCE_CODE%</a> |
<a href='%URL%/blob/master/LICENSE'>%LICENSE%</a> |
<a href='%URL%/graphs/contributors'>%CONTRIBUTORS%</a> |
<a href='%URL%/releases'>%UPDATES%</a>
</p>
)")
          .replace("%APPLICATION%",
                   QApplication::applicationName() + " " + QApplication::applicationVersion())
          .replace("%QT_VERSION%", tr("Built with Qt %1").arg(QT_VERSION_STR))
          .replace("%ABOUT_DESC%",
                   tr("A RAM search made to facilitate research and reverse engineering of "
                      "GameCube and Wii games using the Dolphin Emulator."))
          .replace("%LICENSE_DESC%",
                   tr("This program is licensed under the MIT license. You should have received a "
                      "copy of the MIT license along with this program."))
          .replace("%URL%", "https://github.com/aldelaro5/dolphin-memory-engine")
          .replace("%SOURCE_CODE%", tr("Source Code"))
          .replace("%LICENSE%", tr("License"))
          .replace("%CONTRIBUTORS%", tr("Contributors"))
          .replace("%UPDATES%", tr("Updates")))};
  text_label->setTextInteractionFlags(Qt::TextBrowserInteraction);
  text_label->setOpenExternalLinks(true);
  text_label->setWordWrap(true);

  QLabel* const copyright_label{new QLabel(
      QStringLiteral("<small>\u00A9 2017+ %1 Team</small>").arg(QApplication::applicationName()))};
  copyright_label->setAlignment(Qt::AlignCenter);
  copyright_label->setContentsMargins(0, fontHeight * 2, 0, 0);

  QVBoxLayout* const main_layout{new QVBoxLayout};
  QHBoxLayout* const horizontal_layout{new QHBoxLayout};
  main_layout->addLayout(horizontal_layout);
  main_layout->addWidget(copyright_label);
  horizontal_layout->setAlignment(Qt::AlignLeft);
  horizontal_layout->addWidget(logo_label);
  horizontal_layout->addWidget(text_label);

  QDialog dialog(this);
  dialog.setWindowTitle(tr("About %1").arg(QApplication::applicationName()));
  dialog.setWindowFlags(windowFlags() & ~Qt::WindowContextHelpButtonHint);
  dialog.setLayout(main_layout);
  dialog.exec();
}

void MainWindow::onQuit()
{
  close();
}

void MainWindow::onOpenStructEditor()
{
  m_structEditor->show();
  m_structEditor->raise();
}

void MainWindow::closeEvent(QCloseEvent* event)
{
  SConfig::getInstance().setAutoHook(m_actAutoHook->isChecked());
  SConfig::getInstance().setAutoloadLastFile(m_actAutoloadLastFile->isChecked());
  SConfig::getInstance().setLastLoadedFile(m_watcher->m_watchListFile);
  SConfig::getInstance().setCollapseGroupsOnSave(m_actCollapseGroupsOnSave->isChecked());
  if (!m_actAutoloadLastFile->isChecked() || m_watcher->m_watchListFile.isEmpty())
  {
    SConfig::getInstance().setWatchModel(m_watcher->saveWatchModel());
    SConfig::getInstance().setStructDefs(m_structEditor->saveStructTreeToSettings());
  }
  SConfig::getInstance().setMainWindowGeometry(saveGeometry());
  SConfig::getInstance().setMainWindowState(saveState());

  // Give the user a chance to save the ephemeral watch model or if they are using auto-loading of a
  // file rather than the stored watchmodel
  if (!SConfig::getInstance().ownsSettingsFile() || m_actAutoloadLastFile->isChecked())
  {
    if (!m_watcher->warnIfUnsavedChanges())
    {
      event->setAccepted(false);
      return;
    }
  }

  m_viewer->close();
  m_structEditor->close();
  event->accept();
}

void MainWindow::updateStatusBar()
{
  QIcon icon;
  QStringList tags;
  QStringList toolTipLines;

  switch (DolphinComm::DolphinAccessor::getStatus())
  {
  case DolphinComm::DolphinAccessor::DolphinStatus::hooked:
  {
    static const QIcon s_icon(":/status_hooked.svg");
    icon = s_icon;

    tags << tr("Hooked");

    const bool mem2{DolphinComm::DolphinAccessor::isMEM2Present()};
    const bool aram{!mem2 && DolphinComm::DolphinAccessor::isARAMAccessible()};

    tags << QString::fromStdString(DolphinComm::DolphinAccessor::getGameID());

    toolTipLines << tr("Hooked to Dolphin successfully. Current start address: %1")
                        .arg(QString::number(DolphinComm::DolphinAccessor::getEmuRAMAddressStart(),
                                             16)
                                 .toUpper());

    tags << tr("MEM1");
    if (mem2)
    {
      tags << tr("MEM2");
      toolTipLines << tr("The extended Wii-only memory is present.");
    }
    else
    {
      if (aram)
      {
        tags << tr("ARAM");
        toolTipLines << tr("Dolphin's ARAM is accessible.");
      }
      else
      {
        toolTipLines << tr("Dolphin's ARAM is inaccessible; turn off MMU to use it.");
      }
    }

    break;
  }
  case DolphinComm::DolphinAccessor::DolphinStatus::notRunning:
  {
    static const QIcon s_icon(":/status_absent.svg");
    icon = s_icon;
    tags << tr("Dolphin not detected");
    toolTipLines << tr("Unable to hook to Dolphin. Dolphin does not appear to be running.");
    break;
  }
  case DolphinComm::DolphinAccessor::DolphinStatus::noEmu:
  {
    static const QIcon s_icon(":/status_present.svg");
    icon = s_icon;
    tags << tr("No game running");
    toolTipLines << tr("Unable to hook to Dolphin. The process appears to be running, but no "
                       "emulation has been started.");
    break;
  }
  case DolphinComm::DolphinAccessor::DolphinStatus::noPermission:
  {
    static const QIcon s_icon(":/status_present.svg");
    icon = s_icon;
    if (isCapabilityPendingRestart())
    {
      tags << tr("Restart required");
      toolTipLines << tr("Success! Restart to use Dolphin Memory Engine.");
    }
    else
    {
      tags << tr("Missing permission");
      toolTipLines << tr("Dolphin Memory Engine needs permission to read Dolphin's memory. Run:")
                   << "<code>" + permissionFixCommand().toHtmlEscaped() + "</code>";
    }
    break;
  }
  case DolphinComm::DolphinAccessor::DolphinStatus::unHooked:
  {
    static const QIcon s_icon(":/status_unhooked.svg");
    icon = s_icon;
    tags << tr("Unhooked");
    toolTipLines << tr("Unhooked. Press <b>Dolphin > Hook</b> to hook to Dolphin.");
    break;
  }
  }

  if (!m_watcher->m_watchListFile.isEmpty())
  {
    if (m_watcher->m_watchListFile.size() > 50)
      tags << "..." + m_watcher->m_watchListFile.right(47);
    else
      tags << m_watcher->m_watchListFile;
  }

  const QSize actualIconSize{icon.actualSize(QSize(100, 100))};
  const double aspectRatio{static_cast<double>(actualIconSize.width()) /
                           static_cast<double>(actualIconSize.height())};
  const int fontHeight{fontMetrics().height()};
  const int iconHeight{fontHeight};
  const int iconWidth{static_cast<int>(std::round(static_cast<double>(iconHeight) * aspectRatio))};
  m_statusIcon->setPixmap(icon.pixmap(iconWidth, iconHeight));

  m_statusLabel->setText(tags.join(" | "));

  const QString toolTip{toolTipLines.join("\n\n")};
  m_statusLabel->parentWidget()->setToolTip(toolTip);
}

void MainWindow::makeStructEditor()
{
  m_structEditor = new StructEditorWidget(nullptr);
  m_structEditor->setWindowIcon(windowIcon());
}
