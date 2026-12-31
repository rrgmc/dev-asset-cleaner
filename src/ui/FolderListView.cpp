#include "FolderListView.h"

#include "FolderModel.h"
#include "GroupListView.h"

#include <QContextMenuEvent>
#include <QCursor>
#include <QDrag>
#include <QFileInfo>
#include <QKeyEvent>
#include <QMimeData>
#include <QPainter>

FolderListView::FolderListView(FolderModel *model, QWidget *parent)
    : CleanableListView(model, parent)
    , m_model(model)
{
    setSelectionMode(QAbstractItemView::SingleSelection);
    setAcceptDrops(true);
    setDropIndicatorShown(false);
    setDragEnabled(true);

    // A reset (any change to the store) drops the current row; put it back.
    connect(model, &QAbstractItemModel::modelAboutToBeReset, this,
            [this] { m_keptId = currentId(); });
    connect(model, &QAbstractItemModel::modelReset, this, [this] {
        if (!m_keptId.isNull())
            selectId(m_keptId);
    });
}

void FolderListView::startDrag(Qt::DropActions)
{
    // The group list and this list take these drops and move the folder in the store: the
    // model's rows must not be removed by a Move drop, as QAbstractItemView would do.
    const QModelIndex index = currentIndex();
    if (!index.isValid())
        return;
    auto *mime = new QMimeData;
    mime->setData(GroupListView::folderMimeType(),
                  m_model->idAt(index.row()).toString(QUuid::WithoutBraces).toLatin1());
    auto *drag = new QDrag(this);
    drag->setMimeData(mime);
    const QRect rect = visualRect(index);
    drag->setPixmap(viewport()->grab(rect));
    drag->setHotSpot(viewport()->mapFromGlobal(QCursor::pos()) - rect.topLeft());
    drag->exec(Qt::MoveAction);
}

QUuid FolderListView::currentId() const
{
    return m_model->idAt(currentIndex().row());
}

bool FolderListView::selectId(const QUuid &id)
{
    const int row = m_model->rowOf(id);
    if (row < 0)
        return false;
    setCurrentIndex(m_model->index(row));
    return true;
}

void FolderListView::focusFirst()
{
    if (!currentIndex().isValid() && m_model->rowCount() > 0)
        setCurrentIndex(m_model->index(0));
    setFocus(Qt::OtherFocusReason);
}

void FolderListView::keyPressEvent(QKeyEvent *event)
{
    const Qt::KeyboardModifiers mods = event->modifiers() & ~Qt::KeypadModifier;
    if (mods == Qt::NoModifier
        && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)) {
        if (currentIndex().isValid())
            emit editRequested(currentId());
        return;
    }
    QListView::keyPressEvent(event);
}

void FolderListView::keyboardSearch(const QString &search)
{
    emit typed(search);
}

void FolderListView::buttonClicked(const QModelIndex &index)
{
    emit cleanRequested(m_model->idAt(index.row()));
}

void FolderListView::warningsTagClicked(const QModelIndex &index)
{
    emit inWarningsRequested(m_model->idAt(index.row()),
                             index.data(FolderModel::OutOfWarningsRole).toBool());
}

void FolderListView::rowDoubleClicked(const QModelIndex &index)
{
    emit detailsRequested(m_model->idAt(index.row()));
}

void FolderListView::contextMenuEvent(QContextMenuEvent *event)
{
    const QModelIndex index =
        event->reason() == QContextMenuEvent::Mouse ? indexAt(event->pos()) : currentIndex();
    if (!index.isValid())
        return;
    setCurrentIndex(index);
    const QPoint global = event->reason() == QContextMenuEvent::Mouse
                              ? event->globalPos()
                              : viewport()->mapToGlobal(visualRect(index).bottomLeft());
    emit folderContextMenu(m_model->idAt(index.row()), global);
}

namespace {
QStringList localFolders(const QMimeData *mime)
{
    QStringList paths;
    if (!mime || !mime->hasUrls())
        return paths;
    for (const QUrl &url : mime->urls()) {
        if (url.isLocalFile() && QFileInfo(url.toLocalFile()).isDir())
            paths.append(url.toLocalFile());
    }
    return paths;
}
} // namespace

QUuid FolderListView::reorderedFolder(const QDropEvent *event) const
{
    if (event->source() != this || m_model->sortOrder() != SortOrder::Manual
        || !event->mimeData()->hasFormat(GroupListView::folderMimeType()))
        return {};
    return QUuid::fromString(
        QString::fromLatin1(event->mimeData()->data(GroupListView::folderMimeType())));
}

ReorderDrop::Target FolderListView::reorderTarget(const QDropEvent *event) const
{
    const QUuid id = reorderedFolder(event);
    if (id.isNull())
        return {};
    const ReorderDrop::Target target =
        ReorderDrop::targetAt(this, event->position().toPoint(), m_model->rowCount());
    if (!target.isValid() || m_model->groupIdAt(target.row) != m_model->groupIdAt(m_model->rowOf(id)))
        return {};
    return target;
}

void FolderListView::setReorderTarget(const ReorderDrop::Target &target)
{
    if (target == m_reorderTarget)
        return;
    m_reorderTarget = target;
    viewport()->update();
}

void FolderListView::dragEnterEvent(QDragEnterEvent *event)
{
    if (!localFolders(event->mimeData()).isEmpty() || !reorderedFolder(event).isNull())
        event->acceptProposedAction();
    else
        event->ignore();
}

void FolderListView::dragMoveEvent(QDragMoveEvent *event)
{
    if (!localFolders(event->mimeData()).isEmpty()) {
        setReorderTarget({});
        event->acceptProposedAction();
        return;
    }
    const ReorderDrop::Target target = reorderTarget(event);
    setReorderTarget(target);
    if (target.isValid())
        event->acceptProposedAction();
    else
        event->ignore();
}

void FolderListView::dragLeaveEvent(QDragLeaveEvent *event)
{
    setReorderTarget({});
    CleanableListView::dragLeaveEvent(event);
}

void FolderListView::dropEvent(QDropEvent *event)
{
    setReorderTarget({});
    const ReorderDrop::Target target = reorderTarget(event);
    if (target.isValid()) {
        event->acceptProposedAction();
        emit folderMoveRequested(reorderedFolder(event), m_model->idAt(target.row), target.after);
        return;
    }
    const QStringList paths = localFolders(event->mimeData());
    if (paths.isEmpty()) {
        event->ignore();
        return;
    }
    event->acceptProposedAction();
    emit filesDropped(paths);
}

void FolderListView::paintEvent(QPaintEvent *event)
{
    QListView::paintEvent(event);
    QPainter painter(viewport());
    ReorderDrop::paint(painter, this, m_reorderTarget);
    if (m_model->rowCount() > 0)
        return;
    QColor color = palette().color(QPalette::Text);
    color.setAlphaF(0.45);
    painter.setPen(color);
    const QString text = m_model->groups().isEmpty()
                             ? tr("Add a group with Group > New group")
                             : !m_model->filter().isEmpty()
                                   ? tr("No matches")
                                   : tr("Add a folder with the + button, or drop folders here");
    painter.drawText(viewport()->rect(), Qt::AlignCenter | Qt::TextWordWrap, text);
}

void FolderListView::currentChanged(const QModelIndex &current, const QModelIndex &previous)
{
    QListView::currentChanged(current, previous);
    if (current.isValid())
        selectionModel()->select(current, QItemSelectionModel::ClearAndSelect);
    emit currentFolderChanged(m_model->idAt(current.row()));
}
