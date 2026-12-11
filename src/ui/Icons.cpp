#include "Icons.h"
#include "Icons_p.h"

#include <QGuiApplication>
#include <QHash>
#include <QIconEngine>
#include <QPalette>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QtMath>

#include <functional>

namespace Icons {

namespace {
// The bin's lid with its handle, as one shape.
QPainterPath lidPath(qreal s)
{
    QPainterPath lid;
    lid.addRoundedRect(QRectF(0.12 * s, 0.22 * s, 0.76 * s, 0.1 * s), 0.035 * s, 0.035 * s);
    QPainterPath handle;
    handle.addRoundedRect(QRectF(0.38 * s, 0.13 * s, 0.24 * s, 0.14 * s), 0.05 * s, 0.05 * s);
    QPainterPath grip;
    grip.addRoundedRect(QRectF(0.44 * s, 0.17 * s, 0.12 * s, 0.05 * s), 0.02 * s, 0.02 * s);
    return lid.united(handle).subtracted(grip);
}

// The bin's body: a tapered tub with rounded corners.
QPainterPath bodyPath(qreal s)
{
    const qreal top = 0.36 * s;
    const qreal bottom = 0.9 * s;
    const qreal r = 0.07 * s;
    QPainterPath path;
    path.moveTo(0.17 * s, top);
    path.lineTo(0.83 * s, top);
    path.lineTo(0.77 * s, bottom - r);
    path.quadTo(0.765 * s, bottom, 0.77 * s - r, bottom);
    path.lineTo(0.23 * s + r, bottom);
    path.quadTo(0.235 * s, bottom, 0.23 * s, bottom - r);
    path.closeSubpath();
    return path;
}

// Curly braces on the front of the bin, so that it reads as a bin for code rather than the
// system's trash.
QPainterPath bracesPath(qreal s)
{
    const auto brace = [s](qreal x, qreal dir) {
        // dir is 1 for "{" and -1 for "}"; x is where the brace's point sits.
        const qreal top = 0.45 * s;
        const qreal mid = 0.625 * s;
        const qreal bottom = 0.8 * s;
        const qreal w = 0.09 * s * dir;
        QPainterPath path;
        path.moveTo(x * s + w, top);
        path.cubicTo(x * s + w * 0.35, top, x * s + w * 0.45, top + 0.03 * s,
                     x * s + w * 0.45, top + 0.07 * s);
        path.lineTo(x * s + w * 0.45, mid - 0.05 * s);
        path.quadTo(x * s + w * 0.45, mid, x * s, mid);
        path.quadTo(x * s + w * 0.45, mid, x * s + w * 0.45, mid + 0.05 * s);
        path.lineTo(x * s + w * 0.45, bottom - 0.07 * s);
        path.cubicTo(x * s + w * 0.45, bottom - 0.03 * s, x * s + w * 0.35, bottom,
                     x * s + w, bottom);
        return path;
    };
    QPainterPathStroker stroker;
    stroker.setWidth(qMax(1.2, 0.065 * s));
    stroker.setCapStyle(Qt::RoundCap);
    stroker.setJoinStyle(Qt::RoundJoin);
    return stroker.createStroke(brace(0.33, 1)).united(stroker.createStroke(brace(0.67, -1)))
        .simplified();
}

// A four-pointed sparkle centred at (x, y), as fractions of the icon size.
QPainterPath sparklePath(qreal s, qreal x, qreal y, qreal outer)
{
    const QPointF center(x * s, y * s);
    const qreal r = outer * s;
    const qreal inner = r * 0.28;
    QPainterPath path;
    for (int i = 0; i < 8; ++i) {
        const qreal radius = i % 2 == 0 ? r : inner;
        const qreal angle = qDegreesToRadians(-90.0 + i * 45.0);
        const QPointF p(center.x() + radius * qCos(angle), center.y() + radius * qSin(angle));
        if (i == 0)
            path.moveTo(p);
        else
            path.lineTo(p);
    }
    path.closeSubpath();
    return path;
}

QPainterPath sparkle(qreal s, qreal grow = 0)
{
    return sparklePath(s, 0.86, 0.11, 0.1 + grow);
}

// The dark outline and mark of the badges, which stand apart from the coral bin even at 16
// pixels.
const QColor BadgeInk(0x1B, 0x1B, 0x1B);

QColor badgeMarkColor(Severity severity)
{
    return severity == Severity::High ? QColor(Qt::white) : BadgeInk;
}

// The space to clean: a circle with an exclamation mark, at the bottom left.
void paintCleanBadge(QPainter &painter, qreal s, Severity severity)
{
    const QPointF center(0.25 * s, 0.75 * s);
    const qreal r = 0.23 * s;
    painter.setBrush(severityColor(severity));
    painter.setPen(QPen(BadgeInk, qMax(1.0, 0.04 * s)));
    painter.drawEllipse(center, r, r);
    painter.setPen(Qt::NoPen);
    painter.setBrush(badgeMarkColor(severity));
    const qreal w = 0.07 * s;
    painter.drawRoundedRect(QRectF(center.x() - w / 2, center.y() - 0.14 * s, w, 0.16 * s),
                            w / 2, w / 2);
    painter.drawEllipse(QPointF(center.x(), center.y() + 0.095 * s), w * 0.6, w * 0.6);
}

// Free space: a triangle pointing down, for space running out, at the bottom right.
void paintFreeBadge(QPainter &painter, qreal s, Severity severity)
{
    QPainterPath triangle;
    triangle.moveTo(0.52 * s, 0.53 * s);
    triangle.lineTo(0.99 * s, 0.53 * s);
    triangle.lineTo(0.755 * s, 0.98 * s);
    triangle.closeSubpath();
    QPen pen(BadgeInk, qMax(1.0, 0.04 * s));
    pen.setJoinStyle(Qt::RoundJoin);
    painter.setBrush(severityColor(severity));
    painter.setPen(pen);
    painter.drawPath(triangle);
    // A bar across the top, as on a gauge that reads empty.
    painter.setPen(Qt::NoPen);
    painter.setBrush(badgeMarkColor(severity));
    const qreal w = 0.06 * s;
    painter.drawRoundedRect(QRectF(0.64 * s, 0.61 * s, 0.23 * s, w), w / 2, w / 2);
}

} // namespace

QColor severityColor(Severity severity)
{
    switch (severity) {
    case Severity::None:
        break;
    case Severity::Low:
        return QColor(0xFF, 0xC3, 0x00);
    case Severity::Medium:
        return QColor(0xFF, 0x7A, 0x00);
    case Severity::High:
        return QColor(0xE0, 0x20, 0x1B);
    }
    return {};
}

QColor severityTextColor(Severity severity)
{
    switch (severity) {
    case Severity::None:
        break;
    case Severity::Low:
        return QColor(0x9A, 0x6B, 0x00);
    case Severity::Medium:
        return QColor(0xD9, 0x48, 0x0F);
    case Severity::High:
        return QColor(0xC0, 0x10, 0x1A);
    }
    return {};
}

QPixmap badge(Severity severity, bool freeSpace, int size)
{
    const qreal ratio = qGuiApp ? qGuiApp->devicePixelRatio() : 1.0;
    const int pixels = qRound(size * ratio);
    QImage image(pixels, pixels, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    // The badges fill a quarter of the icon: draw that quarter at the full size.
    painter.scale(2, 2);
    painter.translate(freeSpace ? -0.5 * pixels : 0, -0.5 * pixels);
    if (freeSpace)
        paintFreeBadge(painter, pixels, severity);
    else
        paintCleanBadge(painter, pixels, severity);
    painter.end();
    QPixmap pixmap = QPixmap::fromImage(image);
    pixmap.setDevicePixelRatio(ratio);
    return pixmap;
}

QImage render(int size, bool mono, Severity clean, Severity free)
{
    QImage image(size, size, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    // The lid gives way round the sparkle, so the two stay apart in the template image too.
    const QPainterPath lid = lidPath(size).subtracted(sparkle(size, 0.04));
    if (mono) {
        // Template images use alpha only: the braces are cut out of the body.
        painter.fillPath(lid, Qt::black);
        painter.fillPath(bodyPath(size).subtracted(bracesPath(size)), Qt::black);
        painter.fillPath(sparkle(size), Qt::black);
    } else {
        painter.fillPath(lid, QColor(0x8C, 0x3A, 0x28));
        painter.fillPath(bodyPath(size), QColor(0xE7, 0x6F, 0x51));
        painter.fillPath(bracesPath(size), QColor(0xFF, 0xF4, 0xEC));
        painter.fillPath(sparkle(size), QColor(0xF4, 0xC9, 0x5D));
    }
    if (clean != Severity::None)
        paintCleanBadge(painter, size, clean);
    if (free != Severity::None)
        paintFreeBadge(painter, size, free);
    painter.end();
    return image;
}

namespace detail {

QIcon build(bool mono, Severity clean, Severity free)
{
    QIcon icon;
    for (int size : {16, 22, 32, 44, 64, 128, 256})
        icon.addPixmap(QPixmap::fromImage(render(size, mono, clean, free)));
    return icon;
}
} // namespace detail

QIcon appIcon()
{
    static const QIcon icon = detail::build(false);
    return icon;
}

QIcon trayBadges(Severity clean, Severity free)
{
    if (clean == Severity::None && free == Severity::None)
        return {};
    static QHash<int, QIcon> icons;
    const int key = static_cast<int>(clean) * 4 + static_cast<int>(free);
    auto it = icons.find(key);
    if (it == icons.end()) {
        QIcon icon;
        for (int size : {16, 22, 32, 44, 64, 128, 256}) {
            QImage image(size, size, QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            QPainter painter(&image);
            painter.setRenderHint(QPainter::Antialiasing);
            if (clean != Severity::None)
                paintCleanBadge(painter, size, clean);
            if (free != Severity::None)
                paintFreeBadge(painter, size, free);
            painter.end();
            icon.addPixmap(QPixmap::fromImage(image));
        }
        it = icons.insert(key, icon);
    }
    return *it;
}

namespace {

// An arrow pointing down at the right, shared by the sort icons.
void drawSortArrow(QPainter *p)
{
    p->drawLine(QPointF(12.5, 2.5), QPointF(12.5, 13.5));
    p->drawPolyline(QList<QPointF>{QPointF(10, 11), QPointF(12.5, 13.5), QPointF(15, 11)});
}

} // namespace

QIcon sortGroupsIcon()
{
    // Three rows, like the group list, and the arrow.
    return QIcon(new detail::LineIconEngine([](QPainter *p) {
        p->drawRoundedRect(QRectF(1.5, 2, 7.5, 3), 1, 1);
        p->drawRoundedRect(QRectF(1.5, 6.5, 7.5, 3), 1, 1);
        p->drawRoundedRect(QRectF(1.5, 11, 7.5, 3), 1, 1);
        drawSortArrow(p);
    }));
}

QIcon sortFoldersIcon()
{
    // A folder and the arrow.
    return QIcon(new detail::LineIconEngine([](QPainter *p) {
        QPainterPath folder;
        folder.moveTo(1.5, 13);
        folder.lineTo(1.5, 3.5);
        folder.lineTo(4.5, 3.5);
        folder.lineTo(5.7, 5);
        folder.lineTo(9.5, 5);
        folder.lineTo(9.5, 13);
        folder.closeSubpath();
        p->drawPath(folder);
        drawSortArrow(p);
    }));
}

} // namespace Icons
