#pragma once

#include "model/Alert.h"

#include <QColor>
#include <QWidget>

#include <optional>

// Shows in large text how much cleaning would free: in every folder, in coral; in the folders
// that count in the warnings when that differs, in the clean warning level's colour; and in the
// selected groups when they are not all of them, in the text colour. The size of the folders that
// are only watched comes last, as cleaning frees nothing there. It sits in the toolbar, right of
// the buttons. Where that is too narrow, the last columns are left out; the tooltip has them all.
class UsagePanel : public QWidget
{
    Q_OBJECT

public:
    explicit UsagePanel(QWidget *parent = nullptr);

    // `selectionBytes` is shown only when `showSelection` is set, `warningBytes` only when it
    // differs from `allBytes`. `warningLevel` is the clean warning's level, which colours it.
    // `watchedBytes` is the size of the Watch folders, if there are any.
    void setUsage(qint64 allBytes, qint64 selectionBytes, bool showSelection,
                  qint64 warningBytes, Severity warningLevel,
                  std::optional<qint64> watchedBytes);
    // The colour of a column's size, for tests.
    QColor sizeColor(const QString &caption) const;
    // The captions of the columns, for tests: all of them, and those there is room for.
    QStringList captions() const;
    QStringList shownCaptions() const;

    QSize sizeHint() const override;
    // Room for the first column.
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    struct Column {
        QString caption;
        qint64 bytes = 0;
        QColor color;  // of the size; invalid for the text colour
        QString unit;  // what follows the size, such as "to clean"
    };
    QColor sizeColor(const Column &column) const;
    QList<Column> columns() const;
    // The first ones, as many as there is room for, and at least one.
    QList<Column> shownColumns() const;
    int columnWidth(const Column &column) const;
    int widthOf(const QList<Column> &columns) const;
    static QStringList captionsOf(const QList<Column> &columns);
    QFont bigFont() const;
    QFont smallFont() const;

    qint64 m_all = 0;
    qint64 m_selection = 0;
    bool m_showSelection = false;
    qint64 m_warning = 0;
    Severity m_warningLevel = Severity::None;
    std::optional<qint64> m_watched;
};
