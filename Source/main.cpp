#include <QApplication>
#include <QCommandLineParser>
#include <QMessageBox>
#include <QProcess>

#include "GUI/DesktopEntry.h"
#include "GUI/MainWindow.h"
#include "GUI/Settings/SConfig.h"

#include "version.h"

namespace
{
int runApplication(QApplication& app, bool& restartRequested)
{
  SConfig config;  // Initialize global settings object

  QCommandLineParser parser;
  parser.setApplicationDescription(
      QObject::tr("A RAM search made specifically to search, monitor and edit "
                  "the Dolphin Emulator's emulated memory."));
  parser.addHelpOption();
  parser.addVersionOption();

  const QCommandLineOption dolphinProcessNameOption(
      QStringList() << "d" << "dolphin-process-name",
      QObject::tr("Specify custom name for the Dolphin Emulator process. By default, "
                  "platform-specific names are used (e.g. \"Dolphin.exe\" on Windows, or "
                  "\"dolphin-emu\" on Linux or macOS). Check Task Manager or btop if in doubt."),
      "dolphin_process_name");
  parser.addOption(dolphinProcessNameOption);

  parser.process(app);

  const QString dolphinProcessName{parser.value(dolphinProcessNameOption)};
  if (!dolphinProcessName.isEmpty())
  {
    qputenv("DME_DOLPHIN_PROCESS_NAME", dolphinProcessName.toStdString().c_str());
  }

  MainWindow window;

  if (!config.ownsSettingsFile())
  {
    QMessageBox box(
        QMessageBox::Warning, QObject::tr("Another instance is already running"),
        QObject::tr(
            "Changes made to settings will not be preserved in this session. This includes changes "
            "to the watch list, which will need to be saved manually into a file."),
        QMessageBox::Ok);
    box.setWindowIcon(window.windowIcon());
    box.exec();
  }

  window.show();
  const int exitCode{QApplication::exec()};
  restartRequested = window.isRestartRequested();
  return exitCode;
}
}  // namespace

int main(int argc, char** argv)
{
  QApplication app(argc, argv);
  QApplication::setApplicationName("Dolphin Memory Engine");
  QApplication::setApplicationVersion(APP_VERSION);
  QApplication::setDesktopFileName(DesktopEntry::APP_ID);

  bool restartRequested{false};
  const int exitCode{runApplication(app, restartRequested)};

  // Only now are the settings flushed and their lock released for the new instance.
  if (restartRequested)
  {
    QProcess::startDetached(QCoreApplication::applicationFilePath(),
                            QCoreApplication::arguments().mid(1));
  }

  return exitCode;
}
