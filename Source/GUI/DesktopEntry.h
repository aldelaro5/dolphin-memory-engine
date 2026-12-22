#pragma once

#include <QString>

namespace DesktopEntry
{
// must match desktop file's name or we get multi-icons on KDE
inline constexpr char APP_ID[]{"io.github.aldelaro5.dolphin-memory-engine"};

QString filePath();
QString create(const QString& executable);
}  // namespace DesktopEntry
