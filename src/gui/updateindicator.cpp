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

#include "updateindicator.h"

#include <QEnterEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QToolTip>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace {
constexpr int IndicatorSize = 22;
constexpr int CircleRadius = 9;

QColor accentColour(const QWidget* widget)
{
    const QColor highlight = widget->palette().color(QPalette::Highlight);
    return highlight.isValid() ? highlight : widget->palette().color(QPalette::Link);
}

void drawArrow(QPainter& painter, const QRectF& rect, const QColor& colour)
{
    painter.setPen(QPen{colour, 1.6});
    painter.setBrush(Qt::NoBrush);

    const QPointF centre = rect.center();
    const qreal top        = centre.y() - 4.5;
    const qreal bottom     = centre.y() + 2.0;
    const qreal halfWidth  = 3.2;

    painter.drawLine(QPointF{centre.x(), top}, QPointF{centre.x(), bottom});

    QPainterPath head;
    head.moveTo(centre.x() - halfWidth, bottom - 1.5);
    head.lineTo(centre.x(), bottom + 2.0);
    head.lineTo(centre.x() + halfWidth, bottom - 1.5);
    painter.drawPath(head);

    painter.drawLine(QPointF{centre.x() - 4.0, centre.y() + 6.5}, QPointF{centre.x() + 4.0, centre.y() + 6.5});
}
} // namespace

namespace Fooyin {
UpdateIndicator::UpdateIndicator(QWidget* parent)
    : QWidget{parent}
    , m_state{State::Hidden}
    , m_percent{0}
{
    setFixedSize(IndicatorSize, IndicatorSize);
    setCursor(Qt::PointingHandCursor);
    setAttribute(Qt::WA_Hover);
    hide();
}

void UpdateIndicator::setDownloading(int percent)
{
    m_state   = State::Downloading;
    m_percent = std::clamp(percent, 0, 100);
    updateTooltip();
    show();
    update();
}

void UpdateIndicator::setReady(const QString& version)
{
    m_state   = State::Ready;
    m_version = version;
    updateTooltip();
    show();
    update();
}

void UpdateIndicator::setFailed(const QString& reason)
{
    m_state  = State::Failed;
    m_reason = reason;
    updateTooltip();
    show();
    update();
}

void UpdateIndicator::clear()
{
    m_state = State::Hidden;
    hide();
}

void UpdateIndicator::updateTooltip()
{
    switch(m_state) {
        case State::Downloading:
            setToolTip(m_percent >= 0 ? tr("正在下载新版本 %1%").arg(m_percent)
                                      : tr("正在下载新版本…"));
            break;
        case State::Ready:
            setToolTip(tr("新版本 %1 已下载完成，点击安装").arg(m_version));
            break;
        case State::Failed:
            setToolTip(tr("更新下载失败：%1\n点击重试").arg(m_reason));
            break;
        case State::Hidden:
            setToolTip({});
            break;
    }
}

void UpdateIndicator::paintEvent(QPaintEvent* event)
{
    Q_UNUSED(event)

    QPainter painter{this};
    painter.setRenderHint(QPainter::Antialiasing);

    const QRectF bounds{0.5, 0.5, static_cast<qreal>(width()) - 1.0, static_cast<qreal>(height()) - 1.0};
    const QRectF circle = bounds.adjusted(1.0, 1.0, -1.0, -1.0);

    switch(m_state) {
        case State::Downloading: {
            painter.setPen(Qt::NoPen);
            painter.setBrush(palette().color(QPalette::AlternateBase));
            painter.drawEllipse(circle);

            const QColor accent = accentColour(this);
            painter.setPen(QPen{accent, 2.0});
            const int span = m_percent >= 0 ? 360 * m_percent / 100 : 300;
            painter.drawArc(circle.adjusted(2.0, 2.0, -2.0, -2.0), 90 * 16, -std::max(span, 12) * 16);
            break;
        }
        case State::Ready: {
            painter.setPen(Qt::NoPen);
            painter.setBrush(accentColour(this));
            painter.drawEllipse(circle);
            drawArrow(painter, bounds, Qt::white);
            break;
        }
        case State::Failed: {
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor{u"#d64545"_s});
            painter.drawEllipse(circle);

            painter.setPen(QPen{Qt::white, 2.0});
            painter.drawLine(QPointF{width() / 2.0, 6.0}, QPointF{width() / 2.0, 12.5});
            painter.setBrush(Qt::white);
            painter.drawEllipse(QPointF{width() / 2.0, 15.5}, 1.3, 1.3);
            break;
        }
        case State::Hidden:
            break;
    }
}

void UpdateIndicator::mouseReleaseEvent(QMouseEvent* event)
{
    if(event->button() == Qt::LeftButton && m_state != State::Hidden) {
        Q_EMIT clicked();
    }
    QWidget::mouseReleaseEvent(event);
}

void UpdateIndicator::enterEvent(QEnterEvent* event)
{
    QWidget::enterEvent(event);
}
} // namespace Fooyin
