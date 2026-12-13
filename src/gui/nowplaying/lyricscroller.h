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

#include "lyricsparser.h"

#include <QFont>
#include <QWidget>

class QVariantAnimation;

namespace Fooyin::NowPlaying {
/*!
 * Centred, smoothly scrolling lyrics display in the style of a full screen player.
 *
 * The current line stays on the vertical centre and fades out towards the edges. Clicking a
 * synchronised line emits @fn seekRequested so the window can jump to that point.
 */
class LyricScroller : public QWidget
{
    Q_OBJECT

public:
    explicit LyricScroller(QWidget* parent = nullptr);

    void setLyrics(const QVector<LyricLine>& lines, bool synchronised);
    void clearLyrics();
    void setPosition(uint64_t ms);

Q_SIGNALS:
    void seekRequested(uint64_t ms);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    [[nodiscard]] int rowHeight() const;
    [[nodiscard]] qreal lineCentre(int index) const;
    [[nodiscard]] int indexAt(int y) const;
    void setCurrentIndex(int index, bool animate);

    QVector<LyricLine> m_lines;
    bool m_synchronised{false};
    int m_current{-1};
    int m_hovered{-1};
    qreal m_offset{0.0};
    QFont m_activeFont;
    QFont m_inactiveFont;
    QVariantAnimation* m_animation;
};
} // namespace Fooyin::NowPlaying