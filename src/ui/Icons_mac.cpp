// macOS: the menu bar icon is a monochrome template, and the toolbar and menu icons are drawn in
// code (see Icons.h).

#include "Icons_p.h"

#include <QPainterPath>

namespace Icons {

namespace {

void drawToolIcon(QPainter *p, QIcon::ThemeIcon icon)
{
    switch (icon) {
    case QIcon::ThemeIcon::FolderNew: {
        QPainterPath folder;
        folder.moveTo(9, 13.5);
        folder.lineTo(1.5, 13.5);
        folder.lineTo(1.5, 3);
        folder.lineTo(5.5, 3);
        folder.lineTo(7, 4.5);
        folder.lineTo(13.5, 4.5);
        folder.lineTo(13.5, 8);
        p->drawPath(folder);
        p->drawLine(QPointF(12.5, 9.5), QPointF(12.5, 15));
        p->drawLine(QPointF(9.75, 12.25), QPointF(15.25, 12.25));
        break;
    }
    case QIcon::ThemeIcon::DocumentProperties: {
        // A pencil, for editing.
        QPainterPath pencil;
        pencil.moveTo(2, 14);
        pencil.lineTo(2.8, 10.6);
        pencil.lineTo(10.8, 2.6);
        pencil.lineTo(13.4, 5.2);
        pencil.lineTo(5.4, 13.2);
        pencil.closeSubpath();
        p->drawPath(pencil);
        p->drawLine(QPointF(9.2, 4.2), QPointF(11.8, 6.8));
        break;
    }
    case QIcon::ThemeIcon::EditCopy: {
        // Two overlapping sheets; the back one shows only where the front one does not cover it.
        p->drawRoundedRect(QRectF(5.5, 5.5, 8.5, 9), 1.2, 1.2);
        QPainterPath back;
        back.moveTo(3.5, 10.5);
        back.lineTo(2, 10.5);
        back.lineTo(2, 1.5);
        back.lineTo(10.5, 1.5);
        back.lineTo(10.5, 3.5);
        p->drawPath(back);
        break;
    }
    case QIcon::ThemeIcon::ListRemove:
        p->drawEllipse(QPointF(8, 8), 6.25, 6.25);
        p->drawLine(QPointF(5, 8), QPointF(11, 8));
        break;
    case QIcon::ThemeIcon::SyncSynchronizing: {
        // Two arrows chasing each other round a circle.
        const QRectF circle(2.5, 2.5, 11, 11);
        p->drawArc(circle, 20 * 16, 140 * 16);
        p->drawArc(circle, 200 * 16, 140 * 16);
        const auto arrowHead = [p](qreal angle) {
            const qreal a = qDegreesToRadians(angle);
            const QPointF tip(8 + 5.5 * qCos(a), 8 - 5.5 * qSin(a));
            const QPointF along(qSin(a), qCos(a));  // the direction of travel
            const QPointF out(qCos(a), -qSin(a));
            p->drawPolyline(QList<QPointF>{tip - 2.4 * along + 2.0 * out, tip,
                                           tip - 2.4 * along - 2.0 * out});
        };
        arrowHead(20);
        arrowHead(200);
        break;
    }
    case QIcon::ThemeIcon::FormatJustifyLeft:
        p->drawLine(QPointF(2, 3.5), QPointF(14, 3.5));
        p->drawLine(QPointF(2, 6.5), QPointF(10, 6.5));
        p->drawLine(QPointF(2, 9.5), QPointF(14, 9.5));
        p->drawLine(QPointF(2, 12.5), QPointF(10, 12.5));
        break;
    case QIcon::ThemeIcon::DocumentPageSetup: {
        // A gear, for settings.
        QPainterPath gear;
        constexpr int Teeth = 8;
        for (int i = 0; i < Teeth * 4; ++i) {
            const qreal r = (i % 4 == 0 || i % 4 == 1) ? 6.5 : 4.9;
            const qreal a = qDegreesToRadians((i - 0.5) * 360.0 / (Teeth * 4) + 5.625);
            const QPointF pt(8 + r * qCos(a), 8 + r * qSin(a));
            if (i == 0)
                gear.moveTo(pt);
            else
                gear.lineTo(pt);
        }
        gear.closeSubpath();
        p->drawPath(gear);
        p->drawEllipse(QPointF(8, 8), 2, 2);
        break;
    }
    case QIcon::ThemeIcon::ViewRefresh: {
        // A circular arrow, for rescanning.
        const QRectF circle(2.5, 2.5, 11, 11);
        p->drawArc(circle, 60 * 16, 300 * 16);
        const qreal a = qDegreesToRadians(60.0);
        const QPointF tip(8 + 5.5 * qCos(a), 8 - 5.5 * qSin(a));
        p->drawPolyline(QList<QPointF>{tip + QPointF(-2.8, -0.6), tip, tip + QPointF(0.4, 2.8)});
        break;
    }
    case QIcon::ThemeIcon::EditClear: {
        // A broom, for cleaning one folder.
        p->drawLine(QPointF(13.5, 1.5), QPointF(8.2, 6.8));
        QPainterPath head;
        head.moveTo(7, 5.6);
        head.lineTo(10.4, 9);
        head.lineTo(6.5, 14.5);
        head.lineTo(1.5, 9.5);
        head.closeSubpath();
        p->drawPath(head);
        p->drawLine(QPointF(4, 12), QPointF(6.8, 9.2));
        break;
    }
    case QIcon::ThemeIcon::EditDelete: {
        // A bin, for cleaning every folder.
        p->drawLine(QPointF(2, 4), QPointF(14, 4));
        p->drawPolyline(QList<QPointF>{{6, 4}, {6, 2}, {10, 2}, {10, 4}});
        QPainterPath bin;
        bin.moveTo(3.5, 4);
        bin.lineTo(4.5, 14.5);
        bin.lineTo(11.5, 14.5);
        bin.lineTo(12.5, 4);
        p->drawPath(bin);
        p->drawLine(QPointF(6.7, 7), QPointF(6.9, 12));
        p->drawLine(QPointF(9.3, 7), QPointF(9.1, 12));
        break;
    }
    case QIcon::ThemeIcon::DriveHarddisk: {
        // A disk drive with a light and a slot, for free space.
        p->drawRoundedRect(QRectF(1.5, 4.5, 13, 7), 1.5, 1.5);
        p->drawLine(QPointF(4, 8), QPointF(9, 8));
        p->drawEllipse(QPointF(12, 8), 0.6, 0.6);
        break;
    }
    default:
        break;
    }
}

} // namespace

QIcon trayIcon()
{
    static const QIcon icon = [] {
        QIcon i = detail::build(true);
        i.setIsMask(true);
        return i;
    }();
    return icon;
}

QIcon toolIcon(QIcon::ThemeIcon icon)
{
    return QIcon(new detail::LineIconEngine([icon](QPainter *p) { drawToolIcon(p, icon); }));
}

} // namespace Icons
