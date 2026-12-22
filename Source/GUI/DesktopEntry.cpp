#include "DesktopEntry.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>

namespace
{
QString dataPath(const QString& relativePath)
{
  return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + '/' + relativePath;
}

QString escapeString(QString value)
{
  return value.replace('\\', "\\\\");
}

QString quoteExecArgument(QString argument)
{
  for (const QChar c : {'\\', '"', '`', '$'})
    argument.replace(c, QString('\\') + c);
  argument.replace('%', "%%");
  return '"' + argument + '"';
}

QString writeFile(const QString& path, const QByteArray& contents)
{
  const QString directory{QFileInfo(path).absolutePath()};
  if (!QDir().mkpath(directory))
    return QCoreApplication::translate("DesktopEntry", "Could not create directory %1")
        .arg(directory);

  QSaveFile file(path);
  if (!file.open(QIODevice::WriteOnly) || file.write(contents) != contents.size() || !file.commit())
    return QCoreApplication::translate("DesktopEntry", "Could not write %1: %2")
        .arg(path, file.errorString());
  return {};
}
}  // namespace

namespace DesktopEntry
{
QString filePath()
{
  return dataPath(QString("applications/%1.desktop").arg(APP_ID));
}

QString create(const QString& executable)
{
  QFile logo(":/logo.svg");
  if (!logo.open(QIODevice::ReadOnly))
    return logo.errorString();

  const QString iconPath{dataPath(QString("icons/hicolor/scalable/apps/%1.svg").arg(APP_ID))};
  const QString error{writeFile(iconPath, logo.readAll())};
  if (!error.isEmpty())
    return error;

  const QStringList lines{
      "[Desktop Entry]",
      "Version=1.0",
      "Type=Application",
      "Name=Dolphin Memory Engine",
      "GenericName=Dolphin Emulator Memory Editor",
      "Comment=Search, track, and edit the emulated memory of the Dolphin Emulator",
      "Icon=" + escapeString(iconPath),
      "Exec=" + escapeString(quoteExecArgument(executable)),
      "Categories=Game;Utility;",
      "Terminal=false",
      "StartupWMClass=" + QCoreApplication::applicationName(),
      "StartupNotify=true",
  };
  return writeFile(filePath(), (lines.join('\n') + '\n').toUtf8());
}
}  // namespace DesktopEntry
