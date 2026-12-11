// macOS: Spaces, the Dock and modal dialogs (MacApp), and the status bar's look.

#include "Desktop.h"
#include "MacApp.h"

#include <QPainter>
#include <QProxyStyle>
#include <QStatusBar>
#include <QStyleOption>
#include <QWidget>

namespace {

// Qt's macOS style fills the status bar with the palette's window colour, which on macOS 27 is
// white, while the rest of the window shows AppKit's grey window background through Qt's
// transparent view. This style leaves the background unpainted, so the status bar shows the
// same grey, and draws only a thin separator line at the top.
class StatusBarStyle : public QProxyStyle
{
public:
    void drawPrimitive(PrimitiveElement element, const QStyleOption *option, QPainter *painter,
                       const QWidget *widget) const override
    {
        if (element != PE_PanelStatusBar) {
            QProxyStyle::drawPrimitive(element, option, painter, widget);
            return;
        }
        const QRect rect = option->rect;
        QColor line = option->palette.color(QPalette::WindowText);
        line.setAlphaF(0.15f);
        painter->fillRect(QRect(rect.left(), rect.top(), rect.width(), 1), line);
    }
};

} // namespace

namespace Desktop {

void setUpApplication(std::function<void()> reopened)
{
    MacApp::whenReopened(std::move(reopened));
    MacApp::attachModalDialogs();
}

void styleStatusBar(QStatusBar *bar)
{
    auto *style = new StatusBarStyle;
    style->setParent(bar);
    bar->setStyle(style);
}

void moveToCurrentDesktop(QWidget *window)
{
    MacApp::moveToActiveSpace(window);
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
