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

#pragma once

#include <QColor>
#include <QFont>
#include <QPixmap>
#include <QWidget>

namespace Fooyin::NowPlaying {
/*!
 * Floating read-out above a control, drawn as a frosted glass pill.
 *
 * The native tooltip is a flat grey plate that reads as a browser hint rather than part of a player, so
 * the page draws its own: the pixels behind the bubble are sampled from the page, softened by scaling
 * them down and back up, then covered with a milky gradient, a specular sheen and a glass edge. The
 * widget itself stays clear of the mouse, and its shadow lives in the margin around the visible pill so
 * a rounded shape never gets square corners cut off.
 */
class GlassTip : public QWidget
{
public:
    explicit GlassTip(QWidget* parent = nullptr);

    void setTipFont(const QFont& font);
    /*! Text and edge colours follow the page theme, so the bubble works on light and dark covers. */
    void setTheme(const QColor& textColour, bool darkBackground);

    /*! Places the bubble above @p anchor, centred on @p xOffset inside it, and shows it. */
    void showTip(const QString& text, QWidget* anchor, int xOffset);
    void hideTip();

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    [[nodiscard]] QSize sizeHint() const override;
    void refreshBackdrop();

    QString m_text;
    QFont m_font;
    QColor m_textColour;
    bool m_dark{false};
    QPixmap m_backdrop;
    QRect m_backdropRect;
};
} // namespace Fooyin::NowPlaying
