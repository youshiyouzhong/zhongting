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
#include <QHash>
#include <QStaticText>
#include <QWidget>

class QContextMenuEvent;
class QVariantAnimation;
class QWheelEvent;

namespace Fooyin::NowPlaying {
/*!
 * Centred, smoothly scrolling lyrics display in the style of a full screen player.
 *
 * The current line stays on the vertical centre and the others fade towards the edges. Long lines
 * wrap instead of being elided, translated lines sit under their source, and lines that carry word
 * timings are filled in word by word as they are sung. Clicking a synchronised line emits
 * @fn seekRequested so the window can jump to that point.
 */
class LyricScroller : public QWidget
{
    Q_OBJECT

public:
    explicit LyricScroller(QWidget* parent = nullptr);

    void setLyrics(const QVector<LyricLine>& lines, bool synchronised);
    void clearLyrics();
    void setPosition(uint64_t ms, bool animate = true);

    /*! Font scaling for high DPI screens, applied to both the active and inactive faces. */
    void setScaleFactor(qreal scale);

    /*! Manual offset in milliseconds, positive meaning the lyrics are shown later than the file says. */
    void setOffset(int offsetMs);
    [[nodiscard]] int offset() const;

Q_SIGNALS:
    void seekRequested(uint64_t ms);
    /*! Emitted when the empty state's lookup pill is clicked: the page then searches the online
     *  database and files the chosen lyrics beside the track. */
    void onlineSearchRequested();
    /*! Wheel steps over the lyric column; @p fine is true with Shift held. */
    void lyricsOffsetWheelRequested(int steps, bool fine);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void rebuildLayout();
    void rebuildFonts();
    [[nodiscard]] qreal lineCentre(int index) const;
    [[nodiscard]] int indexAt(int y) const;
    [[nodiscard]] QFont fontForLine(int index) const;
    [[nodiscard]] qreal wrappedHeight(const LyricLine& line, const QFont& font, int width,
                                      qreal translationScale) const;
    void setCurrentIndex(int index, bool animate);
    /*! Lays out the empty state - the notice and the lookup pill beside it - and remembers where the
     *  pill landed so a press can be matched against it without a child widget. */
    void layoutEmptyState();

    QVector<LyricLine> m_lines;
    bool m_synchronised{false};
    int m_current{-1};
    int m_hovered{-1};
    qreal m_offset{0.0};
    uint64_t m_position{0};
    uint64_t m_rawPosition{0};
    int m_manualOffset{0};
    qreal m_scale{1.0};

    QFont m_activeFont;
    QFont m_inactiveFont;

    /*! Top of each row in content coordinates, and its height. Both are rebuilt on width or index changes. */
    QVector<qreal> m_rowTops;
    QVector<qreal> m_rowHeights;

    /*! Pre-shaped lines for every row that is not being sung, keyed by row index and dropped on relayout. */
    QHash<int, QStaticText> m_staticTexts;

    /*! Rect of the empty state's lookup pill, and whether the pointer is over it. */
    QRectF m_searchPillRect;
    bool m_searchHovered{false};

    QVariantAnimation* m_animation;
};
} // namespace Fooyin::NowPlaying
