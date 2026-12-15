/*
 * Fooyin
 * Copyright © 2026, zhongting
 *
 * Fooyin is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * Fooyin is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with Fooyin.  If not, see <http://www.gnu.org/licenses/>.
 *
 */

#include "lyricscroller.h"

#include "pagecolours.h"

#include <QColor>
#include <QFontMetrics>
#include <QMouseEvent>
#include <QPainter>
#include <QResizeEvent>
#include <QVariantAnimation>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <utility>

namespace Fooyin::NowPlaying {
namespace {
constexpr int HorizontalPadding = 12;
constexpr int LineGap           = 16;
constexpr int ScrollDuration    = 420;
} // namespace

LyricScroller::LyricScroller(QWidget* parent)
    : QWidget{parent}
    , m_animation{new QVariantAnimation(this)}
{
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    m_activeFont.setPixelSize(24);
    m_activeFont.setWeight(QFont::DemiBold);
    m_inactiveFont.setPixelSize(16);

    m_animation->setDuration(ScrollDuration);
    m_animation->setEasingCurve(QEasingCurve::OutCubic);

    QObject::connect(m_animation, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
        m_offset = value.toReal();
        update();
    });
}

void LyricScroller::setLyrics(const QVector<LyricLine>& lines, bool synchronised)
{
    m_lines          = lines;
    m_synchronised   = synchronised;
    m_current        = -1;
    m_hovered        = -1;
    m_offset         = 0.0;

    m_animation->stop();

    if(m_synchronised && !m_lines.empty()) {
        setCurrentIndex(0, false);
    }

    update();
}

void LyricScroller::clearLyrics()
{
    setLyrics({}, false);
}

void LyricScroller::setPosition(uint64_t ms)
{
    if(!m_synchronised || m_lines.empty()) {
        return;
    }

    int low{0};
    int high{static_cast<int>(m_lines.size()) - 1};
    int index{-1};

    while(low <= high) {
        const int mid = (low + high) / 2;
        if(m_lines.at(mid).time <= ms) {
            index = mid;
            low   = mid + 1;
        }
        else {
            high = mid - 1;
        }
    }

    if(index < 0) {
        index = 0;
    }

    setCurrentIndex(index, true);
}

int LyricScroller::rowHeight() const
{
    const QFontMetrics metrics{m_activeFont};
    return metrics.height() + LineGap;
}

qreal LyricScroller::lineCentre(int index) const
{
    const qreal row = rowHeight();
    return static_cast<qreal>(index) * row + row / 2.0;
}

int LyricScroller::indexAt(int y) const
{
    if(m_lines.empty()) {
        return -1;
    }

    const qreal row = rowHeight();
    if(row <= 0.0) {
        return -1;
    }

    const qreal contentY = static_cast<qreal>(y) - static_cast<qreal>(height()) / 2.0 + m_offset;
    const auto index     = static_cast<int>(std::floor(contentY / row));

    return std::clamp(index, 0, static_cast<int>(m_lines.size()) - 1);
}

void LyricScroller::setCurrentIndex(int index, bool animate)
{
    if(index == m_current) {
        return;
    }

    m_current = index;

    if(!m_synchronised || m_current < 0) {
        m_animation->stop();
        m_offset = 0.0;
        update();
        return;
    }

    const qreal target = lineCentre(m_current);

    if(!animate) {
        m_animation->stop();
        m_offset = target;
        update();
        return;
    }

    m_animation->stop();
    m_animation->setStartValue(m_offset);
    m_animation->setEndValue(target);
    m_animation->start();
}

void LyricScroller::paintEvent(QPaintEvent* event)
{
    Q_UNUSED(event)

    QPainter painter{this};
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::TextAntialiasing);

    const auto colours = pageColours();

    if(m_lines.empty()) {
        painter.setFont(m_inactiveFont);
        painter.setPen(withAlpha(colours.text, 150));
        painter.drawText(rect(), Qt::AlignCenter, QStringLiteral("暂无歌词"));
        return;
    }

    if(!m_synchronised) {
        QString text;
        for(const LyricLine& line : std::as_const(m_lines)) {
            text += line.text;
            text += QLatin1Char('\n');
        }

        painter.setFont(m_inactiveFont);
        painter.setPen(withAlpha(colours.text, 190));
        painter.drawText(rect().adjusted(HorizontalPadding, HorizontalPadding, -HorizontalPadding,
                                         -HorizontalPadding),
                         Qt::AlignHCenter | Qt::AlignVCenter | Qt::TextWordWrap, text.trimmed());
        return;
    }

    const int row  = rowHeight();
    const qreal centre = static_cast<qreal>(height()) / 2.0;
    const int maxWidth = width() - HorizontalPadding * 2;

    for(int i{0}; i < m_lines.size(); ++i) {
        const qreal y = lineCentre(i) - m_offset + centre;

        if(y < -row || y > height() + row) {
            continue;
        }

        const bool active = i == m_current;
        const int distance = std::abs(i - m_current);

        const QFont font = active ? m_activeFont : m_inactiveFont;
        painter.setFont(font);

        int alpha = std::clamp(190 - distance * 20, 96, 190);
        if(!active && i == m_hovered) {
            alpha = std::min(alpha + 60, 232);
        }
        if(active) {
            alpha = 250;
        }

        const QFontMetrics metrics{font};
        const QString text = metrics.elidedText(m_lines.at(i).text, Qt::ElideRight, maxWidth);
        const QRectF textRect{0.0, y - static_cast<qreal>(row) / 2.0, static_cast<qreal>(width()),
                              static_cast<qreal>(row)};

        if(active) {
            // The halo separates the singing line from whatever the artwork puts behind it: a dark
            // shade under a dark theme, the page's own paper tone under a light one.
            painter.setPen(colours.lightPage() ? withAlpha(colours.window, 150) : QColor{0, 0, 0, 120});
            painter.drawText(textRect.translated(0.0, 1.0), Qt::AlignCenter, text);
        }

        painter.setPen(withAlpha(colours.text, alpha));
        painter.drawText(textRect, Qt::AlignCenter, text);
    }
}

void LyricScroller::mousePressEvent(QMouseEvent* event)
{
    if(event->button() != Qt::LeftButton || !m_synchronised) {
        QWidget::mousePressEvent(event);
        return;
    }

    const int index = indexAt(static_cast<int>(event->position().y()));
    if(index >= 0 && index < m_lines.size() && m_lines.at(index).time > 0) {
        Q_EMIT seekRequested(m_lines.at(index).time);
    }
}

void LyricScroller::mouseMoveEvent(QMouseEvent* event)
{
    if(!m_synchronised) {
        QWidget::mouseMoveEvent(event);
        return;
    }

    const int index = indexAt(static_cast<int>(event->position().y()));
    if(index != m_hovered) {
        m_hovered = index;
        update();
    }

    QWidget::mouseMoveEvent(event);
}

void LyricScroller::leaveEvent(QEvent* event)
{
    m_hovered = -1;
    update();
    QWidget::leaveEvent(event);
}

void LyricScroller::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);

    // Keep the active line centred after a resize instead of animating from a stale offset.
    m_animation->stop();
    if(m_synchronised && m_current >= 0) {
        m_offset = lineCentre(m_current);
    }
}

} // namespace Fooyin::NowPlaying

#include "moc_lyricscroller.cpp"