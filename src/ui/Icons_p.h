#pragma once

// Shared by Icons.cpp and the platform files Icons_mac.cpp and Icons_none.cpp. Not part of the
// interface.

#include "Icons.h"

#include <QGuiApplication>
#include <QIconEngine>
#include <QPainter>
#include <QPalette>

#include <functional>

namespace Icons::detail {

// The app icon at every size, in colour or as a monochrome template, with warning badges.
QIcon build(bool mono, Severity clean = Severity::None, Severity free = Severity::None);

// Line drawings on a 16 by 16 grid, in the palette's text colour, so that they follow dark mode
// and the disabled state.
class LineIconEngine : public QIconEngine
{
public:
    explicit LineIconEngine(std::function<void(QPainter *)> draw) : m_draw(std::move(draw)) {}

    QIconEngine *clone() const override { return new LineIconEngine(m_draw); }
    QString key() const override { return QStringLiteral("dev-asset-cleaner.tool"); }
    bool isNull() override { return false; }

    void paint(QPainter *painter, const QRect &rect, QIcon::Mode mode, QIcon::State) override
    {
        const QPalette palette = QGuiApplication::palette();
        QColor color = palette.color(QPalette::Active, QPalette::WindowText);
        if (mode == QIcon::Disabled)
            color = palette.color(QPalette::Disabled, QPalette::WindowText);
        else if (mode == QIcon::Selected)
            color = palette.color(QPalette::Active, QPalette::HighlightedText);

        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->translate(rect.topLeft());
        painter->scale(rect.width() / 16.0, rect.height() / 16.0);
        QPen pen(color, 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        painter->setPen(pen);
        painter->setBrush(Qt::NoBrush);
        m_draw(painter);
        painter->restore();
    }

    QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override
    {
        return scaledPixmap(size, mode, state, 1.0);
    }

    QPixmap scaledPixmap(const QSize &size, QIcon::Mode mode, QIcon::State state,
                         qreal scale) override
    {
        QPixmap pixmap(size * scale);
        pixmap.setDevicePixelRatio(scale);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        paint(&painter, QRect(QPoint(), size), mode, state);
        return pixmap;
    }

private:
    std::function<void(QPainter *)> m_draw;
};

} // namespace Icons::detail
