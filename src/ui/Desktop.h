#pragma once

#include <functional>

class QStatusBar;
class QWidget;

// Where the main window and its dialogs show: virtual desktops and the taskbar on Windows,
// Spaces, the Dock and modal dialogs on macOS. Desktop_win.cpp, Desktop_mac.cpp and
// Desktop_none.cpp implement it; the last does nothing.
namespace Desktop {

// Call once, after the QApplication exists. On macOS `reopened` runs when the user opens the
// app again while it runs (a click on its Dock icon), and modal dialogs stay above their owner
// window (MacApp::attachModalDialogs). On Windows dialogs stay on their owner's virtual desktop
// (WinDesktop::keepDialogsWithOwner) and open on the screen that holds it (DialogScreens).
void setUpApplication(std::function<void()> reopened);

// Gives the status bar the platform's look where Qt's style gets it wrong (macOS).
void styleStatusBar(QStatusBar *bar);

// Brings `window`, and so the dialogs it owns, to the virtual desktop (Windows) or Space
// (macOS, from the next activation on) that the user is looking at.
void moveToCurrentDesktop(QWidget *window);

// Whether the window in the foreground is the taskbar or the notification area's overflow
// panel (Windows; false elsewhere).
bool foregroundIsTaskbar();

// Whether `window` is in front, for a click on the tray icon that toggles it. On Windows Qt's
// activation state can lag behind, and clicking the tray icon activates the taskbar first, so
// the window also counts when `lostToTaskbar` says it just lost activation to the taskbar.
bool isInFront(QWidget *window, bool lostToTaskbar);

} // namespace Desktop
