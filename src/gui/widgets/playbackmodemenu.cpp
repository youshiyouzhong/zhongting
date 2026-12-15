/*
 * Fooyin
 * Copyright © 2024, Luke Taylor <luket@pm.me>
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

#include "gui/widgets/playbackmodemenu.h"

#include <QApplication>
#include <QHideEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QScreen>

#include <algorithm>
#include <array>
#include <cmath>

namespace {
constexpr double Pi       = 3.14159265358979323846;
constexpr int CardWidth   = 236;
constexpr int RowHeight   = 50;
constexpr int RowCount    = 4;
constexpr int ArrowHeight = 11;
constexpr int CardRadius  = 16;
constexpr int IconSize    = 24;
constexpr int IconLeft    = 28;
constexpr int TextLeft    = 68;
constexpr int TextMargin  = 26;

// Mode of each row, in display order.
constexpr std::array<Fooyin::Playlist::PlayModes, RowCount> RowModes{
    Fooyin::Playlist::ShuffleTracks,
    Fooyin::Playlist::Default,
    Fooyin::Playlist::RepeatTrack,
    Fooyin::Playlist::RepeatPlaylist,
};

//! Maps the free combination of repeat and shuffle flags onto the single card entry for it.
int rowForPlayMode(Fooyin::Playlist::PlayModes mode)
{
    if(mode & (Fooyin::Playlist::ShuffleTracks | Fooyin::Playlist::ShuffleAlbums | Fooyin::Playlist::Random)) {
        return 0;
    }
    if(mode & Fooyin::Playlist::RepeatTrack) {
        return 2;
    }
    if(mode & (Fooyin::Playlist::RepeatPlaylist | Fooyin::Playlist::RepeatAlbum)) {
        return 3;
    }
    return 1;
}

void drawArrowHead(QPainter& painter, const QPointF& tip, double angleDegrees)
{
    // Two short strokes leaving the tip, forming the head of an arrow pointing along @p angleDegrees.
    static constexpr double Length     = 5.6;
    static constexpr double SpreadFrom = 150.0;
    static constexpr double SpreadTo   = 210.0;

    for(const double spread : {SpreadFrom, SpreadTo}) {
        const double radians = (angleDegrees + spread) * Pi / 180.0;
        painter.drawLine(tip, tip + QPointF{Length * std::cos(radians), Length * std::sin(radians)});
    }
}

void drawShuffleIcon(QPainter& painter)
{
    QPainterPath upper;
    upper.moveTo(3.5, 7.0);
    upper.cubicTo(10.5, 7.0, 13.5, 17.0, 20.0, 17.0);
    painter.drawPath(upper);
    drawArrowHead(painter, QPointF{20.0, 17.0}, 42.0);

    QPainterPath lower;
    lower.moveTo(3.5, 17.0);
    lower.cubicTo(10.5, 17.0, 13.5, 7.0, 20.0, 7.0);
    painter.drawPath(lower);
    drawArrowHead(painter, QPointF{20.0, 7.0}, -42.0);
}

void drawSequentialIcon(QPainter& painter)
{
    painter.drawLine(QPointF{3.5, 12.0}, QPointF{17.0, 12.0});
    drawArrowHead(painter, QPointF{17.0, 12.0}, 0.0);
    painter.drawLine(QPointF{20.5, 7.0}, QPointF{20.5, 17.0});
}

void drawRepeatTrackIcon(QPainter& painter)
{
    const QRectF loop{4.0, 5.0, 16.0, 14.0};
    painter.drawRoundedRect(loop, 4.0, 4.0);

    QFont digitFont = painter.font();
    digitFont.setPixelSize(9);
    digitFont.setBold(true);
    painter.setFont(digitFont);
    painter.drawText(loop, Qt::AlignCenter, QStringLiteral("1"));
}

void drawRepeatIcon(QPainter& painter)
{
    painter.drawLine(QPointF{7.0, 5.0}, QPointF{15.5, 5.0});
    QPainterPath loop;
    loop.moveTo(15.5, 5.0);
    loop.lineTo(20.0, 5.0);
    loop.lineTo(20.0, 19.0);
    loop.lineTo(4.0, 19.0);
    loop.lineTo(4.0, 5.0);
    loop.lineTo(11.0, 5.0);
    painter.drawPath(loop);
    drawArrowHead(painter, QPointF{15.5, 5.0}, 0.0);
}

void paintModeIcon(QPainter& painter, int row, const QRectF& box, const QColor& colour)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.translate(box.topLeft());
    painter.scale(box.width() / 24.0, box.height() / 24.0);

    QPen pen{colour};
    // The glyphs sit beside filled transport icons, so the strokes need the same visual weight.
    pen.setWidthF(2.6);
    painter.setPen(pen);
    painter.setBrush(Qt::NoBrush);

    switch(row) {
        case 0:
            drawShuffleIcon(painter);
            break;
        case 2:
            drawRepeatTrackIcon(painter);
            break;
        case 3:
            drawRepeatIcon(painter);
            break;
        default:
            drawSequentialIcon(painter);
            break;
    }

    painter.restore();
}
} // namespace

namespace Fooyin {
PlaybackModeMenu::PlaybackModeMenu(QWidget* parent)
    : QWidget{parent}
    , m_mode{Playlist::Default}
    , m_labels{tr("随机播放"), tr("顺序播放"), tr("单曲循环"), tr("列表循环")}
    , m_hoverRow{-1}
    , m_arrowCentre{CardWidth / 2}

{
    setWindowFlags(Qt::Popup | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
    setAttribute(Qt::WA_TranslucentBackground);
    setMouseTracking(true);
    setFixedSize(CardWidth, RowCount * RowHeight + ArrowHeight);
}

PlaybackModeMenu::~PlaybackModeMenu() = default;

QIcon PlaybackModeMenu::modeIcon(Playlist::PlayModes mode, const QPalette& palette)
{
    const int row    = rowForPlayMode(mode);
    const QColor ink = palette.color(QPalette::Active, QPalette::WindowText);

    QIcon icon;
    for(const int size : {16, 20, 24, 32, 48, 64}) {
        const int pixels = size * (qApp->devicePixelRatio() > 1.0 ? 2 : 1);
        QPixmap pixmap{pixels, pixels};
        pixmap.setDevicePixelRatio(pixels / static_cast<double>(size));
        pixmap.fill(Qt::transparent);

        QPainter painter{&pixmap};
        paintModeIcon(painter, row, QRectF{0, 0, static_cast<double>(size), static_cast<double>(size)}, ink);
        painter.end();

        icon.addPixmap(pixmap);
    }

    return icon;
}

void PlaybackModeMenu::setPlayMode(Playlist::PlayModes mode)
{
    m_mode = mode;
    update();
}

void PlaybackModeMenu::showAbove(QWidget* anchor)
{
    if(!anchor) {
        return;
    }

    const QPoint anchorTopLeft = anchor->mapToGlobal(QPoint{0, 0});
    const int anchorCentreX    = anchorTopLeft.x() + anchor->width() / 2;

    int x = anchorCentreX - width() / 2;
    int y = anchorTopLeft.y() - height() + ArrowHeight - 6;

    if(const QScreen* screen = anchor->screen()) {
        const QRect available = screen->availableGeometry();
        x                     = std::clamp(x, available.left() + 4, available.right() - width() - 4);
        y                     = std::max(y, available.top() + 4);
    }

    m_arrowCentre = std::clamp(anchorCentreX - x, CardRadius + 10, width() - CardRadius - 10);

    move(x, y);
    show();
    raise();

    // Every click outside the card dismisses it, including one on the button that opened it. The card is a
    // popup, so Qt would normally close it too, but the page underneath handles its own grabs and the
    // dismissal is enforced here instead of relying on that.
    qApp->installEventFilter(this);
}

void PlaybackModeMenu::hideEvent(QHideEvent* event)
{
    qApp->removeEventFilter(this);
    QWidget::hideEvent(event);
}

bool PlaybackModeMenu::eventFilter(QObject* watched, QEvent* event)
{
    if(!isVisible()) {
        return QWidget::eventFilter(watched, event);
    }

    if(event->type() == QEvent::MouseButtonPress || event->type() == QEvent::NonClientAreaMouseButtonPress) {
        const auto* mouseEvent = static_cast<QMouseEvent*>(event);

        if(!rect().contains(mapFromGlobal(mouseEvent->globalPosition().toPoint()))) {
            close();
            // Swallowing the press keeps the click off the widget underneath, which also stops the button
            // from simply reopening the card on the same click.
            return true;
        }
    }

    return QWidget::eventFilter(watched, event);
}

void PlaybackModeMenu::paintEvent(QPaintEvent* event)
{
    Q_UNUSED(event)

    QPainter painter{this};
    painter.setRenderHint(QPainter::Antialiasing, true);

    const QRectF card{0.0, 0.0, static_cast<double>(width()), static_cast<double>(height() - ArrowHeight)};
    const double arrowHalf{9.0};

    // Soft shadow, drawn as a few growing rounded rects underneath the card.
    for(int i{6}; i > 0; --i) {
        const QColor shadow{0, 0, 0, 6};
        painter.setPen(Qt::NoPen);
        painter.setBrush(shadow);
        painter.drawRoundedRect(card.adjusted(-i, -i + 2, i, i + 2), CardRadius + i, CardRadius + i);
    }

    QPainterPath shape;
    shape.addRoundedRect(card, CardRadius, CardRadius);
    QPainterPath pointer;
    pointer.moveTo(m_arrowCentre - arrowHalf, card.bottom());
    pointer.lineTo(m_arrowCentre + arrowHalf, card.bottom());
    pointer.lineTo(m_arrowCentre, card.bottom() + ArrowHeight);
    pointer.closeSubpath();
    shape = shape.united(pointer);

    const QColor surface = palette().color(QPalette::Active, QPalette::Base);
    const QColor border  = palette().color(QPalette::Active, QPalette::Midlight);
    const QColor text    = palette().color(QPalette::Active, QPalette::WindowText);
    const QColor accent  = palette().color(QPalette::Active, QPalette::Highlight);

    painter.setPen(Qt::NoPen);
    painter.setBrush(surface);
    painter.drawPath(shape);

    QPen borderPen{border};
    borderPen.setWidthF(1.0);
    painter.setPen(borderPen);
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(shape);

    const int activeRow = rowForPlayMode(m_mode);

    for(int row{0}; row < RowCount; ++row) {
        const QRectF rowRect{6.0, row * RowHeight + 3.0, width() - 12.0, RowHeight - 6.0};

        if(row == m_hoverRow) {
            QColor hover = surface;
            hover        = (palette().color(QPalette::Active, QPalette::Window).lightness() < 128) ? hover.lighter(140)
                                                                                                   : hover.darker(104);
            painter.setPen(Qt::NoPen);
            painter.setBrush(hover);
            painter.drawRoundedRect(rowRect, 10.0, 10.0);
        }

        const bool active = row == activeRow;
        const QColor ink  = active ? accent : text;

        const QRectF iconBox{static_cast<qreal>(IconLeft),
                             static_cast<qreal>(row * RowHeight) + (RowHeight - IconSize) / 2.0,
                             static_cast<qreal>(IconSize), static_cast<qreal>(IconSize)};
        paintModeIcon(painter, row, iconBox, ink);

        QFont labelFont = font();
        labelFont.setPixelSize(15);
        labelFont.setBold(active);
        painter.setFont(labelFont);
        painter.setPen(ink);
        painter.drawText(QRectF{static_cast<qreal>(TextLeft), static_cast<qreal>(row * RowHeight),
                                static_cast<qreal>(width() - TextLeft - TextMargin), static_cast<qreal>(RowHeight)},
                         Qt::AlignVCenter | Qt::AlignLeft, m_labels.at(row));

        if(row < RowCount - 1) {
            QColor divider = text;
            divider.setAlpha(28);
            painter.setPen(QPen{divider, 1.0});
            painter.drawLine(
                QPointF{static_cast<qreal>(TextLeft), static_cast<qreal>((row + 1) * RowHeight)},
                QPointF{static_cast<qreal>(width() - TextMargin), static_cast<qreal>((row + 1) * RowHeight)});
        }
    }
}

int PlaybackModeMenu::rowAt(int y) const
{
    if(y < 0 || y >= RowCount * RowHeight) {
        return -1;
    }
    return y / RowHeight;
}

void PlaybackModeMenu::mouseMoveEvent(QMouseEvent* event)
{
    const int row = rowAt(static_cast<int>(event->position().y()));
    if(row != m_hoverRow) {
        m_hoverRow = row;
        update();
    }
}

void PlaybackModeMenu::mousePressEvent(QMouseEvent* event)
{
    Q_UNUSED(event)
    // Closing on release lets the click land on the row rather than dismissing the popup.
}

void PlaybackModeMenu::mouseReleaseEvent(QMouseEvent* event)
{
    const int row = rowAt(static_cast<int>(event->position().y()));
    if(row >= 0) {
        Q_EMIT modeSelected(RowModes.at(row));
        close();
    }
}

void PlaybackModeMenu::leaveEvent(QEvent* event)
{
    Q_UNUSED(event)
    if(m_hoverRow != -1) {
        m_hoverRow = -1;
        update();
    }
}

void PlaybackModeMenu::keyPressEvent(QKeyEvent* event)
{
    if(event->key() == Qt::Key_Escape) {
        close();
        return;
    }
    QWidget::keyPressEvent(event);
}
} // namespace Fooyin

#include "gui/widgets/moc_playbackmodemenu.cpp"
