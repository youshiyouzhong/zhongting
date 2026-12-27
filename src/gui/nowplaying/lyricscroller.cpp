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

#include <QAction>
#include <QColor>
#include <QContextMenuEvent>
#include <QFontMetrics>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QRectF>
#include <QResizeEvent>
#include <QTextLayout>
#include <QTextOption>
#include <QVariantAnimation>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <utility>

namespace Fooyin::NowPlaying {
namespace {
constexpr int HorizontalPadding = 12;
constexpr int LineGap           = 14;
constexpr int ScrollDuration    = 420;
constexpr int MinScrollDuration = 260;
constexpr int MaxScrollDuration = 700;

constexpr int ActiveFontPx           = 24;
constexpr int InactiveFontPx         = 16;
constexpr qreal TranslationReduction = 0.84;

constexpr int EmptyStateNotice = 150;
constexpr int EmptyStateHint   = 108;
constexpr int EmptyPillGap     = 14;
constexpr int EmptyPillPadX    = 16;
constexpr int EmptyPillPadY    = 7;

/*! The small face used for the hint under the empty notice and for the lookup pill's label. */
QFont emptyStateHintFont(const QFont& base)
{
    QFont hint{base};
    hint.setPixelSize(std::max(9, qRound(static_cast<qreal>(base.pixelSize()) * 0.72)));
    return hint;
}
} // namespace

LyricScroller::LyricScroller(QWidget* parent)
    : QWidget{parent}
    , m_animation{new QVariantAnimation(this)}
{
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    rebuildFonts();

    m_animation->setDuration(ScrollDuration);
    m_animation->setEasingCurve(QEasingCurve::OutCubic);

    QObject::connect(m_animation, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
        m_offset = value.toReal();
        update();
    });
}

void LyricScroller::rebuildFonts()
{
    m_activeFont.setPixelSize(std::max(12, qRound(ActiveFontPx * m_scale)));
    m_activeFont.setWeight(QFont::DemiBold);
    m_inactiveFont.setPixelSize(std::max(10, qRound(InactiveFontPx * m_scale)));
}

void LyricScroller::setScaleFactor(qreal scale)
{
    const qreal clamped = std::clamp(scale, 1.0, 2.0);
    if(qFuzzyCompare(clamped, m_scale)) {
        return;
    }

    m_scale = clamped;
    rebuildFonts();
    rebuildLayout();
    update();
}

void LyricScroller::setOffset(int offsetMs)
{
    if(offsetMs == m_manualOffset) {
        return;
    }

    m_manualOffset = offsetMs;
    // Timing adjustment is a live preview: the line must move at once instead of starting a scroll
    // animation for every wheel notch.
    setPosition(m_rawPosition, false);
}

int LyricScroller::offset() const
{
    return m_manualOffset;
}

void LyricScroller::setLyrics(const QVector<LyricLine>& lines, bool synchronised)
{
    m_lines        = lines;
    m_synchronised = synchronised;
    m_current      = -1;
    m_hovered      = -1;
    m_offset       = 0.0;

    m_animation->stop();

    rebuildLayout();

    if(m_synchronised && !m_lines.empty()) {
        setCurrentIndex(0, false);
    }

    update();
}

void LyricScroller::clearLyrics()
{
    setLyrics({}, false);
}

void LyricScroller::setPosition(uint64_t ms, bool animate)
{
    m_rawPosition = ms;

    const uint64_t effective = (ms > static_cast<uint64_t>(std::max(0, m_manualOffset))
                                    ? ms - static_cast<uint64_t>(std::max(0, m_manualOffset))
                                    : 0U);
    m_position               = effective;

    if(!m_synchronised || m_lines.empty()) {
        return;
    }

    int low{0};
    int high{static_cast<int>(m_lines.size()) - 1};
    int index{-1};

    while(low <= high) {
        const int mid = (low + high) / 2;
        if(m_lines.at(mid).time <= effective) {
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

    const bool changed = index != m_current;
    setCurrentIndex(index, animate);

    // Word timings advance between lines, so the active line repaints on its own as well. A line change
    // restyles two rows and usually starts a scroll, which is when the whole surface is redrawn. Between
    // changes only the sung row is dirtied: repainting everything for every player tick laid out and
    // shaded every visible lyric, which was the most expensive thing this widget did.
    if(changed) {
        update();
    }
    else if(!m_lines.at(m_current).words.isEmpty() && (m_current < m_rowTops.size())) {
        const qreal centre = static_cast<qreal>(height()) / 2.0;
        const qreal top    = m_rowTops.at(m_current) - m_offset + centre;
        const QRect dirty{0, qRound(top) - 6, width(), qRound(m_rowHeights.at(m_current)) + 12};

        if(!dirty.isEmpty()) {
            update(dirty.intersected(rect()));
        }
    }
}

QFont LyricScroller::fontForLine(int index) const
{
    return (index == m_current) ? m_activeFont : m_inactiveFont;
}

qreal LyricScroller::wrappedHeight(const LyricLine& line, const QFont& font, int width, qreal translationScale) const
{
    const int maxWidth = width - HorizontalPadding * 2;
    if(maxWidth <= 0) {
        return static_cast<qreal>(QFontMetrics{font}.height());
    }

    const int textRows = [&]() {
        QTextLayout layout{line.text, font};
        QTextOption option;
        option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        layout.setTextOption(option);

        layout.beginLayout();
        qreal height{0.0};
        int rows{0};
        while(true) {
            QTextLine textLine = layout.createLine();
            if(!textLine.isValid()) {
                break;
            }
            textLine.setLineWidth(static_cast<qreal>(maxWidth));
            height += textLine.height();
            ++rows;
        }
        layout.endLayout();

        return qMax(rows, 1);
    }();

    qreal height = static_cast<qreal>(textRows) * static_cast<qreal>(QFontMetrics{font}.height());

    if(!line.translation.isEmpty()) {
        QFont translationFont{font};
        translationFont.setPixelSize(std::max(9, qRound(static_cast<qreal>(font.pixelSize()) * translationScale)));
        height += static_cast<qreal>(QFontMetrics{translationFont}.height());
    }

    return height;
}

void LyricScroller::layoutEmptyState()
{
    const QFontMetrics noticeMetrics{m_inactiveFont};
    const QFont pillFont = emptyStateHintFont(m_inactiveFont);
    const QFontMetrics pillMetrics{pillFont};

    const int noticeWidth = noticeMetrics.horizontalAdvance(QStringLiteral("未找到歌词"));
    const int pillWidth   = pillMetrics.horizontalAdvance(QStringLiteral("点击手动搜索")) + (EmptyPillPadX * 2);
    const int pillHeight  = pillMetrics.height() + (EmptyPillPadY * 2);

    const qreal totalWidth = noticeWidth + EmptyPillGap + pillWidth;
    const qreal left       = (width() - totalWidth) / 2.0;

    // A hint line's height above the centre: the pair sits where the bare notice used to sit, so the
    // empty state does not shift when the pill is added beside it.
    const qreal centreY = (height() / 2.0) - ((noticeMetrics.height() + 6) / 2.0);

    m_searchPillRect = QRectF{left + noticeWidth + EmptyPillGap, centreY - (pillHeight / 2.0),
                              static_cast<qreal>(pillWidth), static_cast<qreal>(pillHeight)};
}

void LyricScroller::rebuildLayout()
{
    m_rowTops.clear();
    m_rowHeights.clear();
    // A new width or face means every pre-shaped line is stale.
    m_staticTexts.clear();

    if(m_lines.empty() || !m_synchronised) {
        return;
    }

    m_rowTops.reserve(m_lines.size());
    m_rowHeights.reserve(m_lines.size());

    qreal top{0.0};
    const int maxWidth = width();

    for(int i{0}; i < m_lines.size(); ++i) {
        const QFont font   = fontForLine(i);
        const qreal height = std::max(wrappedHeight(m_lines.at(i), font, maxWidth, TranslationReduction),
                                      static_cast<qreal>(QFontMetrics{m_activeFont}.height()))
                           + static_cast<qreal>(LineGap);

        m_rowTops.push_back(top);
        m_rowHeights.push_back(height);
        top += height;
    }
}

qreal LyricScroller::lineCentre(int index) const
{
    if(index < 0 || index >= m_rowTops.size()) {
        return 0.0;
    }

    return m_rowTops.at(index) + (m_rowHeights.at(index) / 2.0);
}

int LyricScroller::indexAt(int y) const
{
    if(m_lines.empty() || m_rowTops.isEmpty()) {
        return -1;
    }

    const qreal contentY = static_cast<qreal>(y) - static_cast<qreal>(height()) / 2.0 + m_offset;

    int low{0};
    int high{static_cast<int>(m_rowTops.size()) - 1};
    int result{0};

    while(low <= high) {
        const int mid = (low + high) / 2;
        if(m_rowTops.at(mid) <= contentY) {
            result = mid;
            low    = mid + 1;
        }
        else {
            high = mid - 1;
        }
    }

    return std::clamp(result, 0, static_cast<int>(m_lines.size()) - 1);
}

void LyricScroller::setCurrentIndex(int index, bool animate)
{
    const int previous = m_current;

    if(index == m_current) {
        return;
    }

    m_current = index;

    if(!m_synchronised || m_current < 0) {
        m_animation->stop();
        m_offset = 0.0;
        rebuildLayout();
        update();
        return;
    }

    // The active line uses a larger face, so the rows around it grow: heights have to be recomputed
    // before the target offset is taken from the new layout.
    rebuildLayout();

    const qreal target = lineCentre(m_current);

    if(!animate) {
        m_animation->stop();
        m_offset = target;
        update();
        return;
    }

    const int distance = (previous >= 0) ? std::abs(m_current - previous) : 1;
    m_animation->stop();
    m_animation->setDuration(std::clamp(ScrollDuration + (distance - 1) * 45, MinScrollDuration, MaxScrollDuration));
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
        layoutEmptyState();

        const QFontMetrics noticeMetrics{m_inactiveFont};
        const QFont pillFont = emptyStateHintFont(m_inactiveFont);

        painter.setFont(m_inactiveFont);
        painter.setPen(withAlpha(colours.text, EmptyStateNotice));
        const QString notice  = QStringLiteral("未找到歌词");
        const int noticeWidth = noticeMetrics.horizontalAdvance(notice);
        const QRectF noticeRect{m_searchPillRect.left() - EmptyPillGap - noticeWidth, m_searchPillRect.top(),
                                static_cast<qreal>(noticeWidth), m_searchPillRect.height()};
        painter.drawText(noticeRect, Qt::AlignVCenter | Qt::AlignRight, notice);

        // The lookup lives on the notice itself: a track with no lyrics is exactly where someone wants
        // to be told that a search is one click away.
        painter.setPen(QPen{withAlpha(colours.text, m_searchHovered ? 96 : 46), 1});
        painter.setBrush(withAlpha(colours.text, m_searchHovered ? 52 : 30));
        const qreal pillRadius = m_searchPillRect.height() / 2.0;
        painter.drawRoundedRect(m_searchPillRect.adjusted(0.5, 0.5, -0.5, -0.5), pillRadius, pillRadius);

        painter.setFont(pillFont);
        painter.setPen(withAlpha(colours.text, m_searchHovered ? 255 : 232));
        painter.drawText(m_searchPillRect, Qt::AlignCenter, QStringLiteral("点击手动搜索"));

        painter.setFont(pillFont);
        painter.setPen(withAlpha(colours.text, EmptyStateHint));
        const QFontMetrics pillMetrics{pillFont};
        const QRectF hintRect{static_cast<qreal>(HorizontalPadding), m_searchPillRect.bottom() + 12,
                              static_cast<qreal>(width() - (HorizontalPadding * 2)),
                              static_cast<qreal>(pillMetrics.height())};
        painter.drawText(hintRect, Qt::AlignHCenter | Qt::AlignTop,
                         QStringLiteral("从 LRCLIB 在线歌词库查找，选定后保存为同名 .lrc 到歌曲目录"));
        return;
    }

    const int maxWidth = width() - HorizontalPadding * 2;
    if(maxWidth <= 0) {
        return;
    }

    if(!m_synchronised) {
        QString text;
        for(const LyricLine& line : std::as_const(m_lines)) {
            text += line.text;
            text += QLatin1Char('\n');
        }
        text = text.trimmed();

        // Plain lyrics have no timings, so they are drawn as one wrapped block rather than scrolled.
        const QFontMetrics metrics{m_inactiveFont};
        const QRect bounds = metrics.boundingRect(QRect{HorizontalPadding, 0, maxWidth, 100000},
                                                  Qt::AlignHCenter | Qt::TextWordWrap, text);

        painter.setFont(m_inactiveFont);
        painter.setPen(withAlpha(colours.text, 190));
        painter.drawText(
            QRect{HorizontalPadding, std::max(0, (height() - bounds.height()) / 2), maxWidth, bounds.height()},
            Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap, text);
        return;
    }

    const qreal centre = static_cast<qreal>(height()) / 2.0;

    // Only rows that intersect the widget are laid out, so a long file costs the same as a short one.
    int first{0};
    {
        int low{0};
        int high{static_cast<int>(m_rowTops.size()) - 1};
        const qreal top = m_offset - centre;
        while(low <= high) {
            const int mid = (low + high) / 2;
            if(m_rowTops.at(mid) + m_rowHeights.at(mid) < top) {
                low = mid + 1;
            }
            else {
                first = std::max(0, mid - 1);
                high  = mid - 1;
            }
        }
    }

    // The active line is filled in as it is sung, so it takes the accent rather than the plain text
    // colour. A theme whose accent sits too close to the surface falls back to the text ink, otherwise
    // the sung words would disappear into the page.
    const QColor activeInk = [&]() {
        QColor accent = colours.accent;
        if(std::abs(luminance(accent) - luminance(colours.window)) < 80) {
            return colours.text;
        }
        return accent;
    }();

    const auto drawTranslation = [&](const LyricLine& line, const QFont& baseFont, int alpha, bool active, qreal topY) {
        if(line.translation.isEmpty()) {
            return;
        }

        QFont translationFont{baseFont};
        translationFont.setPixelSize(
            std::max(9, qRound(static_cast<qreal>(baseFont.pixelSize()) * TranslationReduction)));

        const QString translation
            = QFontMetrics{translationFont}.elidedText(line.translation, Qt::ElideRight, maxWidth);

        painter.setFont(translationFont);
        painter.setPen(withAlpha(colours.text, active ? 190 : std::max(90, alpha - 40)));
        painter.drawText(
            QRectF{0.0, topY, static_cast<qreal>(width()), static_cast<qreal>(QFontMetrics{translationFont}.height())},
            Qt::AlignHCenter | Qt::AlignTop, translation);
    };

    for(int i{first}; i < m_lines.size(); ++i) {
        const qreal rowTop = m_rowTops.at(i) - m_offset + centre;

        if(rowTop > static_cast<qreal>(height())) {
            break;
        }
        if(rowTop + m_rowHeights.at(i) < 0.0) {
            continue;
        }

        const LyricLine& line = m_lines.at(i);
        const bool active     = i == m_current;
        const int distance    = std::abs(i - m_current);
        const QFont font      = fontForLine(i);

        int alpha = std::clamp(190 - distance * 20, 96, 190);
        if(!active && i == m_hovered) {
            alpha = std::min(alpha + 60, 232);
        }
        if(active) {
            alpha = 250;
        }

        QFont translationFont{font};
        translationFont.setPixelSize(std::max(9, qRound(static_cast<qreal>(font.pixelSize()) * TranslationReduction)));
        const qreal translationHeight
            = line.translation.isEmpty() ? 0.0 : static_cast<qreal>(QFontMetrics{translationFont}.height());

        if(!active) {
            // Only one line is being sung at a time, so every other row is shaped once per layout and
            // drawn as static text: scrolling then costs a blit per line instead of a full text layout.
            QStaticText& shaped = m_staticTexts[i];
            if(shaped.text() != line.text) {
                QTextOption option;
                option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
                option.setAlignment(Qt::AlignHCenter);
                shaped.setText(line.text);
                shaped.setTextFormat(Qt::PlainText);
                shaped.setTextOption(option);
                shaped.setTextWidth(maxWidth);
                shaped.prepare();
            }

            const qreal textHeight = shaped.size().height();
            const qreal y
                = rowTop + std::max(0.0, m_rowHeights.at(i) - LineGap - (textHeight + translationHeight)) / 2.0;

            painter.setFont(font);
            painter.setPen(withAlpha(colours.text, alpha));
            painter.drawStaticText(QPointF{HorizontalPadding, y}, shaped);
            drawTranslation(line, font, alpha, false, y + textHeight);
            continue;
        }

        QTextLayout layout{line.text, font};
        QTextOption option;
        option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        layout.setTextOption(option);

        layout.beginLayout();
        QVector<QTextLine> textLines;
        qreal textHeight{0.0};
        while(true) {
            QTextLine textLine = layout.createLine();
            if(!textLine.isValid()) {
                break;
            }
            textLine.setLineWidth(static_cast<qreal>(maxWidth));
            textLines.push_back(textLine);
            textHeight += textLine.height();
        }
        layout.endLayout();

        qreal y = rowTop + std::max(0.0, m_rowHeights.at(i) - LineGap - (textHeight + translationHeight)) / 2.0;

        const bool singleRow = textLines.size() == 1;

        for(QTextLine textLine : std::as_const(textLines)) {
            const qreal lineX = HorizontalPadding + (static_cast<qreal>(maxWidth) - textLine.naturalTextWidth()) / 2.0;
            textLine.setPosition(QPointF{lineX, y});
            y += textLine.height();
        }

        painter.save();
        painter.setPen(QColor{0, 0, 0, colours.lightPage() ? 40 : 70});
        painter.translate(0.0, 1.0);
        layout.draw(&painter, QPointF{0.0, 0.0});
        painter.restore();

        const bool wordSung = singleRow && !line.words.isEmpty() && m_position > 0;

        if(wordSung) {
            // A dim pass under the sung part keeps the unsung words readable while the sung ones light
            // up, which is what makes the line feel like it is being sung.
            painter.setPen(withAlpha(colours.text, 150));
            layout.draw(&painter, QPointF{0.0, 0.0});

            const QTextLine& textLine = textLines.front();
            const qreal lineX = HorizontalPadding + (static_cast<qreal>(maxWidth) - textLine.naturalTextWidth()) / 2.0;

            const QFontMetricsF metrics{font};
            qreal highlightWidth{0.0};
            for(const LyricWord& word : line.words) {
                if(word.time > m_position) {
                    break;
                }
                highlightWidth += metrics.horizontalAdvance(word.text);
            }

            if(highlightWidth > 0.0) {
                painter.save();
                painter.setClipRect(QRectF{lineX, rowTop, highlightWidth, textHeight + 2.0});
                painter.setPen(withAlpha(activeInk, 250));
                layout.draw(&painter, QPointF{0.0, 0.0});
                painter.restore();
            }
        }
        else {
            painter.setPen(withAlpha(activeInk, alpha));
            layout.draw(&painter, QPointF{0.0, 0.0});
        }

        drawTranslation(line, font, alpha, true, y);
    }
}

void LyricScroller::mousePressEvent(QMouseEvent* event)
{
    if(m_lines.empty() && event->button() == Qt::LeftButton && m_searchPillRect.contains(event->position())) {
        Q_EMIT onlineSearchRequested();
        event->accept();
        return;
    }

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
    if(m_lines.empty()) {
        const bool overPill = m_searchPillRect.contains(event->position());
        if(overPill != m_searchHovered) {
            m_searchHovered = overPill;
            setCursor(overPill ? Qt::PointingHandCursor : Qt::ArrowCursor);
            update();
        }
        QWidget::mouseMoveEvent(event);
        return;
    }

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

void LyricScroller::wheelEvent(QWheelEvent* event)
{
    if(!m_synchronised) {
        QWidget::wheelEvent(event);
        return;
    }

    int steps = event->angleDelta().y() / 120;
    if(steps == 0) {
        const int pixelDelta = event->pixelDelta().y();
        if(pixelDelta == 0) {
            QWidget::wheelEvent(event);
            return;
        }
        steps = pixelDelta > 0 ? 1 : -1;
    }

    const bool fine = event->modifiers().testFlag(Qt::ShiftModifier);
    Q_EMIT lyricsOffsetWheelRequested(steps, fine);
    event->accept();
}

void LyricScroller::contextMenuEvent(QContextMenuEvent* event)
{
    // Offered whatever the column currently shows: the lyrics on screen may be the wrong version, a
    // plain text file where a timed one exists, or too sparse to follow.
    QMenu menu{this};
    QAction* search = menu.addAction(m_lines.empty() ? QStringLiteral("搜索在线歌词") : QStringLiteral("重新搜索歌词"));

    if(menu.exec(event->globalPos()) == search) {
        Q_EMIT onlineSearchRequested();
    }

    event->accept();
}

void LyricScroller::leaveEvent(QEvent* event)
{
    m_hovered = -1;
    if(m_searchHovered) {
        m_searchHovered = false;
        unsetCursor();
    }
    update();
    QWidget::leaveEvent(event);
}

void LyricScroller::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);

    // Keep the active line centred after a resize instead of animating from a stale offset.
    m_animation->stop();
    rebuildLayout();
    if(m_synchronised && m_current >= 0) {
        m_offset = lineCentre(m_current);
    }
}

} // namespace Fooyin::NowPlaying

#include "moc_lyricscroller.cpp"
