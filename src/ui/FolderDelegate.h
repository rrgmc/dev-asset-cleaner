#pragma once

#include <QRect>
#include <QStyledItemDelegate>

// Paints a folder row: the name, its types and its path on the left; what cleaning would free
// and what an app leaves to the user on the right; then a Clean button. A folder that does not count in the
// warnings gets a tag after its name, and so does an app, whose path is not what cleaning deletes.
// The tag of the warnings is a switch (CleanableListView::warningsTagClicked): a row that counts in
// them shows it only under the mouse.
class FolderDelegate : public QStyledItemDelegate
{
    Q_OBJECT

public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override;
    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override;

    bool helpEvent(QHelpEvent *event, QAbstractItemView *view, const QStyleOptionViewItem &option,
                   const QModelIndex &index) override;

    // The Clean button of a row occupying `rect`, in the same coordinates.
    static QRect buttonRect(const QRect &rect, const QFontMetrics &fm);
    static QString buttonLabel();
    // The tag of the warnings in a row occupying `rect`, shown or not. Empty when the model has no
    // such setting (FolderModel::OutOfWarningsRole) or the row is too narrow for it.
    static QRect warningsTagRect(const QRect &rect, const QFont &font, const QModelIndex &index);
    // The two lines on the right of a row: what cleaning frees, or the size of a folder that is only
    // watched, and the folder's state. The space that an app leaves to the user (ChoiceBytesRole) is
    // always in the second, while the state is empty, so that it never looks like space to clean.
    static QString headline(const QModelIndex &index);
    static QString secondLine(const QModelIndex &index);
    // The tag of an app (FolderModel::AppRole).
    static QString appLabel();
    // The tag of a folder that does not count in the warnings, and of one that does.
    static QString outOfWarningsLabel();
    static QString inWarningsLabel();
};
