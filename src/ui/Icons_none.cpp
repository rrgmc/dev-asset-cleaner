// Every platform but macOS: the tray shows the app icon, and the toolbar and menu icons come
// from the theme.

#include "Icons.h"

namespace Icons {

QIcon trayIcon()
{
    return appIcon();
}

QIcon toolIcon(QIcon::ThemeIcon icon)
{
    return QIcon::fromTheme(icon);
}

} // namespace Icons
