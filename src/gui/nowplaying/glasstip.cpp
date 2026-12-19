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

#include "glasstip.h"

#include <QFontMetrics>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>

namespace {
// Room around the pill for its shadow: painting outside a widget's own rect is not possible, so the
// bubble keeps the shadow inside the widget and draws the visible shape smaller than itself.
constexpr int ShadowMargin = 10;
constexpr int PadX         = 13;
constexpr int PadY         = 7;
// How far the bubble floats above the control it describes.
constexpr int AnchorGap = 9;
// Downscale factor for the frosted backdrop: sampling at a fraction and scaling back up is what turns a
// sharp copy of the page behind into something that reads as blurred glass.
constexpr int BlurFactor = 7;
} // namespace

namespace Fooyin::NowPlaying {
GlassTip::GlassTip(QWidget* parent)
    : QWidget{parent}
    , m_textColour{QColor{24, 24, 26}}
{
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_NoSystemBackground);
    hide();
}

void GlassTip::setTipFont(const QFont& font)
{
    m_font = font;
    if(m_font.pixelSize() <= 0) {
        m_font.setPixelSize(13);
    }
}

void GlassTip::setTheme(const QColor& textColour, bool darkBackground)
{
    m_textColour = textColour;
    m_dark       = darkBackground;
    update();
}

QSize GlassTip::sizeHint() const
{
    const QFontMetrics metrics{m_font};
    return QSize{metrics.horizontalAdvance(m_text) + (PadX * 2) + (ShadowMargin * 2),
                 metrics.height() + (PadY * 2) + (ShadowMargin * 2)};
}

void GlassTip::refreshBackdrop()
{
    auto* page = parentWidget();
    if(page == nullptr) {
        return;
    }

    // Same spot as last time: the frost is still valid, so a repeated hover costs nothing.
    if(!m_backdrop.isNull() && m_backdropRect == geometry()) {
        return;
    }

    // Sampled while the bubble is still hidden, otherwise the grab would include the bubble itself.
    const QPixmap shot = page->grab(geometry());
    if(shot.isNull()) {
        m_backdrop = {};
        return;
    }

    const QSize smallSize{std::max(1, shot.width() / BlurFactor), std::max(1, shot.height() / BlurFactor)};
    m_backdrop     = shot.scaled(smallSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                         .scaled(size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    m_backdropRect = geometry();
}

void GlassTip::showTip(const QString& text, QWidget* anchor, int xOffset)
{
    auto* page = parentWidget();
    if(anchor == nullptr || page == nullptr) {
        return;
    }

    m_text = text;
    hide();
    resize(sizeHint());

    const QPoint origin = anchor->mapTo(page, QPoint{xOffset, 0});
    const int x         = std::clamp(origin.x() - (width() / 2), 4, std::max(4, page->width() - width() - 4));
    int y               = origin.y() - AnchorGap - height() + ShadowMargin;
    if(y < 4) {
        // Nothing above the anchor to float over: drop the bubble underneath it instead of clipping it.
        y = origin.y() + anchor->height() + AnchorGap - ShadowMargin;
    }
    move(x, y);

    refreshBackdrop();
    show();
    raise();
}

void GlassTip::hideTip()
{
    hide();
}

void GlassTip::paintEvent(QPaintEvent* /*event*/)
{
    QPainter painter{this};
    painter.setRenderHint(QPainter::Antialiasing);

    const QRectF body  = QRectF{rect()}.adjusted(ShadowMargin, ShadowMargin, -ShadowMargin, -ShadowMargin);
    const qreal radius = body.height() / 2.0;

    // Shadow: a few stacked rounded rects under the pill, each wider and fainter than the last.
    painter.setPen(Qt::NoPen);
    for(int layer = 4; layer >= 1; --layer) {
        const qreal spread = layer * 1.7;
        painter.setBrush(QColor{12, 14, 18, 10 + ((4 - layer) * 4)});
        painter.drawRoundedRect(body.adjusted(-spread, -spread + 1.5, spread, spread + 2.5), radius + spread,
                                radius + spread);
    }

    QPainterPath shape;
    shape.addRoundedRect(body, radius, radius);

    painter.save();
    painter.setClipPath(shape);
    if(!m_backdrop.isNull()) {
        painter.drawPixmap(rect(), m_backdrop);
    }

    // Tint: the glass takes the tone of what it lies on rather than always being white, so a dark cover
    // gets smoky glass with light text and a light cover gets milky glass with dark text.
    QLinearGradient tint{body.topLeft(), body.bottomLeft()};
    if(m_dark) {
        tint.setColorAt(0.0, QColor{26, 28, 34, 190});
        tint.setColorAt(0.55, QColor{20, 22, 28, 156});
        tint.setColorAt(1.0, QColor{16, 18, 24, 132});
    }
    else {
        tint.setColorAt(0.0, QColor{255, 255, 255, 138});
        tint.setColorAt(0.55, QColor{255, 255, 255, 100});
        tint.setColorAt(1.0, QColor{255, 255, 255, 76});
    }
    painter.fillRect(body, tint);

    // Sheen: the short highlight across the upper third, which is what sells the material.
    QLinearGradient sheen{body.topLeft(), body.topLeft() + QPointF{0.0, body.height() * 0.62}};
    sheen.setColorAt(0.0, QColor{255, 255, 255, m_dark ? 40 : 112});
    sheen.setColorAt(1.0, QColor{255, 255, 255, 0});
    painter.fillRect(body, sheen);
    painter.restore();

    // Edge: a bright hairline, dimmed along the bottom so the pill keeps a sense of thickness.
    QLinearGradient edge{body.topLeft(), body.bottomLeft()};
    edge.setColorAt(0.0, QColor{255, 255, 255, m_dark ? 118 : 235});
    edge.setColorAt(0.65, QColor{255, 255, 255, m_dark ? 78 : 190});
    edge.setColorAt(1.0, QColor{255, 255, 255, m_dark ? 52 : 150});
    painter.setPen(QPen{QBrush{edge}, 1.1});
    painter.setBrush(Qt::NoBrush);
    painter.drawRoundedRect(body.adjusted(0.55, 0.55, -0.55, -0.55), radius, radius);

    // Rim: a second, fainter outline just inside the edge, filled in along the top half only, which is
    // how a real glass bead catches light on one side and goes quiet on the other.
    painter.save();
    painter.setClipRect(QRectF{body.topLeft(), QPointF{body.right(), body.center().y()}});
    painter.setPen(QPen{QColor{255, 255, 255, m_dark ? 56 : 150}, 1.0});
    painter.drawRoundedRect(body.adjusted(2.0, 2.0, -2.0, -2.0), radius - 2.0, radius - 2.0);
    painter.restore();

    painter.setFont(m_font);
    painter.setPen(m_textColour);
    painter.drawText(body.adjusted(PadX, 0, -PadX, 0), Qt::AlignCenter, m_text);
}
} // namespace Fooyin::NowPlaying
