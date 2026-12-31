#include "CleanableListView.h"

#include "FolderDelegate.h"
#include "FolderModel.h"
#include "Spinner.h"

#include <QCoreApplication>
#include <QHoverEvent>
#include <QMouseEvent>

#include <utility>

CleanableListView::CleanableListView(QAbstractItemModel *model, QWidget *parent)
    : QListView(parent)
{
    setModel(model);
    setItemDelegate(new FolderDelegate(this));
    setMouseTracking(true);
    setUniformItemSizes(true);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setEditTriggers(QAbstractItemView::NoEditTriggers);

    m_spinnerTimer.setInterval(Spinner::FrameMs);
    connect(&m_spinnerTimer, &QTimer::timeout, this, [this] {
        for (int row = 0; row < this->model()->rowCount(); ++row) {
            const QModelIndex index = this->model()->index(row, 0);
            if (index.data(FolderModel::BusyRole).toBool())
                viewport()->update(visualRect(index));
        }
    });
    connect(model, &QAbstractItemModel::dataChanged, this, &CleanableListView::updateSpinner);
    connect(model, &QAbstractItemModel::modelReset, this, &CleanableListView::updateSpinner);
    connect(model, &QAbstractItemModel::rowsInserted, this, &CleanableListView::updateSpinner);
    connect(model, &QAbstractItemModel::rowsRemoved, this, &CleanableListView::updateSpinner);
    updateSpinner();
}

void CleanableListView::updateSpinner()
{
    bool busy = false;
    for (int row = 0; row < model()->rowCount() && !busy; ++row)
        busy = model()->index(row, 0).data(FolderModel::BusyRole).toBool();
    if (busy && !m_spinnerTimer.isActive())
        m_spinnerTimer.start();
    else if (!busy)
        m_spinnerTimer.stop();
}

QModelIndex CleanableListView::buttonAt(const QPoint &pos) const
{
    const QModelIndex index = indexAt(pos);
    if (!index.isValid() || !index.data(FolderModel::CanCleanRole).toBool())
        return {};
    return FolderDelegate::buttonRect(visualRect(index), fontMetrics()).contains(pos)
               ? index
               : QModelIndex();
}

QModelIndex CleanableListView::warningsTagAt(const QPoint &pos) const
{
    const QModelIndex index = indexAt(pos);
    return index.isValid()
                   && FolderDelegate::warningsTagRect(visualRect(index), font(), index).contains(pos)
               ? index
               : QModelIndex();
}

void CleanableListView::mouseMoveEvent(QMouseEvent *event)
{
    const QPoint pos = event->position().toPoint();
    const QModelIndex index = indexAt(pos);
    if (index != m_hoverIndex) {
        if (m_hoverIndex.isValid())
            viewport()->update(visualRect(m_hoverIndex));
        m_hoverIndex = index;
    }
    if (index.isValid())
        viewport()->update(visualRect(index));
    viewport()->setCursor(buttonAt(pos).isValid() || warningsTagAt(pos).isValid()
                              ? Qt::PointingHandCursor
                              : Qt::ArrowCursor);
    QListView::mouseMoveEvent(event);
}

void CleanableListView::mousePressEvent(QMouseEvent *event)
{
    m_pressedTag = event->button() == Qt::LeftButton ? warningsTagAt(event->position().toPoint())
                                                     : QModelIndex();
    QListView::mousePressEvent(event);
}

void CleanableListView::mouseReleaseEvent(QMouseEvent *event)
{
    const QPoint pos = event->position().toPoint();
    const bool left = event->button() == Qt::LeftButton;
    const QPersistentModelIndex button = left ? buttonAt(pos) : QModelIndex();
    // The click has to start on the tag, too: it changes a setting at once.
    const QPersistentModelIndex pressed = std::exchange(m_pressedTag, QPersistentModelIndex());
    const QPersistentModelIndex tag =
        left && pressed.isValid() && warningsTagAt(pos) == pressed ? pressed
                                                                   : QPersistentModelIndex();
    const QPointF global = event->globalPosition();
    QListView::mouseReleaseEvent(event);
    if (button.isValid()) {
        buttonClicked(button);
    } else if (tag.isValid()) {
        warningsTagClicked(tag);
        // The change resets the model, and the view forgets which row the mouse is over until it
        // moves. Tell it again, so that the tag stays and shows its new state.
        QHoverEvent hover(QEvent::HoverMove, pos, global, pos);
        QCoreApplication::sendEvent(viewport(), &hover);
    }
}

void CleanableListView::mouseDoubleClickEvent(QMouseEvent *event)
{
    const QPoint pos = event->position().toPoint();
    const QModelIndex index = indexAt(pos);
    // A double click on the tag of the warnings is two clicks on it.
    m_pressedTag = event->button() == Qt::LeftButton ? warningsTagAt(pos) : QModelIndex();
    if (m_pressedTag.isValid())
        return;
    // A double click on the button is two clicks on it, not an activation. A folder that is only
    // watched has no button there.
    if (index.isValid() && event->button() == Qt::LeftButton
        && (index.data(FolderModel::WatchedBytesRole).isValid()
            || !FolderDelegate::buttonRect(visualRect(index), fontMetrics()).contains(pos))) {
        rowDoubleClicked(index);
        return;
    }
    QListView::mouseDoubleClickEvent(event);
}
