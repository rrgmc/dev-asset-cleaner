// Every platform but Windows and macOS: nothing to do.

#include "Desktop.h"

#include <QWidget>

namespace Desktop {

void setUpApplication(std::function<void()> reopened)
{
    Q_UNUSED(reopened);
}

void styleStatusBar(QStatusBar *bar)
{
    Q_UNUSED(bar);
}

void moveToCurrentDesktop(QWidget *window)
{
    Q_UNUSED(window);
}

bool foregroundIsTaskbar()
{
    return false;
}

bool isInFront(QWidget *window, bool lostToTaskbar)
{
    Q_UNUSED(lostToTaskbar);
    return window->isActiveWindow();
}

} // namespace Desktop
