#include "FolderDelegate.h"

#include "FolderModel.h"
#include "Format.h"
#include "Spinner.h"

#include <QAbstractItemView>
#include <QCursor>
#include <QHelpEvent>
#include <QPainter>
#include <QPainterPath>
#include <QToolTip>

namespace {
constexpr int Margin = 8;
constexpr int VPadding = 6;
constexpr int LineGap = 2;
constexpr int ButtonHPadding = 10;
constexpr int ButtonVPadding = 3;
constexpr int ButtonRadius = 4;
constexpr int SizeColumnWidthChars = 18;
constexpr int TagHPadding = 6;

QColor blend(const QColor &a, const QColor &b, qreal t)
{
    return QColor::fromRgbF(a.redF() * (1 - t) + b.redF() * t, a.greenF() * (1 - t) + b.greenF() * t,
                            a.blueF() * (1 - t) + b.blueF() * t);
}

const QColor WarningColor(0xD9, 0x48, 0x0F);

QFont boldFontOf(QFont font)
{
    font.setBold(true);
    return font;
}

QFont tagFontOf(QFont font)
{
    font.setPointSizeF(font.pointSizeF() * 0.85);
    return font;
}

// Where the parts of a row's first line go, left of the size column.
struct NameLine
{
    int textLeft = 0;
    int textWidth = 0;
    int sizeLeft = 0;
    int sizeRight = 0;
    QString name;        // shortened to fit
    QRect appTag;        // empty without one
    QRect warningsTag;   // empty without one; also set when the row does not show it
};

QString warningsLabel(const QModelIndex &index)
{
    return index.data(FolderModel::OutOfWarningsRole).toBool()
               ? FolderDelegate::outOfWarningsLabel()
               : FolderDelegate::inWarningsLabel();
}

NameLine nameLine(const QRect &rect, const QFont &font, const QModelIndex &index)
{
    const QFontMetrics fm(font);
    const QFontMetrics boldFm(boldFontOf(font));
    const QFontMetrics tagFm(tagFontOf(font));
    NameLine line;
    line.sizeRight = FolderDelegate::buttonRect(rect, fm).left() - Margin;
    line.sizeLeft = line.sizeRight - fm.averageCharWidth() * SizeColumnWidthChars;
    line.textLeft = rect.left() + Margin;
    line.textWidth = qMax(0, line.sizeLeft - Margin - line.textLeft);
    line.name = boldFm.elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideRight,
                                  line.textWidth);
    int left = line.textLeft + boldFm.horizontalAdvance(line.name) + fm.averageCharWidth();
    const auto place = [&](const QString &label) {
        const int width = tagFm.horizontalAdvance(label) + 2 * TagHPadding;
        const int height = tagFm.height() + 2;
        if (left + width > line.textLeft + line.textWidth)
            return QRect();
        const QRect tag(left, rect.top() + VPadding + (boldFm.height() - height) / 2, width, height);
        left += width + fm.averageCharWidth();
        return tag;
    };
    if (index.data(FolderModel::AppRole).toBool())
        line.appTag = place(FolderDelegate::appLabel());
    if (index.data(FolderModel::OutOfWarningsRole).isValid())
        line.warningsTag = place(warningsLabel(index));
    return line;
}

// Whether the mouse is at `rect` in the view that paints `option`.
bool isUnderMouse(const QStyleOptionViewItem &option, const QRect &rect)
{
    if (!(option.state & QStyle::State_MouseOver) || !option.widget)
        return false;
    const auto *view = qobject_cast<const QAbstractItemView *>(option.widget);
    const QWidget *viewport = view ? view->viewport() : option.widget;
    return rect.contains(viewport->mapFromGlobal(QCursor::pos()));
}
} // namespace

QString FolderDelegate::buttonLabel()
{
    return tr("Clean");
}

QString FolderDelegate::appLabel()
{
    return tr("app");
}

QString FolderDelegate::outOfWarningsLabel()
{
    return tr("not in warnings");
}

QString FolderDelegate::inWarningsLabel()
{
    return tr("in warnings");
}

QRect FolderDelegate::warningsTagRect(const QRect &rect, const QFont &font,
                                      const QModelIndex &index)
{
    return nameLine(rect, font, index).warningsTag;
}

bool FolderDelegate::helpEvent(QHelpEvent *event, QAbstractItemView *view,
                               const QStyleOptionViewItem &option, const QModelIndex &index)
{
    if (event->type() == QEvent::ToolTip && index.isValid()
        && warningsTagRect(option.rect, option.font, index).contains(event->pos())) {
        QToolTip::showText(event->globalPos(),
                           index.data(FolderModel::OutOfWarningsRole).toBool()
                               ? tr("Click to include this folder in the warnings")
                               : tr("Click to leave this folder out of the warnings"),
                           view);
        return true;
    }
    return QStyledItemDelegate::helpEvent(event, view, option, index);
}

QString FolderDelegate::headline(const QModelIndex &index)
{
    if (!index.data(FolderModel::ScannedRole).toBool())
        return {};
    if (const QVariant watched = index.data(FolderModel::WatchedBytesRole); watched.isValid())
        return tr("%1 used").arg(Format::bytes(watched.toLongLong()));
    if (const qint64 cleanable = index.data(FolderModel::CleanableRole).toLongLong(); cleanable > 0)
        return tr("%1 to clean").arg(Format::bytes(cleanable));
    return tr("Nothing to clean");
}

QString FolderDelegate::secondLine(const QModelIndex &index)
{
    const QString status = index.data(FolderModel::StatusRole).toString();
    const qint64 choice = index.data(FolderModel::ChoiceBytesRole).toLongLong();
    if (!status.isEmpty() || choice <= 0)
        return status;
    return tr("%1 to choose").arg(Format::bytes(choice));
}

QRect FolderDelegate::buttonRect(const QRect &rect, const QFontMetrics &fm)
{
    const int width = fm.horizontalAdvance(buttonLabel()) + 2 * ButtonHPadding;
    const int height = fm.height() + 2 * ButtonVPadding;
    return QRect(rect.right() - Margin - width + 1, rect.top() + (rect.height() - height) / 2,
                 width, height);
}

QSize FolderDelegate::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &) const
{
    const QFontMetrics fm(option.font);
    return QSize(300, 2 * fm.height() + LineGap + 2 * VPadding);
}

void FolderDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option,
                           const QModelIndex &index) const
{
    QStyleOptionViewItem opt = option;
    initStyleOption(&opt, index);

    // The row paints its own selection, as in favdir: a light tint of the accent colour that
    // keeps the normal text colour readable in every style.
    const bool selected = opt.state & QStyle::State_Selected;
    const bool hoveredRow = opt.state & QStyle::State_MouseOver;
    const QPalette::ColorGroup group = opt.state & QStyle::State_Active ? QPalette::Active
                                                                          : QPalette::Inactive;
    const QColor base = opt.palette.color(group, QPalette::Base);
    const QColor accent = opt.palette.color(QPalette::Active, QPalette::Highlight);
    const QColor textColor = opt.palette.color(group, QPalette::Text);
    QColor background = base;
    if (selected)
        background = blend(base, accent, group == QPalette::Active ? 0.22 : 0.12);
    else if (hoveredRow)
        background = blend(base, accent, 0.07);

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    if (selected || hoveredRow) {
        const QRectF r = QRectF(opt.rect).adjusted(1.5, 1.5, -1.5, -1.5);
        QPainterPath path;
        path.addRoundedRect(r, 4, 4);
        painter->fillPath(path, background);
        if (selected) {
            painter->setPen(QPen(accent, 1.5));
            painter->drawPath(path);
        }
    }

    const QFontMetrics fm(opt.font);
    const QFont boldFont = boldFontOf(opt.font);
    const QFontMetrics boldFm(boldFont);
    const QColor dim = blend(textColor, background, 0.4);

    const QRect button = buttonRect(opt.rect, fm);
    const NameLine line = nameLine(opt.rect, opt.font, index);
    const int sizeRight = line.sizeRight;
    const int sizeLeft = line.sizeLeft;
    const int sizeWidth = sizeRight - sizeLeft;
    const int textLeft = line.textLeft;
    const int textWidth = line.textWidth;
    const int line1 = opt.rect.top() + VPadding;
    const int line2 = line1 + boldFm.height() + LineGap;

    // Name, then the types in the remaining space.
    painter->setFont(boldFont);
    painter->setPen(textColor);
    painter->drawText(QRect(textLeft, line1, textWidth, boldFm.height()),
                      Qt::AlignLeft | Qt::AlignVCenter, line.name);
    int typesLeft =
        textLeft + boldFm.horizontalAdvance(line.name) + fm.averageCharWidth() * 2;
    // Tags after the name: a filled one for what the row is, an outlined one for a setting.
    // The setting fills under the mouse, as it can be clicked.
    const auto drawTag = [&](const QRect &rect, const QString &tag, bool filled, bool outlined) {
        if (rect.isEmpty())
            return;
        const QRectF tagRect = QRectF(rect).adjusted(0.5, 0.5, -0.5, -0.5);
        painter->setPen(outlined ? QPen(blend(dim, background, 0.3)) : QPen(Qt::NoPen));
        painter->setBrush(filled ? QBrush(blend(background, accent, 0.25)) : QBrush(Qt::NoBrush));
        painter->drawRoundedRect(tagRect, rect.height() / 2.0, rect.height() / 2.0);
        painter->setBrush(Qt::NoBrush);
        painter->setFont(tagFontOf(opt.font));
        painter->setPen(filled ? textColor : dim);
        painter->drawText(tagRect, Qt::AlignCenter, tag);
        typesLeft = rect.right() + 1 + fm.averageCharWidth() * 2;
    };
    drawTag(line.appTag, appLabel(), true, false);
    if (hoveredRow || index.data(FolderModel::OutOfWarningsRole).toBool())
        drawTag(line.warningsTag, warningsLabel(index), isUnderMouse(opt, line.warningsTag), true);
    const int typesWidth = textLeft + textWidth - typesLeft;
    if (typesWidth > fm.averageCharWidth() * 4) {
        painter->setFont(opt.font);
        painter->setPen(dim);
        painter->drawText(QRect(typesLeft, line1, typesWidth, boldFm.height()),
                          Qt::AlignLeft | Qt::AlignVCenter,
                          fm.elidedText(index.data(FolderModel::TypesRole).toString(),
                                        Qt::ElideRight, typesWidth));
    }

    painter->setFont(opt.font);
    painter->setPen(dim);
    painter->drawText(QRect(textLeft, line2, textWidth, fm.height()),
                      Qt::AlignLeft | Qt::AlignVCenter,
                      fm.elidedText(index.data(FolderModel::PathRole).toString(), Qt::ElideMiddle,
                                    textWidth));

    // Size column.
    const bool warning = index.data(FolderModel::WarningRole).toBool();
    const bool watched = index.data(FolderModel::WatchedBytesRole).isValid();
    // Bold only for a size, so that the rows with something to clean stand out.
    const bool hasSize = watched || index.data(FolderModel::CleanableRole).toLongLong() > 0;
    painter->setFont(hasSize ? boldFont : opt.font);
    painter->setPen(warning ? WarningColor : hasSize ? textColor : dim);
    painter->drawText(QRect(sizeLeft, line1, sizeWidth, boldFm.height()),
                      Qt::AlignRight | Qt::AlignVCenter,
                      QFontMetrics(painter->font())
                          .elidedText(headline(index), Qt::ElideRight, sizeWidth));
    painter->setFont(opt.font);
    const bool hasState = !index.data(FolderModel::StatusRole).toString().isEmpty();
    painter->setPen(warning ? WarningColor : hasState ? dim : textColor);
    const QString status = fm.elidedText(secondLine(index), Qt::ElideRight, sizeWidth);
    painter->drawText(QRect(sizeLeft, line2, sizeWidth, fm.height()),
                      Qt::AlignRight | Qt::AlignVCenter, status);
    // A spinner left of "Scanning…" or "Cleaning…".
    if (index.data(FolderModel::BusyRole).toBool()) {
        const int side = fm.ascent();
        const int right = sizeRight - fm.horizontalAdvance(status) - fm.averageCharWidth();
        Spinner::paint(painter,
                       QRectF(right - side, line2 + (fm.height() - side) / 2.0, side, side), dim);
    }

    // The Clean button. A folder that is only watched has none; its place stays empty.
    if (watched) {
        painter->restore();
        return;
    }
    const bool enabled = index.data(FolderModel::CanCleanRole).toBool();
    const bool hovered = enabled && isUnderMouse(opt, button);
    const QPalette::ColorGroup buttonGroup = enabled ? group : QPalette::Disabled;
    const QColor fill = opt.palette.color(buttonGroup, QPalette::Button);
    const QColor buttonText = opt.palette.color(buttonGroup, QPalette::ButtonText);
    QPainterPath path;
    path.addRoundedRect(QRectF(button).adjusted(0.5, 0.5, -0.5, -0.5), ButtonRadius, ButtonRadius);
    painter->fillPath(path, hovered ? blend(fill, accent, 0.35) : fill);
    painter->setPen(blend(buttonText, fill, enabled ? 0.7 : 0.85));
    painter->drawPath(path);
    painter->setPen(enabled ? buttonText : blend(buttonText, fill, 0.5));
    painter->drawText(button, Qt::AlignCenter, buttonLabel());

    painter->restore();
}
