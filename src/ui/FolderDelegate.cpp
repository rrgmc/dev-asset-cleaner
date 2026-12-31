#include "FolderDelegate.h"

#include "FolderModel.h"
#include "Format.h"
#include "Spinner.h"

#include <QAbstractItemView>
#include <QCursor>
#include <QPainter>
#include <QPainterPath>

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
    QFont boldFont = opt.font;
    boldFont.setBold(true);
    const QFontMetrics boldFm(boldFont);
    const QColor dim = blend(textColor, background, 0.4);

    const QRect button = buttonRect(opt.rect, fm);
    const int sizeWidth = fm.averageCharWidth() * SizeColumnWidthChars;
    const int sizeRight = button.left() - Margin;
    const int sizeLeft = sizeRight - sizeWidth;
    const int textLeft = opt.rect.left() + Margin;
    const int textWidth = qMax(0, sizeLeft - Margin - textLeft);
    const int line1 = opt.rect.top() + VPadding;
    const int line2 = line1 + boldFm.height() + LineGap;

    // Name, then the types in the remaining space.
    const QString name = boldFm.elidedText(opt.text, Qt::ElideRight, textWidth);
    painter->setFont(boldFont);
    painter->setPen(textColor);
    painter->drawText(QRect(textLeft, line1, textWidth, boldFm.height()),
                      Qt::AlignLeft | Qt::AlignVCenter, name);
    const int nameWidth = boldFm.horizontalAdvance(name);
    int typesLeft = textLeft + nameWidth + fm.averageCharWidth() * 2;
    int tagLeft = textLeft + nameWidth + fm.averageCharWidth();
    // Tags after the name: a filled one for what the row is, an outlined one for a setting.
    const auto drawTag = [&](const QString &tag, bool filled) {
        QFont tagFont = opt.font;
        tagFont.setPointSizeF(tagFont.pointSizeF() * 0.85);
        const QFontMetrics tagFm(tagFont);
        const int tagWidth = tagFm.horizontalAdvance(tag) + 2 * TagHPadding;
        const int tagHeight = tagFm.height() + 2;
        if (tagLeft + tagWidth > textLeft + textWidth)
            return;
        const QRectF tagRect(tagLeft + 0.5, line1 + (boldFm.height() - tagHeight) / 2.0 + 0.5,
                             tagWidth - 1, tagHeight - 1);
        painter->setPen(filled ? QPen(Qt::NoPen) : QPen(blend(dim, background, 0.3)));
        painter->setBrush(filled ? QBrush(blend(background, accent, 0.25)) : QBrush(Qt::NoBrush));
        painter->drawRoundedRect(tagRect, tagHeight / 2.0, tagHeight / 2.0);
        painter->setBrush(Qt::NoBrush);
        painter->setFont(tagFont);
        painter->setPen(filled ? textColor : dim);
        painter->drawText(tagRect, Qt::AlignCenter, tag);
        typesLeft = tagLeft + tagWidth + fm.averageCharWidth() * 2;
        tagLeft += tagWidth + fm.averageCharWidth();
    };
    if (index.data(FolderModel::AppRole).toBool())
        drawTag(appLabel(), true);
    if (index.data(FolderModel::OutOfWarningsRole).toBool())
        drawTag(outOfWarningsLabel(), false);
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
    bool hovered = false;
    if (enabled && hoveredRow && opt.widget) {
        const auto *view = qobject_cast<const QAbstractItemView *>(opt.widget);
        const QWidget *viewport = view ? view->viewport() : opt.widget;
        hovered = button.contains(viewport->mapFromGlobal(QCursor::pos()));
    }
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
