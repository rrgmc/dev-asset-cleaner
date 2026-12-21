// Windows: virtual desktops and the taskbar.

#include "Desktop.h"
#include "DialogScreens.h"
#include "WinDesktop.h"

#include <QWidget>

#include <windows.h>

namespace {

// Whether `window` belongs to the taskbar or the notification area's overflow panel.
bool isTaskbar(HWND window)
{
    if (!window)
        return false;
    wchar_t name[64] = {};
    if (!GetClassNameW(GetAncestor(window, GA_ROOT), name, 64))
        return false;
    const QString className = QString::fromWCharArray(name);
    return className == QLatin1String("Shell_TrayWnd")
        || className == QLatin1String("Shell_SecondaryTrayWnd")
        || className == QLatin1String("NotifyIconOverflowWindow")
        || className == QLatin1String("TopLevelWindowForOverflowXamlIsland");
}

} // namespace

namespace Desktop {

void setUpApplication(std::function<void()> reopened)
{
    Q_UNUSED(reopened);
    WinDesktop::keepDialogsWithOwner();
    DialogScreens::install();
}

void styleStatusBar(QStatusBar *bar)
{
    Q_UNUSED(bar);
}

void moveToCurrentDesktop(QWidget *window)
{
    WinDesktop::moveToCurrentDesktop(window);
}

bool foregroundIsTaskbar()
{
    return isTaskbar(GetForegroundWindow());
}

bool isInFront(QWidget *window, bool lostToTaskbar)
{
    // Qt's activation state can lag behind when another application took the foreground.
    // Clicking the tray icon activates the taskbar before the click arrives, so the window also
    // counts as in front when it lost activation to the taskbar.
    const HWND foreground = GetForegroundWindow();
    const bool viaTaskbar = isTaskbar(foreground) && lostToTaskbar;
    // A window on another virtual desktop is never in front: the click brings it here.
    return (foreground == reinterpret_cast<HWND>(window->winId()) || viaTaskbar)
        && WinDesktop::isOnCurrentDesktop(window);
}

} // namespace Desktop
