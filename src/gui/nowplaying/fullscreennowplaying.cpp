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

#include "fullscreennowplaying.h"

#include "artwork/artworkfinder.h"
#include "artwork/sources/artworksource.h"
#include "artworksearchdialog.h"
#include "glasstip.h"
#include "lyricscroller.h"
#include "lyricsparser.h"
#include "lyricssearchdialog.h"
#include "pagecolours.h"
#include "trackinfodialog.h"

#include <core/coresettings.h>
#include <core/library/musiclibrary.h>
#include <core/player/playercontroller.h>
#include <core/playlist/playlist.h>
#include <core/playlist/playlisthandler.h>
#include <gui/coverprovider.h>
#include <gui/coverrepository.h>
#include <gui/guiconstants.h>
#include <gui/iconloader.h>
#include <gui/internalguisettings.h>
#include <gui/widgets/playbackmodemenu.h>
#include <gui/widgets/slider.h>
#include <utils/settings/settingsmanager.h>

#include <QAbstractAnimation>
#include <QAbstractItemView>
#include <QAction>
#include <QApplication>
#include <QBrush>
#include <QCloseEvent>
#include <QCryptographicHash>
#include <QDialog>
#include <QDir>
#include <QEasingCurve>
#include <QEventLoop>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QFontMetrics>
#include <QFrame>
#include <QFutureWatcher>
#include <QGradient>
#include <QGraphicsOpacityEffect>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QIcon>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMimeDatabase>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>
#include <QParallelAnimationGroup>
#include <QPen>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QRandomGenerator>
#include <QResizeEvent>
#include <QScreen>
#include <QSettings>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QStyle>
#include <QStyleOptionViewItem>
#include <QStyledItemDelegate>
#include <QThread>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QVariantAnimation>
#include <QWheelEvent>
#include <QWindow>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <utility>

namespace Fooyin::NowPlaying {
namespace {
constexpr int SeekStepMs        = 5000;
constexpr int SeekFineStepMs    = 1000;
constexpr int VolumeStep        = 5;
constexpr int LyricOffsetStepMs = 50;
// The confirmation bar waits for the wheel to settle; every further notch restarts the wait.
constexpr int LyricOffsetConfirmDelayMs = 900;
// Long enough to read as the page folding back into the artwork, short enough not to feel slow
constexpr int CollapseDurationMs = 320;

// Tag writes are refused while the engine still holds the file, and stopping playback only starts
// closing it, so a rename retries briefly instead of failing on the first attempt.
constexpr int WriteAttempts        = 12;
constexpr int WriteRetryIntervalMs = 150;

QString lyricOffsetLabel(int offset)
{
    if(offset == 0) {
        return QStringLiteral("0 ms");
    }
    return QStringLiteral("%1%2 ms").arg(offset > 0 ? QStringLiteral("+") : QString{}).arg(offset);
}

// The title strip stays out of the way while the pointer rests and comes back on any input. The transport
// strip is exempt: it is the page's controls and never leaves the screen.
constexpr int IdleHideMs   = 3200;
constexpr int ChromeFadeMs = 260;

// Controls keep their hint on themselves, so one property both feeds the glass pill and survives the
// hint text changing with the control's state.
constexpr auto ControlTipProperty = "ztControlTip";

/*! True when both paths resolve to the same file, including the case-only difference a case-insensitive
 *  filesystem reports as two different names. */
bool samePhysicalFile(const QString& first, const QString& second)
{
    const QFileInfo firstInfo{first};
    const QFileInfo secondInfo{second};
    if(!firstInfo.exists() || !secondInfo.exists()) {
        return false;
    }

    const QString firstPath  = firstInfo.canonicalFilePath();
    const QString secondPath = secondInfo.canonicalFilePath();
    return !firstPath.isEmpty() && firstPath == secondPath;
}

/*! Moves @p source to @p target, retrying briefly because the engine releases the file on its own thread.
 *  A case-only rename goes through a temporary name, since the target already exists on case-insensitive
 *  filesystems and a direct rename would either fail or delete the source. */
bool renameTrackFile(const QString& source, const QString& target, QString* error)
{
    if(!QFileInfo::exists(source)) {
        *error = QStringLiteral("源文件不存在");
        return false;
    }

    if(samePhysicalFile(source, target)) {
        QString temp = source + QStringLiteral(".zt-rename-tmp");
        while(QFileInfo::exists(temp)) {
            temp += u'x';
        }

        QFile file{source};
        if(!file.rename(temp)) {
            *error = file.errorString();
            return false;
        }

        QFile moved{temp};
        if(!moved.rename(target)) {
            const QString message = moved.errorString();
            QFile::rename(temp, source);
            *error = message;
            return false;
        }

        return true;
    }

    if(QFileInfo::exists(target)) {
        *error = QStringLiteral("目标文件已存在");
        return false;
    }

    QString lastError;
    for(int attempt{0}; attempt < 24; ++attempt) {
        QFile file{source};
        if(file.rename(target)) {
            error->clear();
            return true;
        }

        lastError = file.errorString();
        if(attempt + 1 < 24) {
            QThread::msleep(50);
            QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
        }
    }

    *error = lastError;
    return false;
}

constexpr int TrackPanelMinWidth    = 260;
constexpr int TrackPanelMaxWidth    = 420;
constexpr int TrackPanelShare       = 26; // percent of the window width
constexpr int TrackPanelInset       = 12;
constexpr int TrackPanelDuration    = 220;
constexpr int TrackRowHeight        = 56;
constexpr int TrackListButtonSize   = 44;
constexpr int TrackListButtonMargin = 38;
constexpr int TransportButtonSize   = 48;
constexpr int TransportSpacing      = 16;

/*!
 * Side of the square the artwork is resampled to before the accent is read. Small enough to stay cheap,
 * large enough that a hundred-pixel logo still shows up as a family of its own.
 */
constexpr int AccentSampleSide = 96;
/*! Hue families the accent is chosen from: one bin every fifteen degrees. */
constexpr int AccentBinCount = 24;
/*! Pixels darker than this carry no usable hue and are ignored. */
constexpr float AccentMinValue = 0.10F;
/*! Below this saturation a pixel is paper, smoke or shadow rather than a colour. */
constexpr float AccentNeutralSaturation = 0.16F;
/*! Skin tones still vote, but quietly: a face covers most portraits without being what the sleeve reads as. */
constexpr double SkinVividPenalty = 0.30;
constexpr double SkinAreaPenalty  = 0.45;
/*! A vivid family must cover this share of the coloured pixels before it may decide the accent. */
constexpr double VividMinCoverage = 0.04;
/*! On pale artwork, a coloured detail smaller than this share of the cover is not worth the accent. */
constexpr double PaleChromaticShare = 0.06;
/*!
 * A grey average below this saturation has no hue to read: any hue it reports is rounding noise, so it
 * must not be lifted into a tint. Same threshold the colour ladder in pagecolours.h uses.
 */
constexpr float AccentNeutralHue = 0.06F;
/*! The chrome rim used when the artwork carries no colour at all, so the pressing stays a silver disc. */
const QColor AccentChrome{206, 208, 218};
/*!
 * Mean brightness (0-255) below which a sleeve reads as dark, and its pressing is pressed as a dark
 * vinyl rather than as the white vinyl a light page otherwise uses. A black sleeve on a white deck is a
 * real record on a real platter, which is how an album that looks black should turn out.
 */
constexpr double PressDarkLuma = 100.0;

/*!
 * Identity of the artwork query for a track: an album is one lookup, and a track without an album tag
 * falls back to its title so a single release still gets a cover.
 */
QString artworkLookupKey(const Track& track)
{
    const QString artist = track.artist().trimmed().toCaseFolded();
    const QString album  = track.album().trimmed().toCaseFolded();

    if(!album.isEmpty()) {
        return artist + QLatin1Char('\n') + album;
    }

    return artist + QLatin1Char('\n') + track.title().trimmed().toCaseFolded();
}

/*!
 * The page's last frame, carried back to the artwork by a frameless overlay.
 *
 * The full screen window itself cannot shrink: it is maximised or full screen, and an animated geometry
 * needs a normal window. Copying the page into an overlay keeps the effect smooth, leaves the main window
 * visible underneath, and never touches the state of the live window.
 */
class CollapseSnapshot : public QWidget
{
public:
    explicit CollapseSnapshot(QPixmap snapshot, QWidget* parent = nullptr)
        : QWidget{parent, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint}
        , m_snapshot{std::move(snapshot)}
    {
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_ShowWithoutActivating);
    }

    /*! Fades the painted frame. Qt's window opacity does not apply to translucent windows on Windows,
     *  so the fade is drawn instead of relying on the window itself. */
    void setContentOpacity(qreal opacity)
    {
        m_contentOpacity = opacity;
        update();
    }

protected:
    void paintEvent(QPaintEvent* /*event*/) override
    {
        QPainter painter{this};
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.setOpacity(m_contentOpacity);
        painter.drawPixmap(rect(), m_snapshot, m_snapshot.rect());
    }

private:
    QPixmap m_snapshot;
    qreal m_contentOpacity{1.0};
};

/*!
 * Frameless viewer for the artwork at full size: any click or Escape dismisses it, since the page only
 * needs to be looked at.
 */
class CoverLightbox : public QDialog
{
public:
    using QDialog::QDialog;

protected:
    void mousePressEvent(QMouseEvent* event) override
    {
        QDialog::mousePressEvent(event);
        if(event->button() == Qt::LeftButton) {
            accept();
        }
    }
};

/*!
 * Two line list rows: title on top, artist below, duration trailing right.
 *
 * A plain single line delegate cannot show both title and artist, and the row height has to stay
 * fixed so the list keeps uniform item sizes for fast scrolling.
 */
class TrackRowDelegate : public QStyledItemDelegate
{
public:
    enum Roles
    {
        ArtistRole = Qt::UserRole,
        DurationRole,
        PlayingRole,
        FilepathRole,
    };

    explicit TrackRowDelegate(QObject* parent, int rowHeight, qreal fontScale)
        : QStyledItemDelegate{parent}
        , m_rowHeight{rowHeight}
        , m_fontScale{fontScale}
    { }

    void setRowHeight(int rowHeight)
    {
        m_rowHeight = rowHeight;
    }

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);

        const QRect row      = option.rect.adjusted(1, 1, -1, -1);
        const bool isPlaying = index.data(PlayingRole).toBool();
        const auto colours   = pageColours();

        if(option.state & QStyle::State_Selected) {
            painter->fillRect(row, withAlpha(colours.accent, 62));
        }
        else if(option.state & QStyle::State_MouseOver) {
            painter->fillRect(row, withAlpha(colours.text, 22));
        }
        else if(isPlaying) {
            painter->fillRect(row, withAlpha(colours.text, 12));
        }

        QFont titleFont{option.font};
        titleFont.setPixelSize(std::max(12, qRound(14 * m_fontScale)));
        titleFont.setWeight(isPlaying ? QFont::DemiBold : QFont::Normal);

        QFont metaFont{option.font};
        metaFont.setPixelSize(std::max(10, qRound(12 * m_fontScale)));

        const QFontMetrics titleMetrics{titleFont};
        const QFontMetrics metaMetrics{metaFont};

        const QString duration  = index.data(DurationRole).toString();
        const int durationWidth = metaMetrics.horizontalAdvance(duration) + 10;
        const int textLeft      = row.left() + 12;
        const int textRight     = row.right() - 12;
        const int textWidth     = std::max(60, textRight - textLeft - durationWidth);
        const int textHeight    = titleMetrics.height() + metaMetrics.height() + 2;
        const int textTop       = row.top() + ((row.height() - textHeight) / 2);

        painter->setFont(titleFont);
        painter->setPen(withAlpha(colours.text, isPlaying ? 246 : 228));
        painter->drawText(QRect{textLeft, textTop, textWidth, titleMetrics.height()}, Qt::AlignLeft | Qt::AlignVCenter,
                          titleMetrics.elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideRight, textWidth));

        painter->setFont(metaFont);
        painter->setPen(withAlpha(colours.text, isPlaying ? 158 : 126));

        QString meta = index.data(ArtistRole).toString();
        if(meta.isEmpty()) {
            meta = QStringLiteral("未知艺术家");
        }
        if(isPlaying) {
            meta = QStringLiteral("正在播放 · %1").arg(meta);
        }

        painter->drawText(QRect{textLeft, textTop + titleMetrics.height() + 1, textWidth, metaMetrics.height()},
                          Qt::AlignLeft | Qt::AlignVCenter, metaMetrics.elidedText(meta, Qt::ElideRight, textWidth));

        if(!duration.isEmpty()) {
            painter->setPen(withAlpha(colours.text, 110));
            painter->drawText(QRect{textRight - durationWidth, row.top(), durationWidth, row.height()},
                              Qt::AlignRight | Qt::AlignVCenter, duration);
        }

        painter->restore();
    }

    [[nodiscard]] QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
        Q_UNUSED(option)
        Q_UNUSED(index)
        return {0, m_rowHeight};
    }

private:
    int m_rowHeight;
    qreal m_fontScale;
};

/*!
 * Window control glyphs are drawn rather than taken from the icon theme: a full screen surface has
 * no title bar, and the theme in use has no minimise or maximise shapes.
 */
enum class WindowGlyph : uint8_t
{
    FullScreen,
    ChevronDown,
};

QPixmap windowGlyphPixmap(WindowGlyph glyph, int size, const QColor& colour)
{
    QPixmap pixmap{size, size};
    pixmap.fill(Qt::transparent);

    QPainter painter{&pixmap};
    painter.setRenderHint(QPainter::Antialiasing);

    QPen pen{withAlpha(colour, 234)};
    pen.setWidthF(std::max(1.2, static_cast<qreal>(size) / 14.0));
    pen.setCapStyle(Qt::RoundCap);
    pen.setJoinStyle(Qt::RoundJoin);
    painter.setPen(pen);

    const auto extent = static_cast<qreal>(size);
    const qreal inset = extent * 0.30;
    const QRectF box{inset, inset, extent - (2 * inset), extent - (2 * inset)};

    switch(glyph) {
        case WindowGlyph::FullScreen: {
            const qreal arm = box.width() * 0.42;

            painter.drawLine(QPointF{box.left(), box.top()}, QPointF{box.left() + arm, box.top()});
            painter.drawLine(QPointF{box.left(), box.top()}, QPointF{box.left(), box.top() + arm});

            painter.drawLine(QPointF{box.right() - arm, box.top()}, QPointF{box.right(), box.top()});
            painter.drawLine(QPointF{box.right(), box.top()}, QPointF{box.right(), box.top() + arm});

            painter.drawLine(QPointF{box.left(), box.bottom()}, QPointF{box.left() + arm, box.bottom()});
            painter.drawLine(QPointF{box.left(), box.bottom() - arm}, QPointF{box.left(), box.bottom()});

            painter.drawLine(QPointF{box.right() - arm, box.bottom()}, QPointF{box.right(), box.bottom()});
            painter.drawLine(QPointF{box.right(), box.bottom() - arm}, QPointF{box.right(), box.bottom()});
            break;
        }
        case WindowGlyph::ChevronDown: {
            // A plain chevron: a down arrow with a stem reads as a download button.
            const QRectF chevron{box.left(), box.top() + (box.height() * 0.16), box.width(), box.height() * 0.68};
            painter.drawLine(QPointF{chevron.left(), chevron.top()}, QPointF{chevron.center().x(), chevron.bottom()});
            painter.drawLine(QPointF{chevron.center().x(), chevron.bottom()}, QPointF{chevron.right(), chevron.top()});
            break;
        }
    }

    return pixmap;
}

QIcon windowGlyphIcon(WindowGlyph glyph, const QColor& colour)
{
    QIcon icon;

    for(const int size : {16, 20, 24, 32, 48}) {
        icon.addPixmap(windowGlyphPixmap(glyph, size, colour));
    }

    return icon;
}
} // namespace

namespace {
// 30 fps: the pressing turns once every eight seconds, so a frame is only ~1.5 degrees apart and the
// motion still reads as continuous. Halving the tick rate halves the raster work of the page, which is
// the bulk of what the window costs while a track plays.
constexpr int SpinTickMs = 33;

/*!
 * Geometry of the deck, the platter and the tonearm, shared by the cached body render and the
 * animated passes so both agree pixel for pixel.
 */
struct TurntableGeometry
{
    QRectF plate;
    QRectF panel;
    QPointF platterCenter;
    QPointF discCenter;
    qreal plateSide{0.0};
    qreal plateRadius{0.0};
    qreal panelRadius{0.0};
    qreal platterRadius{0.0};
    qreal discDia{0.0};
    qreal discRadius{0.0};
    qreal labelDia{0.0};
};

TurntableGeometry turntableGeometry(const QRectF& area)
{
    const qreal side = std::min(area.width(), area.height());

    TurntableGeometry geometry;
    geometry.plateSide   = side * 0.90;
    geometry.plateRadius = geometry.plateSide * 0.052;
    geometry.plate       = QRectF{area.center().x() - (geometry.plateSide / 2.0),
                                  area.center().y() - (geometry.plateSide / 2.0) + (side * 0.028), geometry.plateSide,
                                  geometry.plateSide};

    // The glass panel is inset into the bezel, which is what gives the deck a visible edge. The inset
    // is wide enough that the bezel reads as a solid machined ring, not as a second outline.
    const qreal inset      = geometry.plateSide * 0.028;
    geometry.panel         = geometry.plate.adjusted(inset, inset, -inset, -inset);
    geometry.panelRadius   = geometry.plateSide * 0.024;
    geometry.platterCenter = geometry.panel.center();
    geometry.platterRadius = geometry.plateSide * 0.362;
    geometry.discDia       = geometry.plateSide * 0.660;
    geometry.discRadius    = geometry.discDia / 2.0;
    geometry.discCenter    = geometry.platterCenter;
    // The artwork covers most of the pressing, so the whole record visibly turns.
    geometry.labelDia = geometry.discDia * 0.70;

    return geometry;
}

QPointF tonearmHub(const TurntableGeometry& geometry)
{
    // High and inboard on the panel, so the beam and its counterweight stay over the deck. The pivot
    // sits clear of the platter by more than the head is wide, which is what lets the parked arm hang
    // beside the pressing instead of touching it.
    return QPointF{geometry.panel.right() - (geometry.plateSide * 0.074),
                   geometry.panel.top() + (geometry.plateSide * 0.170)};
}

/*!
 * Tone for the pickup, taken as the opposite of the glass deck: a dark body swallows a dark beam, so
 * the arm is drawn in the inverse of the deck colour and stays legible over it.
 */
QColor tonearmContrast()
{
    return pageColours().onDeck;
}

QPointF tonearmTarget(const TurntableGeometry& geometry)
{
    // Half way between the label edge and the outer edge of the pressing.
    const qreal labelR    = geometry.labelDia / 2.0;
    const qreal grooveMid = labelR + ((geometry.discRadius - labelR) * 0.5);

    // The pickup rests in the lower right of the pressing. With the pivot high on the right of the
    // deck, that is the spot where the beam still runs almost along the groove the record drags past
    // it, so the head follows the surface instead of bracing into the oncoming grooves.
    constexpr qreal Pi       = 3.14159265358979323846;
    const qreal contactAngle = (25.0 * Pi) / 180.0;

    return QPointF{geometry.discCenter.x() + (grooveMid * std::cos(contactAngle)),
                   geometry.discCenter.y() + (grooveMid * std::sin(contactAngle))};
}

/*!
 * Vinyl tone carrying the hue of the artwork. The band between the label and the rim is the largest
 * surface of the pressing, so it is pulled towards the cover colour and only darkened to a pressing
 * level, which keeps the record in the same family as the artwork without losing the vinyl depth.
 */
QColor vinylTone(const QColor& accent, qreal value)
{
    float hue{0.0F};
    float saturation{0.0F};
    float brightness{0.0F};
    accent.getHsvF(&hue, &saturation, &brightness);

    QColor tone;
    const qreal saturationFloor = (saturation < AccentNeutralHue) ? 0.0 : 0.24;
    tone.setHsvF(hue, std::clamp(saturation, static_cast<float>(saturationFloor), 0.86F), value);
    return tone;
}

/*!
 * Film grain for the glass panel, built once and tiled as a texture brush.
 */
QBrush glassGrain()
{
    static QPixmap grain;

    if(grain.isNull()) {
        grain = QPixmap{96, 96};
        grain.fill(Qt::transparent);

        QPainter painter{&grain};
        QRandomGenerator random{0x5EED1234U};

        painter.setPen(Qt::NoPen);
        for(int dot{0}; dot < 900; ++dot) {
            const int x     = static_cast<int>(random.bounded(96));
            const int y     = static_cast<int>(random.bounded(96));
            const int alpha = static_cast<int>(random.bounded(1, 4));

            painter.setBrush(QColor{255, 255, 255, alpha});
            painter.drawRect(x, y, 1, 1);
        }
    }

    return QBrush{grain};
}

/*!
 * Margin painted around the label overlay: wide enough for the rim shadow and for the stroke of a pale
 * pressing, so neither is clipped by the cached pixmap.
 */
qreal labelOverlayPad(qreal side)
{
    return std::max(6.0, side * 0.014);
}
} // namespace

Turntable::Turntable(QWidget* parent)
    : QWidget{parent}
    , m_accent{QColor{236, 130, 124}}
    , m_recordSide{0.0}
    , m_spinTimer{new QTimer{this}}
    , m_armAnimation{new QVariantAnimation{this}}
    , m_angle{0.0}
    , m_spinVelocity{0.0}
    , m_armDrop{0.0}
    , m_playing{false}
{
    // The artwork answers the pointer now, so it cannot stay a click-through surface: a click
    // toggles playback and a right click opens the artwork menu. No tooltip is attached here: the page
    // covers nearly every pixel, so a native hint would follow the pointer all over the window.
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    m_spinTimer->setInterval(SpinTickMs);
    // A frame of rotation is 33 ms apart, so the coarse timer is accurate enough. A precise timer would
    // raise the system timer resolution to 1 ms while the page is open and cost power for nothing.
    m_spinTimer->setTimerType(Qt::CoarseTimer);
    QObject::connect(m_spinTimer, &QTimer::timeout, this, [this] { advanceSpin(); });

    m_armAnimation->setDuration(420);
    m_armAnimation->setEasingCurve(QEasingCurve::InOutCubic);
    QObject::connect(m_armAnimation, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
        m_armDrop = value.toReal();
        update();
    });
}

void Turntable::setCover(const QPixmap& cover)
{
    m_cover = cover;
    refreshAccent();
    m_plateCache  = QPixmap{};
    m_recordCache = QPixmap{};
    m_recordSide  = 0.0;
    update();
}

QColor Turntable::accent() const
{
    return m_accent;
}

void Turntable::setAccentBias(Settings::Gui::Internal::AccentBias bias)
{
    if(m_accentBias == bias) {
        return;
    }

    m_accentBias = bias;
    refreshAccent();

    // The pressing is painted in the old family, so every layer tinted by it is rebuilt rather than merged.
    m_plateCache        = QPixmap{};
    m_recordCache       = QPixmap{};
    m_sheenCache        = QPixmap{};
    m_labelArtCache     = QPixmap{};
    m_labelOverlayCache = QPixmap{};
    m_sheenSide         = 0.0;
    m_labelSide         = 0.0;
    m_labelCoverKey     = -1;
    m_recordSide        = 0.0;
    update();
}

void Turntable::refreshTheme()
{
    // Both the chassis and the pressing take their tone from the palette, so both caches are dropped and
    // rebuilt for the new theme rather than merely repainted.
    m_plateCache  = QPixmap{};
    m_recordCache = QPixmap{};
    update();
}

void Turntable::setPlaying(bool playing)
{
    if(m_playing == playing) {
        return;
    }

    m_playing = playing;

    if(playing) {
        m_spinTimer->start();
    }

    m_armAnimation->stop();
    m_armAnimation->setStartValue(m_armDrop);
    m_armAnimation->setEndValue(playing ? 1.0 : 0.0);
    m_armAnimation->start();
}

void Turntable::advanceSpin()
{
    // A minimized, locked or fully covered page is still ticked by the timer, and every tick would
    // rasterize a disc nobody can see. Stopping here is enough: coming back on screen delivers a paint,
    // which starts the timer again.
    if(const QWindow* page = window()->windowHandle(); page != nullptr && !page->isExposed()) {
        m_spinTimer->stop();
        return;
    }

    // Roughly one revolution in eight seconds, ramping up on play and coasting down on pause.
    constexpr qreal Cruise = 360.0 / (8000.0 / SpinTickMs);

    if(m_playing) {
        m_spinVelocity = std::min(Cruise, m_spinVelocity + 0.08);
    }
    else {
        m_spinVelocity -= 0.07;
        if(m_spinVelocity <= 0.0) {
            m_spinVelocity = 0.0;
            m_spinTimer->stop();
        }
    }

    m_angle = std::fmod(m_angle + m_spinVelocity, 360.0);

    // Only the pressing moves, so only the pressing needs repainting. The plate, the sheen, the label
    // and the tonearm are clipped away by the dirty region instead of being rebuilt sixty times a
    // second, which is what a full update() of the whole page used to cost.
    const TurntableGeometry geometry = turntableGeometry(rect());
    const qreal discR                = geometry.discRadius + geometry.plateSide * 0.03 + 2.0;
    const QRect dirty{QRectF{geometry.discCenter.x() - discR, geometry.discCenter.y() - discR, discR * 2.0, discR * 2.0}
                          .toAlignedRect()
                          .intersected(rect())};

    update(dirty);
}

void Turntable::mousePressEvent(QMouseEvent* event)
{
    if(event->button() == Qt::LeftButton) {
        Q_EMIT clicked();
        event->accept();
        return;
    }

    if(event->button() == Qt::RightButton) {
        Q_EMIT contextMenuRequested(event->position().toPoint());
        event->accept();
        return;
    }

    QWidget::mousePressEvent(event);
}

void Turntable::hideEvent(QHideEvent* event)
{
    // A hidden page must not keep a 60 Hz timer alive to repaint a widget nobody can see. The disc keeps
    // its angle, so playback resumes exactly where the record was left.
    m_spinTimer->stop();
    m_armAnimation->stop();
    QWidget::hideEvent(event);
}

void Turntable::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);

    if(m_playing && !m_spinTimer->isActive()) {
        m_spinTimer->start();
    }
}

void Turntable::refreshAccent()
{
    // With no artwork there is nothing to sample, so the record takes the theme's accent instead: the
    // page, the pressing and the drawer then stay in one colour family.
    m_accent    = pageColours().accent;
    m_pressDark = false;

    if(m_cover.isNull()) {
        return;
    }

    const QImage sample
        = m_cover.toImage().scaled(AccentSampleSide, AccentSampleSide, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    const bool areaBias = (m_accentBias == Settings::Gui::Internal::AccentBias::Area);

    // Each hue family keeps three separate tallies: how loud it is (vividity), how much of the cover it
    // covers (area), and the colour it averages to. The two modes differ only in which tally decides the
    // winner, so the same families are read two ways instead of by two unrelated code paths.
    std::array<double, AccentBinCount> vividWeight{};
    std::array<double, AccentBinCount> areaWeight{};
    std::array<double, AccentBinCount> binRed{};
    std::array<double, AccentBinCount> binGreen{};
    std::array<double, AccentBinCount> binBlue{};
    std::array<double, AccentBinCount> binColourWeight{};

    double neutralRed{0.0};
    double neutralGreen{0.0};
    double neutralBlue{0.0};
    double neutralWeight{0.0};
    double neutralPixels{0.0};
    double chromaticPixels{0.0};
    double lumaSum{0.0};

    for(int y{0}; y < sample.height(); ++y) {
        for(int x{0}; x < sample.width(); ++x) {
            const QColor pixel{sample.pixel(x, y)};

            // The mean brightness of the sleeve decides whether the pressing is dark vinyl. It has to
            // include the pixels too dark to vote, because on a black sleeve those are the sleeve.
            lumaSum += (0.299 * pixel.redF()) + (0.587 * pixel.greenF()) + (0.114 * pixel.blueF());

            const float value = pixel.valueF();
            if(value < AccentMinValue) {
                continue;
            }

            const float saturation = pixel.hsvSaturationF();
            if(saturation < AccentNeutralSaturation) {
                // Paper, studio backdrops and snow carry no hue worth voting for, but they still decide
                // whether the artwork is pale enough to want a tint instead of a colour.
                neutralRed += pixel.redF() * value;
                neutralGreen += pixel.greenF() * value;
                neutralBlue += pixel.blueF() * value;
                neutralWeight += value;
                neutralPixels += 1.0;
                continue;
            }

            float hue{0.0F};
            float hueSaturation{0.0F};
            float hueValue{0.0F};
            pixel.getHsvF(&hue, &hueSaturation, &hueValue);

            const int bin = std::clamp(static_cast<int>(hue * AccentBinCount), 0, AccentBinCount - 1);

            // A face covers most of a portrait sleeve, but a face is not what the artwork reads as: a green
            // field with someone standing on it must still come out green. Skin therefore votes quietly in
            // both modes instead of winning on size alone.
            const bool skin = (hue >= 0.011F) && (hue <= 0.125F) && (hueSaturation >= 0.10F) && (hueSaturation <= 0.60F)
                           && (hueValue >= 0.40F);

            double vivid = static_cast<double>(hueSaturation * hueSaturation * hueValue);
            double area  = 1.0;
            if(skin) {
                vivid *= SkinVividPenalty;
                area = SkinAreaPenalty;
            }

            const double colourWeight = static_cast<double>(hueSaturation * hueValue);
            vividWeight[bin] += vivid;
            areaWeight[bin] += area;
            binRed[bin] += pixel.redF() * colourWeight;
            binGreen[bin] += pixel.greenF() * colourWeight;
            binBlue[bin] += pixel.blueF() * colourWeight;
            binColourWeight[bin] += colourWeight;
            chromaticPixels += 1.0;
        }
    }

    const double pixelCount = static_cast<double>(AccentSampleSide) * AccentSampleSide;
    m_pressDark             = ((lumaSum / pixelCount) * 255.0) < PressDarkLuma;

    if((chromaticPixels <= 0.0) && (neutralWeight <= 0.0)) {
        // Monochrome or placeholder artwork: a chrome rim suits the pressing better than an arbitrary hue.
        m_accent = AccentChrome;
        return;
    }

    // Neighbouring families are blended so the accent is the artwork's own tone rather than the centre of
    // whichever bin happened to win by a pixel.
    const auto familyColour = [&](int dominant) {
        double red{0.0};
        double green{0.0};
        double blue{0.0};
        double weight{0.0};

        for(int step{-1}; step <= 1; ++step) {
            const int bin = ((dominant + step) + AccentBinCount) % AccentBinCount;
            red += binRed[bin];
            green += binGreen[bin];
            blue += binBlue[bin];
            weight += binColourWeight[bin];
        }

        if(weight <= 0.0) {
            return QColor{206, 208, 218};
        }

        return QColor::fromRgbF(red / weight, green / weight, blue / weight);
    };

    const auto lapseFamily = [&](QColor& accent, bool vivid) {
        float hue{0.0F};
        float saturation{0.0F};
        float value{0.0F};
        accent.getHsvF(&hue, &saturation, &value);
        if(vivid) {
            accent.setHsvF(hue, std::clamp(saturation, 0.60F, 0.94F), std::clamp(value, 0.50F, 0.88F));
        }
        else {
            accent.setHsvF(hue, std::clamp(saturation, 0.18F, 0.42F), std::clamp(value, 0.66F, 0.92F));
        }
    };

    if(chromaticPixels < (neutralPixels * 0.9)) {
        // Pale artwork: Vivid still honours a small but genuinely coloured detail, Area reads the sleeve as
        // the paper it is mostly made of. Without that split the two modes were indistinguishable here,
        // which is exactly where most sleeves with a white border landed.
        if(!areaBias) {
            int vividFamily{-1};
            double vividBest{0.0};
            const double minArea = (chromaticPixels + neutralPixels) * PaleChromaticShare;

            for(int bin{0}; bin < AccentBinCount; ++bin) {
                if((areaWeight[bin] >= minArea) && (vividWeight[bin] > vividBest)) {
                    vividFamily = bin;
                    vividBest   = vividWeight[bin];
                }
            }

            if(vividFamily >= 0) {
                QColor accent = familyColour(vividFamily);
                lapseFamily(accent, true);
                m_accent = accent;
                return;
            }
        }

        QColor accent
            = QColor::fromRgbF(neutralRed / neutralWeight, neutralGreen / neutralWeight, neutralBlue / neutralWeight);

        float hue{0.0F};
        float saturation{0.0F};
        float value{0.0F};
        accent.getHsvF(&hue, &saturation, &value);

        if(saturation < AccentNeutralHue) {
            // A black and white sleeve averages to grey, and the hue it reports comes from the rounding
            // of that average. Clamping the saturation up from there would invent a colour the artwork
            // does not have - a grainy monochrome cover came out pink that way. Chrome is what the
            // pressing actually reads as.
            m_accent = AccentChrome;
            return;
        }

        accent.setHsvF(hue, std::clamp(saturation, 0.10F, 0.26F), std::clamp(value, 0.74F, 0.94F));
        m_accent = accent;
        return;
    }

    int dominant{0};

    if(areaBias) {
        // Covered area: the family that fills the most of the cover wins, so a large calm backdrop is not
        // lost to a small intense patch.
        for(int bin{1}; bin < AccentBinCount; ++bin) {
            if(areaWeight[bin] > areaWeight[dominant]) {
                dominant = bin;
            }
        }
    }
    else {
        // Vividity: the most saturated family wins, but only if it covers enough of the sleeve to be a
        // colour the artwork actually reads as. Without the coverage floor a single bright pixel, a logo
        // pip or a highlight could decide the whole page.
        const double minCoverage = chromaticPixels * VividMinCoverage;

        int vividFamily{-1};
        double vividBest{0.0};

        for(int bin{0}; bin < AccentBinCount; ++bin) {
            if((areaWeight[bin] >= minCoverage) && (vividWeight[bin] > vividBest)) {
                vividFamily = bin;
                vividBest   = vividWeight[bin];
            }
        }

        if(vividFamily >= 0) {
            dominant = vividFamily;
        }
        else {
            for(int bin{1}; bin < AccentBinCount; ++bin) {
                if(vividWeight[bin] > vividWeight[dominant]) {
                    dominant = bin;
                }
            }
        }
    }

    QColor accent = familyColour(dominant);
    lapseFamily(accent, !areaBias);
    m_accent = accent;
}

void Turntable::buildPlateCache()
{
    const qreal dpr          = devicePixelRatioF();
    const QSizeF logicalSize = size();

    m_plateCache
        = QPixmap{QSize{static_cast<int>(logicalSize.width() * dpr), static_cast<int>(logicalSize.height() * dpr)}};
    m_plateCache.setDevicePixelRatio(dpr);
    m_plateCache.fill(Qt::transparent);

    QPainter painter{&m_plateCache};
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);

    const TurntableGeometry geometry = turntableGeometry(QRectF{rect()});
    const qreal side                 = geometry.plateSide;
    const QColor accent              = m_accent;
    const auto colours               = pageColours();

    painter.setPen(Qt::NoPen);

    // Ambient accent light spilling behind the deck, wide and very soft. On a light page the deck is
    // already white and the glow is only a hint of the artwork, so it stays far weaker than in the dark.
    const bool light = pageColours().lightPage();
    QRadialGradient ambient{geometry.platterCenter, side * 0.92};
    ambient.setColorAt(0.00, QColor{accent.red(), accent.green(), accent.blue(), light ? 30 : 56});
    ambient.setColorAt(0.42, QColor{accent.red(), accent.green(), accent.blue(), light ? 10 : 22});
    ambient.setColorAt(1.00, QColor{accent.red(), accent.green(), accent.blue(), 0});
    painter.setBrush(ambient);
    painter.drawEllipse(geometry.platterCenter, side * 0.92, side * 0.92);

    // Two light layers are enough to lift the deck off the background, and anything heavier starts
    // to read as a slab sitting in a hole.
    for(int layer{2}; layer >= 1; --layer) {
        const qreal grow = side * 0.010 * layer;
        const qreal drop = side * (0.006 + (0.004 * layer));
        painter.setBrush(QColor{0, 0, 0, 8 + (layer * 6)});
        painter.drawRoundedRect(geometry.plate.adjusted(-grow, -grow + drop, grow, grow + drop),
                                geometry.plateRadius + grow, geometry.plateRadius + grow);
    }

    // Bezel: the machined edge of the body. One flat tone, so no corner of the deck reads lighter
    // than the rest - the shape carries the body, not a directional gradient. It stays a couple of
    // steps above the backdrop, otherwise the deck disappears into the blurred artwork.
    painter.setBrush(colours.deck);
    painter.drawRoundedRect(geometry.plate, geometry.plateRadius, geometry.plateRadius);

    // Edge of the body: no rim stroke at all. A 1px stroke doubles into two parallel lines once the
    // window is scaled 2x, so the silhouette is carried by the drop shadow alone and the bezel simply
    // stops against the backdrop.

    // Glass panel inlaid into the bezel.
    QPainterPath panelPath;
    panelPath.addRoundedRect(geometry.panel, geometry.panelRadius, geometry.panelRadius);

    painter.save();
    painter.setClipPath(panelPath);

    painter.setBrush(colours.panel);
    painter.drawRect(geometry.panel);

    if(!m_cover.isNull()) {
        // The artwork tints the deck, but as one glow centred on the panel. A blurred copy of the
        // artwork would spread a different patch of the picture into each corner, which is exactly
        // what makes a deck look uneven.
        QRadialGradient halo{geometry.panel.center(), geometry.panel.width() * 0.86};
        halo.setColorAt(0.00, QColor{accent.red(), accent.green(), accent.blue(), light ? 16 : 48});
        halo.setColorAt(0.62, QColor{accent.red(), accent.green(), accent.blue(), light ? 7 : 22});
        halo.setColorAt(1.00, QColor{accent.red(), accent.green(), accent.blue(), 0});
        painter.setBrush(halo);
        painter.drawRect(geometry.panel);
    }

    // Glass highlight, also centred, so all four corners keep the same tone.
    QRadialGradient glassSheen{geometry.panel.center(), geometry.panel.width() * 0.78};
    glassSheen.setColorAt(0.00, QColor{255, 255, 255, 18});
    glassSheen.setColorAt(0.70, QColor{255, 255, 255, 6});
    glassSheen.setColorAt(1.00, QColor{255, 255, 255, 0});
    painter.setBrush(glassSheen);
    painter.drawRect(geometry.panel);

    painter.setBrush(glassGrain());
    painter.drawRect(geometry.panel);

    painter.restore();

    // Inner shadow, so the glass reads as sitting below the bezel rather than on top of it. Many thin
    // rings that fade out imitate a blur, because four hard rings still draw a line at this size. A light
    // page has no inlay at all: the deck is one white surface and only the platter well is cut into it.
    if(!light) {
        for(int ring{0}; ring < 14; ++ring) {
            const int alpha = std::max(1, 34 - (ring * 3));
            painter.setPen(QPen{QColor{0, 0, 0, alpha}, 1.0});
            painter.drawRoundedRect(geometry.panel.adjusted(ring * 0.8, ring * 0.8, -ring * 0.8, -ring * 0.8),
                                    geometry.panelRadius, geometry.panelRadius);
        }
    }

    // ---- Platter ----------------------------------------------------------------
    // Under a light page the platter is machined white rather than dark anodised: the white vinyl sits on
    // a well of the same family and only the rim of the well shades it, which is what keeps a pale record
    // from reading as a hole cut into the deck.
    const QPointF spindle = geometry.platterCenter;
    const qreal radius    = geometry.platterRadius;

    QRadialGradient seat{spindle, radius * 1.12};
    seat.setColorAt(0.00, QColor{0, 0, 0, light ? 44 : 130});
    seat.setColorAt(0.90, QColor{0, 0, 0, light ? 16 : 52});
    seat.setColorAt(1.00, QColor{0, 0, 0, 0});
    painter.setPen(Qt::NoPen);
    painter.setBrush(seat);
    painter.drawEllipse(spindle, radius * 1.12, radius * 1.12);

    QRadialGradient platter{spindle + QPointF{-radius * 0.30, -radius * 0.34}, radius * 1.95};
    if(light) {
        platter.setColorAt(0.00, QColor{252, 252, 253});
        platter.setColorAt(0.34, QColor{246, 247, 249});
        platter.setColorAt(0.70, QColor{236, 238, 242});
        platter.setColorAt(1.00, QColor{222, 224, 230});
    }
    else {
        platter.setColorAt(0.00, QColor{92, 95, 106});
        platter.setColorAt(0.34, QColor{60, 62, 71});
        platter.setColorAt(0.70, QColor{36, 37, 43});
        platter.setColorAt(1.00, QColor{21, 21, 26});
    }
    painter.setBrush(platter);
    painter.drawEllipse(spindle, radius, radius);

    // Radial machining marks around the rim, so the platter is not a flat disc.
    painter.save();
    painter.translate(spindle);
    painter.setPen(QPen{QColor{255, 255, 255, light ? 30 : 6}, 1.0});
    for(int tick{0}; tick < 120; ++tick) {
        painter.rotate(3.0);
        painter.drawLine(QPointF{radius * 0.978, 0.0}, QPointF{radius * 0.994, 0.0});
    }
    painter.restore();

    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen{QColor{0, 0, 0, light ? 44 : 92}, 1.2});
    painter.drawEllipse(spindle, radius - 0.6, radius - 0.6);
    painter.setPen(QPen{QColor{255, 255, 255, light ? 120 : 58}, 1.0});
    painter.drawEllipse(spindle, radius * 0.950, radius * 0.950);

    // Edge of the pressing, painted in the colour family of the artwork: a soft halo, the ring
    // itself, and a thin lit line so the rim reads as part of the record rather than the platter.
    // The rim takes a deeper rung of the artwork's ladder than the page or the drawer, so the disc
    // stays a coloured object sitting on them instead of dissolving into the same tint.
    const QColor bandTone = light ? accentShade(accent, 0.62, 0.860) : accentShade(accent, 0.72, 0.470);
    painter.setPen(
        QPen{QColor{bandTone.red(), bandTone.green(), bandTone.blue(), light ? 90 : 46}, std::max(6.0, side * 0.0130)});
    painter.drawEllipse(spindle, radius * 0.945, radius * 0.945);
    painter.setPen(QPen{QColor{bandTone.red(), bandTone.green(), bandTone.blue(), light ? 150 : 190},
                        std::max(2.2, side * 0.0046)});
    painter.drawEllipse(spindle, radius * 0.945, radius * 0.945);
    painter.setPen(QPen{QColor{255, 255, 255, light ? 170 : 72}, 1.0});
    painter.drawEllipse(spindle, (radius * 0.945) - (side * 0.0030), (radius * 0.945) - (side * 0.0030));

    // ---- Record seat --------------------------------------------------------------- Only the
    // shadow the pressing casts on the platter lives here: it belongs to the deck, not to the disc.
    const QPointF center = geometry.discCenter;
    const qreal discR    = geometry.discRadius;

    QRadialGradient discSeat{center + QPointF{discR * 0.010, discR * 0.014}, discR * 1.06};
    discSeat.setColorAt(0.0, QColor{0, 0, 0, light ? 54 : 150});
    discSeat.setColorAt(0.92, QColor{0, 0, 0, light ? 22 : 70});
    discSeat.setColorAt(1.0, QColor{0, 0, 0, 0});
    painter.setPen(Qt::NoPen);
    painter.setBrush(discSeat);
    painter.drawEllipse(center, discR * 1.06, discR * 1.06);
}

/*!
 * Renders the pressing on its own transparent pixmap, in disc local coordinates with the spindle at
 * the origin, so the whole record - surface bloom, grooves, printed label area and pressed rim - can
 * be spun as one piece in @fn paintEvent.
 */
void Turntable::buildRecordCache()
{
    const TurntableGeometry geometry = turntableGeometry(QRectF{rect()});
    const qreal side                 = geometry.plateSide;
    const qreal discR                = geometry.discRadius;
    const QColor accent              = m_accent;
    const bool light                 = pageColours().lightPage();
    // A pale pressing is white vinyl, which only a light page and a bright sleeve together produce. A
    // dark sleeve is pressed as dark vinyl even on a light page, so the disc reads the way the album
    // looks: a black record on a white deck.
    const bool palePress = light && !m_pressDark;

    const qreal pad = std::max(6.0, side * 0.014);
    const QSizeF areaSize{2.0 * (discR + pad), 2.0 * (discR + pad)};

    // Above 150% scaling the pressing is rendered at a capped density: it is a slow turning dark disc,
    // so the extra pixels are invisible while every rotation frame pays for sampling them.
    const qreal dpr = std::min(devicePixelRatioF(), 1.5);
    m_recordCache   = QPixmap{(areaSize * dpr).toSize()};
    m_recordCache.setDevicePixelRatio(dpr);
    m_recordCache.fill(Qt::transparent);
    m_recordSide = side;

    QPainter painter{&m_recordCache};
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.translate(areaSize.width() / 2.0, areaSize.height() / 2.0);

    // The pressing is a solid slab of coloured vinyl, evenly toned from the spindle outwards. The
    // record is the thing that turns, so it must not carry an off centre pool of light: that reads as
    // a beam sweeping the surface instead of a disc travelling under a fixed lamp.
    //
    // Under a light page the pressing is a white vinyl instead: the artwork only tints it, kept palest
    // at the spindle and deepest at the rim, so the disc still belongs to the cover without turning into
    // a dark disc on a white machine.
    QRadialGradient body{QPointF{0.0, 0.0}, discR * 1.02};
    if(palePress) {
        body.setColorAt(0.00, pastelWash(accent, 0.08, 0.990));
        body.setColorAt(0.55, pastelWash(accent, 0.16, 0.968));
        body.setColorAt(0.86, pastelWash(accent, 0.26, 0.940));
        body.setColorAt(1.00, pastelWash(accent, 0.36, 0.905));
    }
    else {
        body.setColorAt(0.00, vinylTone(accent, 0.400));
        body.setColorAt(0.55, vinylTone(accent, 0.328));
        body.setColorAt(0.86, vinylTone(accent, 0.262));
        body.setColorAt(1.00, vinylTone(accent, 0.196));
    }
    painter.setPen(Qt::NoPen);
    painter.setBrush(body);
    painter.drawEllipse(QPointF{0.0, 0.0}, discR, discR);

    if(palePress) {
        // The band between the artwork and the rim carries the cover as a gradient rather than one flat
        // tint: palest where the lamp lands at the upper left, deepest at the lower right, so the colour
        // runs across the pressing. It is part of the vinyl, so it turns with the record.
        const auto stop = [accent](qreal saturation, qreal value, int alpha) {
            const QColor tone = pastelWash(accent, saturation, value);
            return QColor{tone.red(), tone.green(), tone.blue(), alpha};
        };

        QLinearGradient band{QPointF{-discR * 0.85, -discR * 0.95}, QPointF{discR * 0.90, discR * 0.80}};
        band.setColorAt(0.00, stop(0.06, 0.996, 92));
        band.setColorAt(0.46, stop(0.20, 0.968, 60));
        band.setColorAt(1.00, stop(0.44, 0.910, 104));

        painter.setBrush(band);
        painter.drawEllipse(QPointF{0.0, 0.0}, discR, discR);
    }

    QPainterPath discPath;
    discPath.addEllipse(QPointF{0.0, 0.0}, discR, discR);

    // Material pressed into the disc: cloudy mottling first, then sandblast specks. Both are fixed on
    // the record, so it is their travel that makes the turning readable.
    QRandomGenerator rng{0x7a13c0deU};

    painter.save();
    painter.setClipPath(discPath);

    for(int cloud{0}; cloud < 30; ++cloud) {
        const qreal angle = rng.generateDouble() * 6.283185307179586;
        const qreal dist  = (0.10 + (0.86 * std::sqrt(rng.generateDouble()))) * discR;
        const qreal size  = discR * (0.05 + (0.15 * rng.generateDouble()));
        const QPointF at{std::cos(angle) * dist, std::sin(angle) * dist};
        const bool lighter = rng.bounded(100) < 55;
        const QColor tint  = palePress ? (lighter ? QColor{255, 255, 255} : accent)
                                       : (lighter ? accent.lighter(196) : QColor{0, 0, 0});
        const int alpha    = (palePress ? 7 : 11) + static_cast<int>(rng.generateDouble() * (palePress ? 13 : 20));

        QRadialGradient spot{at, size};
        spot.setColorAt(0.0, QColor{tint.red(), tint.green(), tint.blue(), lighter ? alpha : alpha + 5});
        spot.setColorAt(1.0, QColor{tint.red(), tint.green(), tint.blue(), 0});
        painter.setBrush(spot);
        painter.drawEllipse(at, size, size);
    }

    painter.setBrush(Qt::NoBrush);
    for(int speck{0}; speck < 2400; ++speck) {
        const qreal angle = rng.generateDouble() * 6.283185307179586;
        const qreal dist  = std::sqrt(rng.generateDouble()) * discR;
        const QPointF at{std::cos(angle) * dist, std::sin(angle) * dist};
        const int alpha    = 9 + static_cast<int>(rng.generateDouble() * 22);
        const bool lighter = rng.bounded(100) < 60;

        const QColor speckTint = palePress ? (lighter ? QColor{255, 255, 255} : accent)
                                           : (lighter ? QColor{255, 255, 255} : QColor{0, 0, 0});
        painter.setPen(QPen{QColor{speckTint.red(), speckTint.green(), speckTint.blue(), alpha}, 1.0});
        painter.drawPoint(at);
    }

    // Sleeve scuffs: short arcs left by handling the record. They are sparse and off centre, so the
    // surface visibly sweeps past as the disc turns.
    for(int scuff{0}; scuff < 16; ++scuff) {
        const qreal rad    = discR * (0.30 + (0.66 * rng.generateDouble()));
        const qreal begin  = rng.generateDouble() * 360.0;
        const qreal span   = 16.0 + (rng.generateDouble() * 62.0);
        const int alpha    = 26 + static_cast<int>(rng.generateDouble() * 30);
        const bool lighter = rng.bounded(100) < 70;
        const QColor tint  = palePress ? (lighter ? QColor{255, 255, 255} : accent)
                                       : (lighter ? accent.lighter(205) : QColor{0, 0, 0});

        painter.setPen(QPen{QColor{tint.red(), tint.green(), tint.blue(), alpha},
                            std::max(1.0, side * (0.0016 + (rng.generateDouble() * 0.0022)))});
        painter.drawArc(QRectF{-rad, -rad, rad * 2.0, rad * 2.0}, static_cast<int>(begin * 16.0),
                        static_cast<int>(span * 16.0));
    }

    painter.restore();

    QRadialGradient vignette{QPointF{0.0, 0.0}, discR};
    vignette.setColorAt(0.70, QColor{0, 0, 0, 0});
    vignette.setColorAt(1.00, palePress ? withAlpha(pastelWash(accent, 0.42, 0.880), 46) : QColor{0, 0, 0, 62});
    painter.setPen(Qt::NoPen);
    painter.setBrush(vignette);
    painter.drawEllipse(QPointF{0.0, 0.0}, discR, discR);

    // Grooves, tightening towards the rim.
    painter.setBrush(Qt::NoBrush);
    const QColor grooveTint = palePress ? pastelWash(accent, 0.55, 0.870) : accent.lighter(145);
    const qreal grooveStart = (geometry.labelDia / 2.0) + (geometry.discDia * 0.012);
    const qreal grooveEnd   = discR - (geometry.discDia * 0.005);
    int grooveIndex{0};

    for(qreal grooveRadius{grooveStart}; grooveRadius < grooveEnd; ++grooveIndex) {
        const qreal t = (grooveRadius - grooveStart) / (grooveEnd - grooveStart);

        painter.setPen(QPen{QColor{grooveTint.red(), grooveTint.green(), grooveTint.blue(),
                                   (grooveIndex % 3 == 0) ? (palePress ? 18 : 22) : (palePress ? 10 : 12)},
                            1.0});
        painter.drawEllipse(QPointF{0.0, 0.0}, grooveRadius, grooveRadius);
        grooveRadius += geometry.discDia * (0.0125 - (0.0070 * t));
    }

    const QRectF discRect{-discR, -discR, discR * 2.0, discR * 2.0};

    // Pressing edge: a rim so the record separates from the platter. On a white pressing that rim is a
    // deeper tint of the vinyl rather than a black line, which would cut it in two.
    const QColor rimTone
        = palePress ? withAlpha(pastelWash(accent, 0.68, 0.780), 120) : withAlpha(accent.darker(190), 150);
    painter.setPen(QPen{rimTone, std::max(1.4, side * (palePress ? 0.0034 : 0.0030))});
    painter.drawEllipse(QPointF{0.0, 0.0}, discR - 0.8, discR - 0.8);

    // ...a silver top edge catching the light on the upper left...
    painter.setPen(QPen{QColor{226, 228, 238, light ? 210 : 150}, std::max(1.3, side * 0.0030)});
    painter.drawArc(discRect.adjusted(1.2, 1.2, -1.2, -1.2), 92 * 16, 84 * 16);

    // ...a lit run of the pressed edge, so the rim itself is seen to travel as the record turns...
    painter.setPen(QPen{
        QColor{accent.lighter(185).red(), accent.lighter(185).green(), accent.lighter(185).blue(), light ? 110 : 150},
        std::max(2.4, side * 0.0050)});
    painter.drawArc(discRect.adjusted(1.0, 1.0, -1.0, -1.0), 318 * 16, 34 * 16);

    // ...its fine press marks, clustered in one window rather than spread evenly...
    painter.save();
    painter.translate(discRect.center());
    painter.rotate(318.0);
    const QColor markTone = palePress ? pastelWash(accent, 0.60, 0.760) : accent.lighter(165);
    painter.setPen(QPen{QColor{markTone.red(), markTone.green(), markTone.blue(), palePress ? 130 : 110}, 1.0});
    for(int mark{0}; mark < 7; ++mark) {
        painter.rotate(5.0);
        painter.drawLine(QPointF{discR - (side * 0.010), 0.0}, QPointF{discR - 0.8, 0.0});
    }
    painter.restore();

    // ...and the artwork colour carrying on around the outer edge of the pressing.
    painter.setPen(QPen{QColor{accent.red(), accent.green(), accent.blue(), 96}, std::max(2.0, side * 0.0045)});
    painter.drawArc(discRect.adjusted(2.0, 2.0, -2.0, -2.0), 110 * 16, 46 * 16);
    painter.setPen(QPen{QColor{accent.red(), accent.green(), accent.blue(), 64}, std::max(1.4, side * 0.0030)});
    painter.drawArc(discRect.adjusted(1.4, 1.4, -1.4, -1.4), 250 * 16, 60 * 16);
}

void Turntable::buildSheenCache()
{
    const TurntableGeometry geometry = turntableGeometry(QRectF{rect()});
    const qreal discR                = geometry.discRadius;
    const bool light                 = pageColours().lightPage();
    const qreal dpr                  = devicePixelRatioF();

    m_sheenSide   = geometry.plateSide;
    m_sheenAccent = m_accent;
    m_sheenLight  = light;

    const qreal span = discR * 2.0;
    m_sheenCache     = QPixmap{(QSizeF{span, span} * dpr).toSize()};
    m_sheenCache.setDevicePixelRatio(dpr);
    m_sheenCache.fill(Qt::transparent);

    QPainter painter{&m_sheenCache};
    painter.setRenderHint(QPainter::Antialiasing);
    painter.translate(discR, discR);

    const QColor sheenTint = light ? QColor{255, 255, 255} : m_accent.lighter(158);
    QLinearGradient sheen{QPointF{-discR * 0.74, -discR * 0.80}, QPointF{discR * 0.70, discR * 0.64}};
    sheen.setColorAt(0.00, QColor{sheenTint.red(), sheenTint.green(), sheenTint.blue(), 0});
    sheen.setColorAt(0.20, QColor{sheenTint.red(), sheenTint.green(), sheenTint.blue(), light ? 62 : 20});
    sheen.setColorAt(0.36, QColor{sheenTint.red(), sheenTint.green(), sheenTint.blue(), light ? 16 : 6});
    sheen.setColorAt(0.54, QColor{sheenTint.red(), sheenTint.green(), sheenTint.blue(), light ? 54 : 16});
    sheen.setColorAt(0.74, QColor{sheenTint.red(), sheenTint.green(), sheenTint.blue(), 0});
    sheen.setColorAt(1.00, QColor{sheenTint.red(), sheenTint.green(), sheenTint.blue(), 0});

    painter.setPen(Qt::NoPen);
    painter.setBrush(sheen);
    painter.drawEllipse(QPointF{0.0, 0.0}, discR, discR);
}

void Turntable::buildLabelCaches()
{
    const TurntableGeometry geometry = turntableGeometry(QRectF{rect()});
    const qreal side                 = geometry.plateSide;
    const qreal labelDia             = geometry.labelDia;
    const bool palePress             = pageColours().lightPage() && !m_pressDark;
    const qreal dpr                  = devicePixelRatioF();

    m_labelSide      = side;
    m_labelAccent    = m_accent;
    m_labelPalePress = palePress;
    m_labelCoverKey  = m_cover.isNull() ? -1 : m_cover.cacheKey();

    // The artwork is cropped and scaled once. Rotating a ready label is a translate, where rotating a
    // full-size cover meant resampling the whole painting on every frame.
    m_labelArtCache = QPixmap{};
    if(!m_cover.isNull()) {
        const QImage source = m_cover.toImage();
        const int cropSide  = std::min(source.width(), source.height());
        const QImage square
            = source.copy((source.width() - cropSide) / 2, (source.height() - cropSide) / 2, cropSide, cropSide);

        const int pixelSide = std::max(1, qRound(labelDia * dpr));
        QImage art          = square.scaled(pixelSide, pixelSide, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);

        // The cover carried a device pixel ratio of its own, and scaling keeps it. Left in place, every
        // coordinate below would be read as a device independent point and the circular mask would clear
        // the wrong area. The cached label is plain pixels from here on.
        art.setDevicePixelRatio(1.0);

        if(art.format() != QImage::Format_ARGB32_Premultiplied) {
            art = art.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        }

        // The circular edge is baked into the artwork, so the rotation frame only has to translate a
        // ready bitmap instead of clipping it to a painter path. The surplus is cleared outside the
        // circle rather than blended inside it: a destination-in fill would only touch the pixels the
        // ellipse covers, leaving the corners of the square picture standing.
        QPainterPath disc;
        disc.addEllipse(QRectF{0.0, 0.0, static_cast<qreal>(pixelSide), static_cast<qreal>(pixelSide)});

        QPainterPath outer;
        outer.addRect(QRectF{0.0, 0.0, static_cast<qreal>(pixelSide), static_cast<qreal>(pixelSide)});

        QPainter maskPainter{&art};
        maskPainter.setRenderHint(QPainter::Antialiasing);
        maskPainter.setClipPath(outer.subtracted(disc));
        maskPainter.setCompositionMode(QPainter::CompositionMode_Clear);
        maskPainter.fillRect(art.rect(), Qt::transparent);

        m_labelArtCache = QPixmap::fromImage(art);
    }

    const qreal pad = labelOverlayPad(side);
    const qreal box = labelDia + (pad * 2.0);

    m_labelOverlayCache = QPixmap{(QSizeF{box, box} * dpr).toSize()};
    m_labelOverlayCache.setDevicePixelRatio(dpr);
    m_labelOverlayCache.fill(Qt::transparent);

    QPainter painter{&m_labelOverlayCache};
    painter.setRenderHint(QPainter::Antialiasing);
    painter.translate(box / 2.0, box / 2.0);

    QPainterPath labelPath;
    labelPath.addEllipse(QPointF{0.0, 0.0}, labelDia / 2.0, labelDia / 2.0);

    painter.setBrush(Qt::NoBrush);
    const QColor labelRim = m_accent.lighter(150);
    painter.setPen(QPen{QColor{labelRim.red(), labelRim.green(), labelRim.blue(), 110}, 0.9});
    painter.drawPath(labelPath);

    // Shadow at the label rim, so the artwork sits under the vinyl rather than on top of it.
    QRadialGradient labelShadow{QPointF{0.0, 0.0}, labelDia / 2.0};
    labelShadow.setColorAt(0.86, QColor{0, 0, 0, 0});
    labelShadow.setColorAt(1.00, QColor{0, 0, 0, 56});
    painter.setBrush(labelShadow);
    painter.setPen(Qt::NoPen);
    painter.drawPath(labelPath);

    // On a white pressing the label needs a printed edge of its own: a deep ring in the artwork's colour
    // separates the cover from the pale vinyl, where a dark vinyl carries that edge by contrast alone.
    if(palePress) {
        const QColor ringTone = pastelWash(m_accent, 0.60, 0.360);
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen{ringTone, std::max(1.6, side * 0.0100)});
        painter.drawPath(labelPath);
    }
}

void Turntable::paintEvent(QPaintEvent* event)
{
    Q_UNUSED(event)

    const QRectF area{rect()};
    if(std::min(area.width(), area.height()) < 90.0) {
        return;
    }

    // Anything painted here is on screen, so a spin that was stopped by an exposure change is resumed.
    if(m_playing && !m_spinTimer->isActive()) {
        m_spinTimer->start();
    }

    if(m_plateCache.isNull() || m_plateCache.deviceIndependentSize() != area.size()) {
        buildPlateCache();
    }

    const TurntableGeometry geometry = turntableGeometry(area);
    const qreal side                 = geometry.plateSide;
    const QPointF center             = geometry.discCenter;
    const bool lightPage             = pageColours().lightPage();

    if(m_recordCache.isNull() || !qFuzzyCompare(m_recordSide, side)) {
        buildRecordCache();
    }

    QPainter painter{this};
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawPixmap(0, 0, m_plateCache);

    // ---- Pressing: the whole record turns as one piece, rim included ---------------------------
    {
        const QSizeF recordSize = m_recordCache.deviceIndependentSize();
        painter.save();
        painter.translate(center);
        painter.rotate(m_angle);
        painter.drawPixmap(QPointF{-recordSize.width() / 2.0, -recordSize.height() / 2.0}, m_recordCache);
        painter.restore();
    }

    // ---- Fixed light on a turning disc ----------------------------------------------------- The
    // reflections belong to the room, not to the record: keeping them still while the pressing turns
    // underneath is what makes the turning read as a solid object rather than a decal. A white pressing
    // takes white light, so under a light page the sweep is the room itself and not the artwork tint.
    //
    // The sweep depends on the deck and the artwork tone only, never on the angle, so it is painted once
    // and blitted per frame. Rebuilding four gradient stops on every rotation frame was a real share of
    // the page's cost on a raster window.
    if(m_sheenCache.isNull() || !qFuzzyCompare(m_sheenSide, side) || m_sheenAccent != m_accent
       || m_sheenLight != lightPage) {
        buildSheenCache();
    }

    // The sweep is a ready bitmap with its own antialiased circular edge, so it is blitted straight over
    // the pressing. Clipping it with a painter path instead made the raster engine build an alpha mask
    // for the whole disc on every rotation frame.
    painter.drawPixmap(QPointF{center.x() - geometry.discRadius, center.y() - geometry.discRadius}, m_sheenCache);

    // ---- Label: artwork printed on the pressing, so it turns with the record ----------------
    const QRectF labelRect{center.x() - (geometry.labelDia / 2.0), center.y() - (geometry.labelDia / 2.0),
                           geometry.labelDia, geometry.labelDia};
    QPainterPath labelPath;
    labelPath.addEllipse(labelRect);

    if(m_cover.isNull()) {
        painter.setBrush(lightPage ? pastelWash(m_accent, 0.20, 0.972) : QColor{34, 34, 41});
        painter.setPen(Qt::NoPen);
        painter.drawPath(labelPath);

        if(lightPage && geometry.labelDia > 40.0) {
            // A cover-less pressing prints a scatter of soft colour blocks in place of artwork. They are
            // all mixed from the record's own tone and turn with it, so an empty label still belongs to
            // the disc instead of reading as a hole in the middle of the vinyl.
            const qreal labelR = geometry.labelDia / 2.0;
            const qreal sizes[]{0.22, 0.17, 0.20, 0.15, 0.19, 0.13};
            const qreal sats[]{0.34, 0.12, 0.44, 0.24, 0.30, 0.16};

            painter.save();
            painter.setClipPath(labelPath);
            painter.translate(center);
            painter.rotate(m_angle);

            for(int block{0}; block < 6; ++block) {
                const qreal angle = -1.10 + (static_cast<qreal>(block) * 0.98);
                const qreal dist  = labelR * ((block % 2) != 0 ? 0.50 : 0.34);
                const qreal size  = labelR * sizes[block];
                const QPointF at{std::cos(angle) * dist, std::sin(angle) * dist};

                painter.setBrush(pastelWash(m_accent, sats[block], 0.918 + (0.020 * (block % 3))));
                painter.drawEllipse(at, size, size);
            }

            painter.restore();
        }
    }
    else {
        if(m_labelArtCache.isNull() || !qFuzzyCompare(m_labelSide, side) || m_labelCoverKey != m_cover.cacheKey()) {
            buildLabelCaches();
        }

        // The cached artwork carries a circular alpha edge of its own, so rotation needs no clip path.
        // The target rectangle is handed over explicitly: the point overload of drawPixmap sizes the
        // picture from the pixmap's own pixel count on this platform, which drew the label at twice its
        // diameter and pushed the square picture out over the rim ring.
        painter.save();
        painter.translate(center);
        painter.rotate(m_angle);
        painter.drawPixmap(
            QRectF{-geometry.labelDia / 2.0, -geometry.labelDia / 2.0, geometry.labelDia, geometry.labelDia},
            m_labelArtCache,
            QRectF{0.0, 0.0, static_cast<qreal>(m_labelArtCache.width()),
                   static_cast<qreal>(m_labelArtCache.height())});
        painter.restore();
    }

    // Rim, rim shadow and the printed edge a pale pressing needs never move, so they are painted once
    // into a single overlay instead of three filled paths on every rotation frame.
    if(m_labelOverlayCache.isNull() || !qFuzzyCompare(m_labelSide, side) || m_labelAccent != m_accent
       || m_labelPalePress != (lightPage && !m_pressDark)) {
        buildLabelCaches();
    }

    {
        const qreal pad = labelOverlayPad(side);
        painter.drawPixmap(QPointF{labelRect.left() - pad, labelRect.top() - pad}, m_labelOverlayCache);
    }

    // ---- Tonearm: a minimal carbon beam on a low bearing ------------------------------------
    const QPointF hub    = tonearmHub(geometry);
    const QPointF target = tonearmTarget(geometry);

    constexpr qreal Pi    = 3.14159265358979323846;
    const qreal playAngle = std::atan2(target.y() - hub.y(), target.x() - hub.x());
    // Rest position: straight down, parallel to the right edge of the deck, so the head clears the pressing.
    const qreal parkAngle = Pi / 2.0;
    const qreal armAngle  = parkAngle + ((playAngle - parkAngle) * m_armDrop);
    const qreal armLength = std::hypot(target.x() - hub.x(), target.y() - hub.y());

    const QPointF armDir{std::cos(armAngle), std::sin(armAngle)};
    const QPointF armNormal{-armDir.y(), armDir.x()};
    const QPointF armEnd{hub.x() + (armLength * armDir.x()), hub.y() + (armLength * armDir.y())};

    // Counterweight and tail. The tail is trimmed to whatever room is left before the bezel, so the
    // back of the beam never pokes out past the deck no matter where the arm is swung.
    const qreal weightLength = side * 0.046;
    const QPointF backDir{-armDir.x(), -armDir.y()};
    const qreal edgeGuard = side * 0.022;
    qreal backRoom        = std::numeric_limits<qreal>::max();

    if(backDir.x() > 1e-6) {
        backRoom = std::min(backRoom, (geometry.panel.right() - edgeGuard - hub.x()) / backDir.x());
    }
    else if(backDir.x() < -1e-6) {
        backRoom = std::min(backRoom, (geometry.panel.left() + edgeGuard - hub.x()) / backDir.x());
    }

    if(backDir.y() > 1e-6) {
        backRoom = std::min(backRoom, (geometry.panel.bottom() - edgeGuard - hub.y()) / backDir.y());
    }
    else if(backDir.y() < -1e-6) {
        backRoom = std::min(backRoom, (geometry.panel.top() + edgeGuard - hub.y()) / backDir.y());
    }

    const qreal backLength
        = std::clamp(armLength * 0.22, side * 0.020, std::max(side * 0.020, backRoom - weightLength));
    const QPointF backEnd{hub.x() + (backLength * backDir.x()), hub.y() + (backLength * backDir.y())};
    const qreal tubeWidth = std::max(2.0, side * 0.0062);

    // The bearing column is not drawn: the arm is a single rod over the deck, with nothing standing
    // under it.

    // The beam is the opposite of the deck: a brushed alloy rod that reads clearly on the dark glass.
    const QColor beamColor = tonearmContrast();

    // No shadow under the beam: the arm is a thin part and a soft line behind it only muddies the body.

    // Alloy beam, shaded across its width and lit along the upper edge.
    QLinearGradient tube{hub + (armNormal * (tubeWidth * 0.6)), hub - (armNormal * (tubeWidth * 0.6))};
    tube.setColorAt(0.00, beamColor.lighter(118));
    tube.setColorAt(0.35, beamColor.darker(112));
    tube.setColorAt(0.72, beamColor.darker(150));
    tube.setColorAt(1.00, beamColor.darker(205));
    QPen armPen{QBrush{tube}, tubeWidth};
    armPen.setCapStyle(Qt::RoundCap);
    painter.setPen(armPen);
    painter.drawLine(backEnd, armEnd);

    painter.setPen(QPen{QColor{255, 255, 255, 190}, std::max(1.0, tubeWidth * 0.24)});
    painter.drawLine(backEnd - (armNormal * (tubeWidth * 0.40)) + (armDir * (tubeWidth * 1.2)),
                     armEnd - (armNormal * (tubeWidth * 0.40)) - (armDir * (tubeWidth * 1.0)));

    // Counterweight riding on the back of the beam.
    painter.save();
    painter.translate(backEnd);
    painter.rotate(armAngle * 180.0 / Pi);

    const qreal weightWidth = side * 0.028;
    QLinearGradient weightGradient{QPointF{0.0, -weightWidth / 2.0}, QPointF{0.0, weightWidth / 2.0}};
    weightGradient.setColorAt(0.00, beamColor.lighter(104));
    weightGradient.setColorAt(0.30, beamColor.darker(128));
    weightGradient.setColorAt(1.00, beamColor.darker(190));
    painter.setBrush(weightGradient);
    painter.setPen(QPen{beamColor.darker(220), 1.0});
    painter.drawRoundedRect(QRectF{-weightLength, -weightWidth / 2.0, weightLength, weightWidth}, weightWidth * 0.30,
                            weightWidth * 0.30);

    // Accent ring near the tail of the counterweight.
    painter.setPen(QPen{QColor{m_accent.red(), m_accent.green(), m_accent.blue(), 80}, std::max(1.0, side * 0.0020)});
    painter.drawLine(QPointF{-weightLength + (weightWidth * 0.30), -weightWidth * 0.32},
                     QPointF{-weightLength + (weightWidth * 0.30), weightWidth * 0.32});
    painter.restore();

    // Pivot cap sitting on the bearing housing: a machined two tier disc.
    const qreal pivotRadius = side * 0.019;
    painter.setPen(Qt::NoPen);

    painter.setBrush(QColor{58, 59, 68});
    painter.setPen(QPen{QColor{18, 18, 24, 180}, 1.0});
    painter.drawEllipse(hub, pivotRadius, pivotRadius);

    QRadialGradient capGradient{hub + QPointF{-side * 0.005, -side * 0.006}, pivotRadius * 1.5};
    capGradient.setColorAt(0.0, QColor{176, 178, 190});
    capGradient.setColorAt(0.70, QColor{128, 130, 142});
    capGradient.setColorAt(1.0, QColor{92, 94, 106});
    painter.setBrush(capGradient);
    painter.setPen(QPen{QColor{28, 28, 35, 150}, 1.0});
    painter.drawEllipse(hub, pivotRadius * 0.74, pivotRadius * 0.74);

    // Status light on the bearing, bright while playing.
    painter.setBrush(QColor{m_accent.red(), m_accent.green(), m_accent.blue(), m_playing ? 205 : 55});
    painter.setPen(Qt::NoPen);
    painter.drawEllipse(hub + QPointF{side * 0.006, -side * 0.006}, side * 0.0032, side * 0.0032);

    // Cartridge: one straight rod from the pivot to the groove. The shell continues the beam without
    // any offset, so the arm reads as a single straight piece with the stylus on the contact point.
    painter.save();
    painter.translate(armEnd);
    painter.rotate(armAngle * 180.0 / Pi);

    const qreal headLength = std::max(8.0, side * 0.046);
    const qreal headWidth  = std::max(3.0, side * 0.020);

    QLinearGradient headGradient{QPointF{0.0, -headWidth / 2.0}, QPointF{0.0, headWidth / 2.0}};
    headGradient.setColorAt(0.00, beamColor.lighter(lightPage ? 124 : 110));
    headGradient.setColorAt(0.42, beamColor.darker(lightPage ? 112 : 132));
    headGradient.setColorAt(1.00, beamColor.darker(lightPage ? 158 : 190));
    painter.setBrush(headGradient);
    painter.setPen(QPen{beamColor.darker(lightPage ? 176 : 215), 1.0});
    painter.drawRoundedRect(QRectF{-headLength, -headWidth / 2.0, headLength * 0.92, headWidth}, headWidth * 0.30,
                            headWidth * 0.30);

    // Accent seam along the shell, tying the head to the rest of the deck.
    painter.setPen(QPen{QColor{m_accent.red(), m_accent.green(), m_accent.blue(), 130}, std::max(1.0, side * 0.0018)});
    painter.drawLine(QPointF{-headLength * 0.90, 0.0}, QPointF{-headLength * 0.14, 0.0});

    // Stylus tip, the one point that touches the groove.
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor{255, 255, 255});
    painter.drawEllipse(QPointF{0.0, 0.0}, std::max(1.2, side * 0.0026), std::max(1.2, side * 0.0026));
    painter.restore();
}

FullScreenNowPlaying::FullScreenNowPlaying(PlayerController* playerController, CoverProvider* coverProvider,
                                           MusicLibrary* library, PlaylistHandler* playlistHandler,
                                           SettingsManager* settings,
                                           std::shared_ptr<NetworkAccessManager> networkManager, QWidget* parent)
    : QWidget{parent, Qt::Window}
    , m_playerController{playerController}
    , m_coverProvider{coverProvider}
    , m_library{library}
    , m_playlistHandler{playlistHandler}
    , m_settings{settings}
    , m_networkManager{std::move(networkManager)}
    , m_hasArtwork{false}
    , m_trackListPlaylist{nullptr}
    , m_trackListPanel{nullptr}
    , m_trackListTitle{nullptr}
    , m_trackListView{nullptr}
    , m_trackListCount{nullptr}
    , m_trackListClose{nullptr}
    , m_trackListAnimation{nullptr}
    , m_trackListOpen{false}
    , m_trackListWidth{0}
    , m_turntable{nullptr}
    , m_lyrics{nullptr}
    , m_topBar{nullptr}
    , m_topBarFade{nullptr}
    , m_hoverTip{nullptr}
    , m_shortcutPanel{nullptr}
    , m_idleTimer{nullptr}
    , m_chromeVisible{true}
    , m_title{nullptr}
    , m_meta{nullptr}
    , m_upNext{nullptr}
    , m_elapsed{nullptr}
    , m_total{nullptr}
    , m_backgroundTimer{nullptr}
    , m_coverWatcher{nullptr}
    , m_onlineArtworkFinder{nullptr}
    , m_lyricOffset{0}
    , m_savedLyricOffset{0}
    , m_lyricOffsetConfirmTimer{nullptr}
    , m_lyricOffsetBar{nullptr}
    , m_lyricOffsetText{nullptr}
    , m_lyricOffsetSave{nullptr}
    , m_lyricOffsetDiscard{nullptr}
    , m_lyricOffsetReset{nullptr}
    , m_seek{nullptr}
    , m_volume{nullptr}
    , m_collapse{nullptr}
    , m_fullScreenButton{nullptr}
    , m_trackListButton{nullptr}
    , m_prev{nullptr}
    , m_playPause{nullptr}
    , m_next{nullptr}
    , m_mode{nullptr}
    , m_modeMenu{nullptr}
    , m_volumeIcon{nullptr}
    , m_bottomBar{nullptr}
    , m_seeking{false}
    , m_lastVolume{1.0}
    , m_collapsing{false}
{
    setObjectName(QStringLiteral("FullScreenNowPlaying"));
    setWindowTitle(QStringLiteral("正在播放"));
    setMinimumSize(680, 460);
    setFocusPolicy(Qt::StrongFocus);

    // The page paints its whole surface itself, so the window can skip the background erase that would
    // otherwise fill every pixel before each repaint.
    setAttribute(Qt::WA_OpaquePaintEvent, true);

    buildUi();
    buildTrackListPanel();
    applyPageTheme();
    connectPlayer();

    currentTrackChanged(m_playerController->currentTrack());
    playStateChanged(m_playerController->playState());
    updatePlayMode();
    outputVolumeChanged(m_settings->value<Settings::Core::OutputVolume>());

    const bool volumeEnabled = m_settings->value<Settings::Core::VolumeControlEnabled>();
    m_volume->setVisible(volumeEnabled);
    m_volumeIcon->setVisible(volumeEnabled);
}

FullScreenNowPlaying::~FullScreenNowPlaying() = default;

void FullScreenNowPlaying::showNowPlaying()
{
    m_collapsing = false;
    setWindowOpacity(1.0);

    // The page opens on the display the player is on, not on whichever screen the system considers
    // primary: on a multi monitor desk the artwork stays where the user is looking.
    QScreen* targetScreen{nullptr};

    if(QWidget* anchor = parentWidget()) {
        targetScreen = anchor->screen();
    }
    if(!targetScreen) {
        targetScreen = screen();
    }

    if(targetScreen) {
        if(windowHandle()) {
            windowHandle()->setScreen(targetScreen);
        }
        if(!isFullScreen()) {
            setGeometry(targetScreen->availableGeometry());
        }
    }

    if(!isVisible()) {
        // The player opens maximised: the window keeps its system title bar and buttons
        showMaximized();
    }
    else if(isMinimized()) {
        setWindowState(windowState() & ~Qt::WindowMinimized);
    }

    raise();
    activateWindow();
    setFocus();
}

void FullScreenNowPlaying::buildUi()
{
    // Colours are not set here: @fn applyPageTheme resolves the whole surface from the palette once
    // every widget exists, and re-runs whenever the theme or the artwork palette changes.

    auto* root = new QVBoxLayout{this};
    root->setContentsMargins(38, 18, 38, 26);
    root->setSpacing(0);

    m_topBar = new QWidget{this};
    m_topBar->setObjectName(QStringLiteral("topBar"));
    m_topBarFade = new QGraphicsOpacityEffect{m_topBar};
    m_topBarFade->setOpacity(1.0);
    m_topBar->setGraphicsEffect(m_topBarFade);

    auto* topBar = new QHBoxLayout{m_topBar};
    topBar->setContentsMargins(0, 0, 0, 0);
    topBar->setSpacing(10);

    m_collapse = new QToolButton{this};
    m_collapse->setIconSize(QSize{24, 24});
    m_collapse->setFixedSize(44, 44);
    m_collapse->setCursor(Qt::PointingHandCursor);
    setControlTip(m_collapse, QStringLiteral("退出全屏播放 (Esc)"));
    QObject::connect(m_collapse, &QToolButton::clicked, this, &FullScreenNowPlaying::exitNowPlaying);

    m_fullScreenButton = new QToolButton{this};
    m_fullScreenButton->setIconSize(QSize{21, 21});
    m_fullScreenButton->setFixedSize(40, 40);
    m_fullScreenButton->setCursor(Qt::PointingHandCursor);
    setControlTip(m_fullScreenButton, QStringLiteral("全屏 / 退出全屏 (F11)"));
    m_fullScreenButton->setAutoRaise(true);
    QObject::connect(m_fullScreenButton, &QToolButton::clicked, this, &FullScreenNowPlaying::toggleWindowMode);

    topBar->addWidget(m_collapse);
    topBar->addStretch();
    topBar->addWidget(m_fullScreenButton);

    root->addWidget(m_topBar);
    root->addSpacing(12);

    // The surface is split down the middle: the record on the left, the words on the right.
    auto* content = new QHBoxLayout;
    content->setContentsMargins(0, 0, 0, 0);
    content->setSpacing(40);

    m_turntable = new Turntable{this};
    QObject::connect(m_turntable, &Turntable::clicked, this, [this]() { m_playerController->playPause(); });
    QObject::connect(m_turntable, &Turntable::contextMenuRequested, this, &FullScreenNowPlaying::showCoverMenu);
    m_turntable->setAccentBias(static_cast<Settings::Gui::Internal::AccentBias>(
        m_settings->value<Settings::Gui::Internal::NowPlayingAccentBias>()));
    content->addWidget(m_turntable, 1);

    auto* right = new QVBoxLayout;
    right->setContentsMargins(0, 0, 0, 0);
    right->setSpacing(4);

    QFont titleFont{font()};
    titleFont.setPixelSize(std::max(16, qRound(24 * fontScale())));
    titleFont.setWeight(QFont::DemiBold);

    QFont metaFont{font()};
    metaFont.setPixelSize(std::max(11, qRound(14 * fontScale())));

    QFont upNextFont{font()};
    upNextFont.setPixelSize(std::max(10, qRound(12 * fontScale())));

    m_title = new QLabel{this};
    m_title->setFont(titleFont);
    m_title->setAlignment(Qt::AlignHCenter);
    // Double clicking the heading opens the tag editor for this song, which is where a listener who
    // wants to fix a wrong title would aim anyway.
    m_title->installEventFilter(this);

    // Artist and album share one line, so the heading takes two rows instead of three and the lyrics
    // sit right below it instead of a screenful away.
    m_meta = new QLabel{this};
    m_meta->setFont(metaFont);
    m_meta->setAlignment(Qt::AlignHCenter);

    // What plays next, so shuffle and repeat are readable without opening the playlist.
    m_upNext = new QLabel{this};
    m_upNext->setFont(upNextFont);
    m_upNext->setAlignment(Qt::AlignHCenter);
    m_upNext->hide();

    right->addWidget(m_title, 0, Qt::AlignHCenter);
    right->addWidget(m_meta, 0, Qt::AlignHCenter);
    right->addWidget(m_upNext, 0, Qt::AlignHCenter);
    right->addSpacing(18);

    m_lyrics = new LyricScroller{this};
    m_lyrics->setScaleFactor(fontScale());
    QObject::connect(m_lyrics, &LyricScroller::seekRequested, this,
                     [this](uint64_t ms) { seekTo(static_cast<int>(ms)); });
    // The lyric column offers the lookup itself when it has nothing to show: that is where a listener
    // notices the missing lyrics, so it is where the way to fetch them belongs.
    QObject::connect(m_lyrics, &LyricScroller::onlineSearchRequested, this, &FullScreenNowPlaying::searchOnlineLyrics);
    QObject::connect(m_lyrics, &LyricScroller::lyricsOffsetWheelRequested, this,
                     [this](int steps, bool fine) { nudgeLyricOffset(steps * (fine ? 10 : LyricOffsetStepMs)); });

    right->addWidget(m_lyrics, 1);

    content->addLayout(right, 1);

    root->addLayout(content, 1);
    root->addSpacing(20);

    m_bottomBar = new QWidget{this};

    auto* bottomLayout = new QVBoxLayout{m_bottomBar};
    bottomLayout->setContentsMargins(0, 0, 0, 0);
    bottomLayout->setSpacing(8);

    QFont timeFont{font()};
    timeFont.setPixelSize(std::max(10, qRound(12 * fontScale())));

    m_elapsed = new QLabel{QStringLiteral("0:00"), this};
    m_elapsed->setFont(timeFont);

    m_elapsed->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_elapsed->setFixedWidth(48);

    m_total = new QLabel{QStringLiteral("0:00"), this};
    m_total->setFont(timeFont);

    m_total->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_total->setFixedWidth(48);

    m_seek = new Slider{Qt::Horizontal, this};
    m_seek->setRange(0, 0);
    m_seek->setSingleStep(1000);
    m_seek->setPageStep(SeekStepMs);
    setControlTip(m_seek, QStringLiteral("拖动调整进度 · 滚轮 ±5 秒 · Shift+滚轮 ±1 秒"));

    QObject::connect(m_seek, &QSlider::sliderPressed, this, [this]() { m_seeking = true; });
    QObject::connect(m_seek, &QSlider::valueChanged, this, [this](int value) {
        if(m_seeking) {
            m_elapsed->setText(formatTime(static_cast<uint64_t>(value)));
            // The lyrics follow the thumb so the user can see where a jump lands before letting go.
            m_lyrics->setPosition(static_cast<uint64_t>(value));
        }
    });
    QObject::connect(m_seek, &QSlider::sliderReleased, this, [this]() {
        m_seeking = false;
        seekTo(m_seek->value());
    });

    auto* seekRow = new QHBoxLayout;
    seekRow->setContentsMargins(0, 0, 0, 0);
    seekRow->setSpacing(12);
    seekRow->addWidget(m_elapsed);
    seekRow->addWidget(m_seek, 1);
    seekRow->addWidget(m_total);

    bottomLayout->addLayout(seekRow);
    bottomLayout->addSpacing(6);

    auto* controls = new QGridLayout;
    controls->setContentsMargins(0, 0, 0, 0);
    controls->setColumnStretch(0, 1);
    controls->setColumnStretch(1, 0);
    controls->setColumnStretch(2, 1);

    m_mode = new QToolButton{this};
    m_mode->setIconSize(QSize{26, 26});
    m_mode->setFixedSize(TransportButtonSize, TransportButtonSize);
    m_mode->setCursor(Qt::PointingHandCursor);
    QObject::connect(m_mode, &QToolButton::clicked, this, [this] {
        if(m_modeMenu && m_modeMenu->isVisible()) {
            m_modeMenu->close();
            return;
        }

        if(!m_modeMenu) {
            m_modeMenu = new PlaybackModeMenu{this};
            QObject::connect(m_modeMenu, &PlaybackModeMenu::modeSelected, this,
                             [this](Playlist::PlayModes mode) { m_playerController->setPlayMode(mode); });
        }
        m_modeMenu->setPlayMode(m_playerController->playMode());
        m_modeMenu->showAbove(m_mode);
    });

    m_prev = new QToolButton{this};
    m_prev->setIcon(themedIcon(Constants::Icons::Prev));
    m_prev->setIconSize(QSize{26, 26});
    m_prev->setFixedSize(TransportButtonSize, TransportButtonSize);
    m_prev->setCursor(Qt::PointingHandCursor);
    setControlTip(m_prev, QStringLiteral("上一首"));
    QObject::connect(m_prev, &QToolButton::clicked, this, [this]() { m_playerController->previous(); });

    m_playPause = new QToolButton{this};
    m_playPause->setObjectName(QStringLiteral("playPause"));
    m_playPause->setIconSize(QSize{28, 28});
    m_playPause->setFixedSize(64, 64);
    m_playPause->setCursor(Qt::PointingHandCursor);
    QObject::connect(m_playPause, &QToolButton::clicked, this, [this]() { m_playerController->playPause(); });

    m_next = new QToolButton{this};
    m_next->setIcon(themedIcon(Constants::Icons::Next));
    m_next->setIconSize(QSize{26, 26});
    m_next->setFixedSize(TransportButtonSize, TransportButtonSize);
    m_next->setCursor(Qt::PointingHandCursor);
    setControlTip(m_next, QStringLiteral("下一首"));
    QObject::connect(m_next, &QToolButton::clicked, this, [this]() { m_playerController->next(); });

    auto* centre = new QHBoxLayout;
    centre->setContentsMargins(0, 0, 0, 0);
    centre->setSpacing(TransportSpacing);
    // The mode button opens the transport group: it leads with the same size and styling as the
    // skip controls so the row reads as one family of buttons.
    centre->addWidget(m_mode);
    centre->addWidget(m_prev);
    centre->addWidget(m_playPause);
    centre->addWidget(m_next);
    // The left side carries one button more than the right, so the play button is balanced back
    // onto the centre line of the window with an equal width of empty space on the right.
    centre->addSpacing(TransportButtonSize + TransportSpacing);

    m_volumeIcon = new QToolButton{this};
    m_volumeIcon->setIconSize(QSize{20, 20});
    m_volumeIcon->setFixedSize(36, 36);
    m_volumeIcon->setCursor(Qt::PointingHandCursor);
    QObject::connect(m_volumeIcon, &QToolButton::clicked, this, &FullScreenNowPlaying::toggleMute);

    m_volume = new Slider{Qt::Horizontal, this};
    m_volume->setRange(0, 100);
    m_volume->setFixedWidth(110);
    setControlTip(m_volume, QStringLiteral("滚轮 ±5% · Shift+滚轮 ±1% · 点击喇叭或按 M 静音"));
    QObject::connect(m_volume, &QSlider::valueChanged, this, [this](int value) {
        if(value > 0) {
            m_lastVolume = static_cast<double>(value) / 100.0;
        }
        m_settings->set<Settings::Core::OutputVolume>(static_cast<double>(value) / 100.0);
    });

    auto* volumeBox = new QHBoxLayout;
    volumeBox->setContentsMargins(0, 0, 0, 0);
    volumeBox->setSpacing(6);
    volumeBox->addWidget(m_volumeIcon);
    volumeBox->addWidget(m_volume);

    // The output level rides beside the transport instead of out in the right corner, which belongs to
    // the playlist entry. A spacer as wide as the level cluster on the left counterweights it, keeping
    // the transport group on the centre line of the window.
    constexpr int VolumeClusterSpacing = 28;
    const int volumeClusterWidth       = 36 + 6 + 110;

    auto* centreRow = new QHBoxLayout;
    centreRow->setContentsMargins(0, 0, 0, 0);
    centreRow->setSpacing(VolumeClusterSpacing);
    centreRow->addSpacing(volumeClusterWidth);
    centreRow->addLayout(centre);
    centreRow->addLayout(volumeBox);

    controls->addLayout(centreRow, 0, 1, Qt::AlignVCenter);

    bottomLayout->addLayout(controls);

    root->addWidget(m_bottomBar);

    // The list entry sits in the bottom right corner of the surface, floating above the layout so
    // it keeps a fixed margin instead of following the centred control bar.
    m_trackListButton = new QToolButton{this};
    m_trackListButton->setObjectName(QStringLiteral("trackListButton"));
    m_trackListButton->setIcon(themedIcon(Constants::Icons::PlaylistPlay));
    m_trackListButton->setIconSize(QSize{22, 22});
    m_trackListButton->setFixedSize(TrackListButtonSize, TrackListButtonSize);
    m_trackListButton->setCursor(Qt::PointingHandCursor);
    setControlTip(m_trackListButton, QStringLiteral("音乐列表 (L)"));
    QObject::connect(m_trackListButton, &QToolButton::clicked, this, &FullScreenNowPlaying::toggleTrackList);
    m_trackListButton->raise();

    // Read-outs above the transport: a frosted glass pill that follows the pointer, used for the slider
    // values and for every control's hint so nothing falls back to the flat native tooltip.
    m_hoverTip = new GlassTip{this};

    m_idleTimer = new QTimer{this};
    m_idleTimer->setSingleShot(true);
    m_idleTimer->setInterval(IdleHideMs);
    QObject::connect(m_idleTimer, &QTimer::timeout, this, [this]() { setChromeVisible(false); });

    // Resizing fires a new size on every mouse move; the backdrop is rebuilt once the drag settles.
    m_backgroundTimer = new QTimer{this};
    m_backgroundTimer->setSingleShot(true);
    m_backgroundTimer->setInterval(90);
    QObject::connect(m_backgroundTimer, &QTimer::timeout, this, &FullScreenNowPlaying::refreshBackground);

    buildShortcutPanel();
    buildLyricOffsetBar();
}

void FullScreenNowPlaying::buildShortcutPanel()
{
    m_shortcutPanel = new QFrame{this};
    m_shortcutPanel->setObjectName(QStringLiteral("shortcutPanel"));
    m_shortcutPanel->setAttribute(Qt::WA_StyledBackground, true);
    m_shortcutPanel->hide();

    auto* layout = new QVBoxLayout{m_shortcutPanel};
    layout->setContentsMargins(28, 22, 28, 22);
    layout->setSpacing(14);

    auto* heading = new QLabel{QStringLiteral("快捷键"), m_shortcutPanel};
    QFont headingFont{font()};
    headingFont.setPixelSize(static_cast<int>(18 * fontScale()));
    headingFont.setWeight(QFont::DemiBold);
    heading->setFont(headingFont);

    auto* grid = new QGridLayout;
    grid->setHorizontalSpacing(26);
    grid->setVerticalSpacing(9);
    grid->setColumnStretch(1, 1);

    const struct
    {
        const char* keys;
        const char* action;
    } rows[]{{"? 或 F1", "显示 / 收起本页快捷键"},
             {"空格", "播放 / 暂停"},
             {"← / →", "后退 / 前进 5 秒"},
             {"Shift + ← / →", "微调 1 秒"},
             {"[ / ] 或滚轮", "歌词提前 / 延后 50 毫秒（Shift 微调）"},
             {"↑ / ↓", "音量 ±5%"},
             {"M", "静音切换"},
             {"E / 双击歌名", "编辑歌曲信息（可同时改名）"},
             {"滚轮", "进度 ±5 秒 · 音量 ±5%"},
             {"F11 / 双击画面", "全屏切换"},
             {"右键封面 / C", "查看大图 / 另存 / 在线搜索 / 更换封面 / 编辑信息"},
             {"Esc", "退出正在播放"}};

    QFont keyFont{font()};
    keyFont.setPixelSize(static_cast<int>(13 * fontScale()));
    keyFont.setWeight(QFont::DemiBold);

    QFont actionFont{font()};
    actionFont.setPixelSize(static_cast<int>(12 * fontScale()));

    int row = 0;
    for(const auto& entry : rows) {
        auto* key = new QLabel{QString::fromUtf8(entry.keys), m_shortcutPanel};
        key->setFont(keyFont);
        key->setObjectName(QStringLiteral("shortcutKey"));

        auto* action = new QLabel{QString::fromUtf8(entry.action), m_shortcutPanel};
        action->setFont(actionFont);
        action->setObjectName(QStringLiteral("shortcutAction"));

        grid->addWidget(key, row, 0);
        grid->addWidget(action, row, 1);
        ++row;
    }

    layout->addWidget(heading);
    layout->addLayout(grid);
}

/*!
 * The cheat sheet is built once and shown on demand, so it costs nothing until it is asked for.
 */
void FullScreenNowPlaying::toggleShortcutPanel()
{
    if(!m_shortcutPanel) {
        return;
    }

    if(m_shortcutPanel->isVisible()) {
        m_shortcutPanel->hide();
        return;
    }

    const auto colours = pageColours();
    const auto rgba    = [](const QColor& colour, int alpha) {
        return QStringLiteral("rgba(%1, %2, %3, %4)")
            .arg(colour.red())
            .arg(colour.green())
            .arg(colour.blue())
            .arg(alpha);
    };

    m_shortcutPanel->setStyleSheet(
        QStringLiteral("QFrame#shortcutPanel { background: %1; border: 1px solid %2; border-radius: 14px; }"
                       "QLabel { background: transparent; color: %3; }"
                       "QLabel#shortcutKey { color: %4; }"
                       "QLabel#shortcutAction { color: %5; }")
            .arg(rgba(colours.panel, 246), rgba(colours.text, 26), colours.text.name(), colours.accent.name(),
                 rgba(colours.text, 200)));

    m_shortcutPanel->adjustSize();
    const QSize hint  = m_shortcutPanel->sizeHint();
    const QSize panel = QSize{std::min(hint.width(), width() - 80), hint.height()};
    m_shortcutPanel->setGeometry(QRect{QPoint{(width() - panel.width()) / 2, (height() - panel.height()) / 3}, panel});
    m_shortcutPanel->show();
    m_shortcutPanel->raise();
}

/*!
 * The application palette changes on every theme switch and on every cover change, since the artwork
 * palette controller rebuilds it. Qt delivers that as a palette change event, which is the hook this
 * page uses to pull itself back into step with the rest of the interface.
 */
void FullScreenNowPlaying::changeEvent(QEvent* event)
{
    const bool paletteEvent = event->type() == QEvent::PaletteChange;

    QWidget::changeEvent(event);

    if(paletteEvent) {
        applyPageTheme();
    }
}

/*!
 * Resolves the whole surface from the application palette: page background, text, transport accents
 * and the drawer all come from the same roles the rest of the application uses, so a theme switch or
 * a change of the artwork palette reaches this window as well.
 *
 * The chassis keeps the theme's tone but stays a machine body: under a light page it is darkened,
 * under a dark page lifted slightly, which is what keeps the deck separated from the surface behind
 * it while staying in the same family.
 */
void FullScreenNowPlaying::applyPageTheme()
{
    const auto colours = pageColours();

    const auto rgba = [](const QColor& colour, int alpha) {
        return QStringLiteral("rgba(%1, %2, %3, %4)")
            .arg(colour.red())
            .arg(colour.green())
            .arg(colour.blue())
            .arg(alpha);
    };

    const QString hoverFill   = rgba(colours.text, 22);
    const QString pressFill   = rgba(colours.text, 42);
    const QString accentFill  = rgba(colours.accent, 255);
    const QString accentHover = rgba(colours.accent, 236);
    const QString chipFill    = rgba(colours.text, 30);
    const QString chipHover   = rgba(colours.text, 52);
    const QString chipPress   = rgba(colours.text, 74);
    const QString grooveFill  = rgba(colours.text, 48);
    // The drawer stays on the theme surface one step above or below the page: the album colour belongs to
    // the pressing, and letting the panel borrow it too is what made the window read as one flat wash.
    const QColor artworkTone   = (m_turntable != nullptr) ? m_turntable->accent() : colours.accent;
    const QColor panelTone     = colours.lightPage() ? colours.window.lighter(104) : colours.window.lighter(114);
    const QString panelFill    = rgba(panelTone, colours.lightPage() ? 248 : 240);
    const QString panelLine    = rgba(colours.text, 46);
    const QString scrollHandle = rgba(colours.text, 58);
    const QString scrollHover  = rgba(colours.text, 96);

    QString style{QStringLiteral("QToolButton { border: none; background: transparent; }")};
    style += QStringLiteral("QToolButton:hover { background: %1; border-radius: 20px; }").arg(hoverFill);
    style += QStringLiteral("QToolButton:pressed { background: %1; border-radius: 20px; }").arg(pressFill);
    style += QStringLiteral("QToolButton#playPause { background: %1; border-radius: 32px; }").arg(accentFill);
    style += QStringLiteral("QToolButton#playPause:hover { background: %1; border-radius: 32px; }").arg(accentHover);
    style += QStringLiteral("QToolButton#trackListButton { background: %1; border-radius: 22px; }").arg(chipFill);
    style
        += QStringLiteral("QToolButton#trackListButton:hover { background: %1; border-radius: 22px; }").arg(chipHover);
    style += QStringLiteral("QToolButton#trackListButton:pressed { background: %1; border-radius: 22px; }")
                 .arg(chipPress);
    style += QStringLiteral("QSlider::groove:horizontal { height: 4px; background: %1; border-radius: 2px; }")
                 .arg(grooveFill);
    style += QStringLiteral("QSlider::sub-page:horizontal { height: 4px; background: %1; border-radius: 2px; }")
                 .arg(accentFill);
    style += QStringLiteral("QSlider::handle:horizontal { width: 12px; margin: -4px 0; border-radius: 6px;"
                            " background: %1; }")
                 .arg(accentFill);
    setStyleSheet(style);

    m_title->setStyleSheet(QStringLiteral("color: %1;").arg(rgba(colours.text, 240)));
    m_meta->setStyleSheet(QStringLiteral("color: %1;").arg(rgba(colours.text, 176)));
    m_elapsed->setStyleSheet(QStringLiteral("color: %1;").arg(rgba(colours.text, 150)));
    m_total->setStyleSheet(QStringLiteral("color: %1;").arg(rgba(colours.text, 150)));
    m_upNext->setStyleSheet(QStringLiteral("color: %1;").arg(rgba(colours.text, 132)));

    if(m_hoverTip) {
        QFont tipFont{font()};
        tipFont.setPixelSize(std::max(11, qRound(13 * fontScale())));
        m_hoverTip->setTipFont(tipFont);
        m_hoverTip->setTheme(colours.text, !colours.lightPage());
    }

    if(m_trackListPanel) {
        QString panelStyle{QStringLiteral("QWidget#trackListPanel { background-color: %1; border: 1px solid %2;"
                                          " border-radius: 20px; }")
                               .arg(panelFill)
                               .arg(panelLine)};
        panelStyle += QStringLiteral("QLabel { background: transparent; }");
        panelStyle += QStringLiteral("QListWidget { background: transparent; border: none; outline: none;"
                                     " border-radius: 0 0 20px 20px; }");
        panelStyle += QStringLiteral("QScrollBar:vertical { width: 8px; margin: 6px 4px 6px 0;"
                                     " background: transparent; }");
        panelStyle += QStringLiteral("QScrollBar::handle:vertical { min-height: 40px; border-radius: 4px;"
                                     " background: %1; }")
                          .arg(scrollHandle);
        panelStyle += QStringLiteral("QScrollBar::handle:vertical:hover { background: %1; }").arg(scrollHover);
        panelStyle += QStringLiteral("QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }");
        panelStyle += QStringLiteral("QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical {"
                                     " background: transparent; }");
        m_trackListPanel->setStyleSheet(panelStyle);
    }

    if(m_trackListTitle) {
        m_trackListTitle->setStyleSheet(QStringLiteral("color: %1;").arg(rgba(colours.text, 240)));
    }
    if(m_trackListCount) {
        m_trackListCount->setStyleSheet(QStringLiteral("color: %1;").arg(rgba(colours.text, 128)));
    }
    if(m_trackListClose) {
        m_trackListClose->setIcon(themedIcon(Constants::Icons::Close));
    }

    if(m_lyricOffsetBar) {
        QString barStyle
            = QStringLiteral("QFrame#lyricOffsetBar { background: %1; border: 1px solid %2; border-radius: 14px; }")
                  .arg(panelFill, panelLine);
        barStyle += QStringLiteral("QLabel { background: transparent; color: %1; }").arg(rgba(colours.text, 236));
        barStyle += QStringLiteral("QPushButton { background: %1; color: %2; border: none; border-radius: 8px;"
                                   " padding: 5px 12px; }")
                        .arg(chipFill, rgba(colours.text, 240));
        barStyle += QStringLiteral("QPushButton:hover { background: %1; }").arg(chipHover);
        barStyle += QStringLiteral("QPushButton:pressed { background: %1; }").arg(chipPress);
        barStyle += QStringLiteral("QPushButton#lyricOffsetSave { background: %1; color: %2; }")
                        .arg(accentFill, rgba(colours.onAccent, 255));
        barStyle += QStringLiteral("QPushButton#lyricOffsetSave:hover { background: %1; }").arg(accentHover);
        m_lyricOffsetBar->setStyleSheet(barStyle);
    }

    m_collapse->setIcon(windowGlyphIcon(WindowGlyph::ChevronDown, colours.text));
    m_fullScreenButton->setIcon(windowGlyphIcon(WindowGlyph::FullScreen, colours.text));
    m_trackListButton->setIcon(themedIcon(Constants::Icons::PlaylistPlay));

    updatePlayState();
    updatePlayMode();
    updateVolumeIcon();

    if(m_turntable) {
        m_turntable->refreshTheme();
    }
    if(m_lyrics) {
        m_lyrics->update();
    }

    update();
}

void FullScreenNowPlaying::connectPlayer()
{
    QObject::connect(m_playerController, &PlayerController::currentTrackChanged, this,
                     &FullScreenNowPlaying::currentTrackChanged);
    QObject::connect(m_playerController, &PlayerController::currentTrackUpdated, this, [this](const Track&) {
        updateTrackInfo();
        loadCover();
    });
    QObject::connect(m_playerController, &PlayerController::playStateChanged, this,
                     &FullScreenNowPlaying::playStateChanged);
    QObject::connect(m_playerController, &PlayerController::positionChanged, this,
                     &FullScreenNowPlaying::positionChanged);
    QObject::connect(m_playerController, &PlayerController::playModeChanged, this,
                     &FullScreenNowPlaying::playModeChanged);

    QObject::connect(m_coverProvider, &CoverProvider::coverAdded, this, &FullScreenNowPlaying::coverAdded,
                     Qt::QueuedConnection);

    m_settings->subscribe<Settings::Core::OutputVolume>(this, [this](double volume) { outputVolumeChanged(volume); });
    m_settings->subscribe<Settings::Core::VolumeControlEnabled>(this, [this](bool enabled) {
        m_volume->setVisible(enabled);
        m_volumeIcon->setVisible(enabled);
    });
    m_settings->subscribe<Settings::Gui::Internal::NowPlayingAccentBias>(this, [this](int bias) {
        if(m_turntable != nullptr) {
            m_turntable->setAccentBias(static_cast<Settings::Gui::Internal::AccentBias>(bias));
        }

        // The backdrop, the chrome and the words are all washed from the accent, so the whole page is
        // re-tinted rather than waiting for the next track. The blurred backdrop is cached by artwork, not
        // by tone, so it is dropped first or the old tint would stay on screen.
        m_background = QPixmap{};
        m_backgroundKey.clear();
        refreshBackground();
        applyPageTheme();
    });
}

void FullScreenNowPlaying::currentTrackChanged(const Track& track)
{
    m_track = track;

    // The full-size cover and the blurred backdrop of the outgoing track are dropped before the new
    // ones are fetched. Skipping this kept a 2048px bitmap per song alive in the cover cache chain and
    // made memory climb over a long listening session.
    m_cover      = QPixmap{};
    m_background = QPixmap{};
    m_backgroundKey.clear();

    updateTrackInfo();
    loadCover();
    loadLyrics();
    updateSeekRange();
    updatePlayingRow();
    updateUpNext();

    // A per-song offset was earned by that song, so it comes back with it. Any unconfirmed adjustment
    // from the previous track is dropped with its confirmation bar.
    m_lyricOffset      = storedLyricOffset();
    m_savedLyricOffset = m_lyricOffset;
    if(m_lyricOffsetConfirmTimer) {
        m_lyricOffsetConfirmTimer->stop();
    }
    hideLyricOffsetBar();
    if(m_lyrics) {
        m_lyrics->setOffset(m_lyricOffset);
    }

    positionChanged(m_playerController->currentPosition());
}

void FullScreenNowPlaying::playStateChanged(Player::PlayState state)
{
    Q_UNUSED(state)
    updatePlayState();
}

void FullScreenNowPlaying::positionChanged(uint64_t ms)
{
    // While the user drags the seek bar the position under the thumb wins: letting the player overwrite
    // it makes the label snap back to the playing position between two pointer moves.
    if(!m_seeking) {
        const QSignalBlocker blocker{m_seek};
        m_seek->setValue(static_cast<int>(std::min<uint64_t>(ms, static_cast<uint64_t>(m_seek->maximum()))));
        m_elapsed->setText(formatTime(ms));
    }

    m_lyrics->setPosition(m_seeking ? static_cast<uint64_t>(m_seek->value()) : ms);
}

void FullScreenNowPlaying::playModeChanged()
{
    updatePlayMode();
    updateUpNext();
}

void FullScreenNowPlaying::coverAdded(const Track& track)
{
    if(m_track.isValid() && track.uniqueFilepath() == m_track.uniqueFilepath()) {
        m_cover = QPixmap{};
        loadCover();
    }
}

void FullScreenNowPlaying::updateTrackInfo()
{
    if(!m_track.isValid()) {
        m_titleText = QStringLiteral("暂无播放");
        m_artistText.clear();
        m_albumText.clear();
    }
    else {
        const QString title = m_track.title();
        m_titleText         = title.isEmpty() ? QFileInfo{m_track.filepath()}.completeBaseName() : title;
        m_artistText        = m_track.artist();
        m_albumText         = m_track.album();
    }

    updateMetadataLabels();
}

void FullScreenNowPlaying::updateMetadataLabels()
{
    // Metadata sits above the lyrics column, so it may use slightly less than that half of the surface.
    const int maxWidth = std::max(240, (width() / 2) - 120);

    const auto elide = [maxWidth](QLabel* label, const QString& text) {
        const QFontMetrics metrics{label->font()};
        label->setText(metrics.elidedText(text, Qt::ElideRight, maxWidth));
    };

    elide(m_title, m_titleText);

    // "Artist · Album", or whichever half of it the track actually carries.
    QString meta;
    if(!m_artistText.isEmpty()) {
        meta = m_artistText;
    }
    if(!m_albumText.isEmpty() && m_albumText != m_titleText) {
        meta += m_artistText.isEmpty() ? m_albumText : (QStringLiteral(" · ") + m_albumText);
    }
    elide(m_meta, meta);
    m_meta->setVisible(!meta.isEmpty());
}

void FullScreenNowPlaying::updatePlayState()
{
    const bool playing = m_playerController->playState() == Player::PlayState::Playing;

    if(m_turntable) {
        m_turntable->setPlaying(playing);
    }

    m_playPause->setIcon(accentIcon(playing ? Constants::Icons::Pause : Constants::Icons::Play));
    setControlTip(m_playPause, playing ? QStringLiteral("暂停") : QStringLiteral("播放"));
}

void FullScreenNowPlaying::updatePlayMode()
{
    const Playlist::PlayModes mode = m_playerController->playMode();

    QString tooltip = QStringLiteral("顺序播放");

    if(mode.testFlag(Playlist::RepeatTrack)) {
        tooltip = QStringLiteral("单曲循环");
    }
    else if(mode.testFlag(Playlist::RepeatPlaylist) || mode.testFlag(Playlist::RepeatAlbum)) {
        tooltip = QStringLiteral("列表循环");
    }
    else if(mode.testFlag(Playlist::ShuffleTracks) || mode.testFlag(Playlist::ShuffleAlbums)
            || mode.testFlag(Playlist::Random)) {
        tooltip = QStringLiteral("随机播放");
    }

    // The glyph is drawn rather than themed, so it can show all four modes in one set of shapes.
    QPalette inkPalette = palette();
    inkPalette.setColor(QPalette::WindowText, pageColours().text);

    m_mode->setIcon(PlaybackModeMenu::modeIcon(mode, inkPalette));
    setControlTip(m_mode, tooltip);

    if(m_modeMenu) {
        m_modeMenu->setPlayMode(mode);
    }
}

void FullScreenNowPlaying::outputVolumeChanged(double volume)
{
    {
        const QSignalBlocker blocker{m_volume};
        m_volume->setValue(static_cast<int>(qRound(volume * 100.0)));
    }

    if(volume > 0.0) {
        m_lastVolume = volume;
    }

    updateVolumeIcon();
}

void FullScreenNowPlaying::updateVolumeIcon()
{
    const double volume  = m_settings->value<Settings::Core::OutputVolume>();
    const char* iconName = Constants::Icons::VolumeHigh;

    if(volume <= 0.001) {
        iconName = Constants::Icons::VolumeMute;
    }
    else if(volume < 0.34) {
        iconName = Constants::Icons::VolumeLow;
    }
    else if(volume < 0.67) {
        iconName = Constants::Icons::VolumeMed;
    }

    m_volumeIcon->setIcon(themedIcon(iconName));
    setControlTip(m_volumeIcon, QStringLiteral("%1 (M) · 当前 %2%")
                                    .arg(volume <= 0.001 ? QStringLiteral("取消静音") : QStringLiteral("静音"))
                                    .arg(static_cast<int>(qRound(volume * 100.0))));
}

void FullScreenNowPlaying::updateSeekRange()
{
    constexpr auto maxPosition = static_cast<uint64_t>(std::numeric_limits<int>::max());
    const uint64_t duration    = m_track.isValid() ? m_track.duration() : 0;

    m_seek->setRange(0, static_cast<int>(std::min(duration, maxPosition)));
    m_total->setText(formatTime(duration));
}

void FullScreenNowPlaying::updateUpNext()
{
    if(!m_upNext) {
        return;
    }

    QString next;

    if(m_playlistHandler) {
        const PlaylistTrack current = m_playerController->currentPlaylistTrack();

        if(current.playlistId.isValid() && current.indexInPlaylist >= 0) {
            if(Playlist* playlist = m_playlistHandler->playlistById(current.playlistId)) {
                // Asking the playlist for its next track keeps the hint honest under shuffle and repeat,
                // instead of guessing from the library order.
                const Track upcoming
                    = playlist->nextTrackFrom(current.indexInPlaylist, 1, m_playerController->playMode());

                if(upcoming.isValid()) {
                    const QString title = upcoming.title().isEmpty() ? QFileInfo{upcoming.filepath()}.completeBaseName()
                                                                     : upcoming.title();
                    const QString artist = upcoming.artist();

                    next = artist.isEmpty() ? QStringLiteral("接下来 · %1").arg(title)
                                            : QStringLiteral("接下来 · %1 - %2").arg(artist, title);
                }
            }
        }
    }

    m_upNext->setText(next);
    m_upNext->setVisible(!next.isEmpty());
}

void FullScreenNowPlaying::loadCover()
{
    if(!m_track.isValid()) {
        m_cover      = QPixmap{};
        m_hasArtwork = false;
        m_turntable->setCover(m_cover);
        m_background = QPixmap{};
        update();
        return;
    }

    // A flat folder can hold hundreds of unrelated songs, and a folder-level cover there belongs to no
    // single track. The page therefore prefers the track's own embedded cover and falls back to the
    // folder image only when the track has none.
    CoverRepository* repository = m_coverProvider->repository();
    const auto preference       = ArtworkSourcePreference::PreferEmbedded;

    QPixmap cover = repository != nullptr ? repository->trackCover(m_track, Track::Cover::Front, preference)
                                          : m_coverProvider->trackCover(m_track, Track::Cover::Front);

    // The cover repository may already hand back the generic placeholder for a track with no artwork,
    // and the page must not sample that stock image for its colours. Compare against the placeholder so
    // the flag is right either way.
    const QPixmap placeholder = m_coverProvider->placeholderCover(Track::Cover::Front);
    m_hasArtwork              = !cover.isNull() && (placeholder.isNull() || cover.cacheKey() != placeholder.cacheKey());

    // A cover fetched online belongs to its album: it is dropped as soon as another album comes up, and
    // otherwise reused, since the repository has nothing for this track and a reload of the page would
    // put the placeholder back.
    const QString lookupKey = artworkLookupKey(m_track);
    if(m_onlineCoverKey != lookupKey) {
        m_onlineCover = QPixmap{};
        m_onlineCoverKey.clear();
    }
    if(!m_hasArtwork && !m_onlineCover.isNull()) {
        cover        = m_onlineCover;
        m_hasArtwork = true;
    }

    if(cover.isNull()) {
        cover = placeholder;
    }

    if(cover.cacheKey() == m_cover.cacheKey()) {
        return;
    }

    m_cover = cover;
    m_turntable->setCover(m_hasArtwork ? cover : QPixmap{});
    refreshBackground();
    applyPageTheme();

    // The record tone changed with the new cover, so the disc tints and the drawer background need
    // to be rebuilt rather than only repainted.
    m_turntable->refreshTheme();

    if(!m_hasArtwork) {
        // Nothing came from the file or its folder, so the sources get a chance before the platter is
        // left blank. The placeholder stays up until an image arrives.
        fetchOnlineArtwork();
        return;
    }

    // The cached cover is sized for the main window's thumbnails, which leaves a soft label on a full
    // screen platter. The full resolution artwork is loaded in the background and swapped in once it
    // arrives, so opening the page is never blocked on reading the file.
    if(m_coverWatcher) {
        auto* previous = dynamic_cast<QFutureWatcher<QPixmap>*>(m_coverWatcher);
        if(previous) {
            previous->cancel();
            previous->deleteLater();
        }
        m_coverWatcher = nullptr;
    }

    auto* watcher         = new QFutureWatcher<QPixmap>{this};
    const Track requested = m_track;

    QObject::connect(watcher, &QFutureWatcher<QPixmap>::finished, this, [this, watcher, requested]() {
        watcher->deleteLater();
        if(m_coverWatcher == watcher) {
            m_coverWatcher = nullptr;
        }

        if(!m_track.isValid() || requested.uniqueFilepath() != m_track.uniqueFilepath()) {
            return;
        }

        QPixmap full = watcher->result();
        if(full.isNull() || full.width() < m_cover.width() || full.height() < m_cover.height()) {
            return;
        }

        // A 4000 px scan buys nothing on screen and costs memory, so it is capped before it is kept.
        if(full.width() > 2048 || full.height() > 2048) {
            full = full.scaled(2048, 2048, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        }

        m_cover = full;
        m_turntable->setCover(m_hasArtwork ? full : QPixmap{});
        refreshBackground();
        applyPageTheme();
        m_turntable->refreshTheme();
    });

    m_coverWatcher = watcher;
    watcher->setFuture(repository != nullptr ? repository->trackCoverFull(requested, Track::Cover::Front, preference)
                                             : m_coverProvider->trackCoverFull(requested, Track::Cover::Front));
}

void FullScreenNowPlaying::loadLyrics()
{
    const QString content          = readLyrics(m_track);
    const QVector<LyricLine> lines = parseLyrics(content);

    m_lyrics->setLyrics(lines, isSynchronised(lines));
}

QString FullScreenNowPlaying::lyricsFilePath() const
{
    // A .lrc beside the audio is what @fn readLocalLyrics looks for first, so the file the dialog writes
    // is the same file the page reads the next time the track is loaded.
    const QFileInfo info{m_track.filepath()};
    if(!info.exists() || !info.isFile()) {
        return {};
    }

    return info.absolutePath() + QStringLiteral("/") + info.completeBaseName() + QStringLiteral(".lrc");
}

void FullScreenNowPlaying::searchOnlineLyrics()
{
    if(!m_track.isValid()) {
        return;
    }

    auto* dialog = new LyricsSearchDialog{m_track.title(), m_track.artist(), m_track.album(),
                                          static_cast<int>(m_track.duration()), this};
    dialog->setAttribute(Qt::WA_DeleteOnClose);

    QObject::connect(dialog, &QDialog::accepted, this, [this, dialog]() {
        const QString content = dialog->lyrics();
        if(!content.trimmed().isEmpty()) {
            applyChosenLyrics(content);
        }
    });

    dialog->open();
}

void FullScreenNowPlaying::applyChosenLyrics(const QString& content)
{
    const QVector<LyricLine> lines = parseLyrics(content);

    // The chosen lyrics go on screen straight away: a track can carry its lyrics in a tag, and that tag
    // would still win over the new file when the page reloads itself, so the page shows the choice now
    // and leaves the file for the next time the track is opened elsewhere.
    m_lyrics->setLyrics(lines, isSynchronised(lines));

    const QString path = lyricsFilePath();
    if(path.isEmpty()) {
        showHoverTip(QStringLiteral("当前播放的是网络流，歌词已显示但无法保存"), m_lyrics, m_lyrics->width() / 2);
        return;
    }

    if(QFileInfo::exists(path)) {
        const auto answer
            = QMessageBox::question(this, QStringLiteral("歌词已存在"),
                                    QStringLiteral("同目录下已有 %1，要覆盖它吗？").arg(QFileInfo{path}.fileName()),
                                    QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if(answer != QMessageBox::Yes) {
            return;
        }
    }

    QFile file{path};
    if(!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        QMessageBox::warning(this, QStringLiteral("无法保存歌词"),
                             QStringLiteral("写入 %1 失败，请检查目录权限。").arg(path));
        return;
    }

    QString payload = content;
    if(!payload.endsWith(QLatin1Char('\n'))) {
        payload += QLatin1Char('\n');
    }

    const bool written = file.write(payload.toUtf8()) >= 0;
    file.close();

    if(!written) {
        QMessageBox::warning(this, QStringLiteral("无法保存歌词"),
                             QStringLiteral("写入 %1 失败，请检查目录权限。").arg(path));
        return;
    }

    showHoverTip(QStringLiteral("歌词已保存到 %1").arg(QFileInfo{path}.fileName()), m_lyrics, m_lyrics->width() / 2);
}

void FullScreenNowPlaying::refreshBackground()
{
    if(m_cover.isNull() || !m_hasArtwork || width() <= 0 || height() <= 0) {
        m_background = QPixmap{};
        m_backgroundKey.clear();
        update();
        return;
    }

    const qreal dpr = devicePixelRatioF();
    const QSize target{width(), height()};
    const QString key
        = QStringLiteral("%1x%2@%3#%4").arg(target.width()).arg(target.height()).arg(dpr).arg(m_cover.cacheKey());

    // Cover changes and window resizes both land here, and the blur is the expensive part: the built
    // pixmap is kept until either the artwork or the pixel size actually changes.
    if(!m_background.isNull() && key == m_backgroundKey) {
        return;
    }
    m_backgroundKey = key;

    QImage image = m_cover.toImage();

    // Halving repeatedly instead of jumping straight to a thumbnail is what keeps the gradient smooth:
    // a single 26 px downscale bands the soft areas of the backdrop.
    while(image.width() > 96 || image.height() > 96) {
        image = image.scaled(std::max(48, image.width() / 2), std::max(48, image.height() / 2), Qt::KeepAspectRatio,
                             Qt::SmoothTransformation);
    }

    const QSize pixelTarget{static_cast<int>(std::round(target.width() * dpr)),
                            static_cast<int>(std::round(target.height() * dpr))};
    const QImage scaled = image.scaled(pixelTarget, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);

    QImage cropped{scaled.copy((scaled.width() - pixelTarget.width()) / 2, (scaled.height() - pixelTarget.height()) / 2,
                               pixelTarget.width(), pixelTarget.height())};

    m_background = QPixmap::fromImage(cropped);
    m_background.setDevicePixelRatio(dpr);
    update();
}

void FullScreenNowPlaying::seekTo(int ms)
{
    m_playerController->seek(static_cast<uint64_t>(std::max(0, ms)));
}

void FullScreenNowPlaying::toggleWindowMode()
{
    if(isFullScreen()) {
        // Back to a maximised window so the system title bar and buttons are available again
        showMaximized();
    }
    else {
        showFullScreen();
    }
}

void FullScreenNowPlaying::setCollapseTargetProvider(std::function<QRect()> provider)
{
    m_collapseTargetProvider = std::move(provider);
}

void FullScreenNowPlaying::exitNowPlaying()
{
    if(m_collapsing) {
        return;
    }

    const QRect target = m_collapseTargetProvider ? m_collapseTargetProvider() : QRect{};

    if(!isVisible() || target.isNull()) {
        // Leaving from a full screen page still hands the screen back, so the next open starts from the
        // ordinary maximised page rather than reopening straight into full screen.
        if(isFullScreen()) {
            showMaximized();
        }
        hide();
        Q_EMIT closed();
        return;
    }

    m_collapsing = true;

    // The live window is maximised or full screen, and neither state can hold an animated geometry, so the
    // page's last frame is handed to a frameless overlay that is free to shrink and fade.
    const QRect startRect{mapToGlobal(QPoint{0, 0}), size()};
    auto* snapshot = new CollapseSnapshot{grab()};
    snapshot->setGeometry(startRect);

    // The main window comes back first, underneath the still untouched page, so the collapsing overlay
    // reveals the artwork it is landing on rather than the desktop.
    Q_EMIT closing();
    snapshot->show();
    snapshot->raise();

    // Same reason as above: the page must not remember its full screen state for the next open.
    if(isFullScreen()) {
        showMaximized();
    }

    hide();

    auto* shrink = new QPropertyAnimation{snapshot, "geometry", snapshot};
    shrink->setDuration(CollapseDurationMs);
    shrink->setStartValue(startRect);
    shrink->setEndValue(target);
    shrink->setEasingCurve(QEasingCurve::InCubic);

    auto* fade = new QVariantAnimation{snapshot};
    fade->setDuration(CollapseDurationMs);
    fade->setStartValue(1.0);
    fade->setEndValue(0.0);
    fade->setEasingCurve(QEasingCurve::InQuad);
    QObject::connect(fade, &QVariantAnimation::valueChanged, snapshot,
                     [snapshot](const QVariant& value) { snapshot->setContentOpacity(value.toReal()); });

    auto* group = new QParallelAnimationGroup{snapshot};
    group->addAnimation(shrink);
    group->addAnimation(fade);

    QObject::connect(group, &QParallelAnimationGroup::finished, this, [this, snapshot]() {
        snapshot->deleteLater();
        m_collapsing = false;
        Q_EMIT closed();
    });

    group->start(QAbstractAnimation::DeleteWhenStopped);
}

void FullScreenNowPlaying::changeVolume(int delta)
{
    const double volume = m_settings->value<Settings::Core::OutputVolume>();
    const double next   = std::clamp(volume + static_cast<double>(delta) / 100.0, 0.0, 1.0);

    m_settings->set<Settings::Core::OutputVolume>(next);
}

void FullScreenNowPlaying::toggleMute()
{
    const double volume = m_settings->value<Settings::Core::OutputVolume>();

    if(volume > 0.001) {
        m_settings->set<Settings::Core::OutputVolume>(0.0);
    }
    else {
        m_settings->set<Settings::Core::OutputVolume>(m_lastVolume > 0.0 ? m_lastVolume : 1.0);
    }
}

void FullScreenNowPlaying::setChromeVisible(bool visible)
{
    if(!m_topBar || !m_bottomBar || !m_topBarFade) {
        return;
    }

    if(m_chromeVisible == visible) {
        if(visible) {
            restartIdleTimer();
        }
        return;
    }

    m_chromeVisible = visible;

    // Only the title strip fades away. The transport strip is the page's controls - play, seek, volume -
    // and it stays on screen at all times: hiding it meant every pause or seek needed a mouse move first.
    // Disabling rather than hiding keeps the layout identical, so the artwork and the lyrics never jump.
    m_topBar->setEnabled(visible);

    if(m_trackListButton) {
        m_trackListButton->setVisible(!m_trackListOpen);
    }

    if(!visible) {
        hideHoverTip();
        if(m_idleTimer) {
            m_idleTimer->stop();
        }
    }

    const qreal from = visible ? 0.0 : 1.0;
    const qreal to   = visible ? 1.0 : 0.0;

    auto* fade = new QPropertyAnimation{m_topBarFade, "opacity", this};
    fade->setDuration(ChromeFadeMs);
    fade->setStartValue(from);
    fade->setEndValue(to);
    fade->setEasingCurve(QEasingCurve::InOutQuad);
    fade->start(QAbstractAnimation::DeleteWhenStopped);

    if(visible) {
        restartIdleTimer();
    }
}

void FullScreenNowPlaying::restartIdleTimer()
{
    if(m_idleTimer && isVisible() && m_chromeVisible) {
        m_idleTimer->start();
    }
}

void FullScreenNowPlaying::showHoverTip(const QString& text, QWidget* anchor, int xPos)
{
    if(!m_hoverTip || !anchor || !isVisible()) {
        return;
    }

    m_hoverTip->showTip(text, anchor, xPos);
}

void FullScreenNowPlaying::setControlTip(QWidget* widget, const QString& text)
{
    if(widget == nullptr) {
        return;
    }

    // The native tooltip is dropped rather than kept as a fallback: it is exactly the flat grey plate the
    // glass pill replaces, and it would also pop up on top of the pill.
    widget->setToolTip({});
    widget->setProperty(ControlTipProperty, text);

    if(!widget->property("ztControlTipInstalled").toBool()) {
        widget->setProperty("ztControlTipInstalled", true);
        widget->installEventFilter(this);
    }
}

void FullScreenNowPlaying::hideHoverTip()
{
    if(m_hoverTip) {
        m_hoverTip->hideTip();
    }
}

void FullScreenNowPlaying::nudgeLyricOffset(int deltaMs)
{
    if(!m_lyrics) {
        return;
    }

    const int next = std::clamp(m_lyricOffset + deltaMs, -3000, 3000);
    if(next == m_lyricOffset) {
        return;
    }

    m_lyricOffset = next;
    m_lyrics->setOffset(m_lyricOffset);
    updateLyricOffsetBar();

    // The value is a preview until the user confirms it. A short pause after the last wheel notch is
    // what turns the floating read-out into a Save / Discard choice.
    if(m_lyricOffsetConfirmTimer) {
        m_lyricOffsetConfirmTimer->start();
    }
    if(m_lyricOffsetBar && m_lyricOffsetBar->isVisible()) {
        layoutLyricOffsetBar();
    }

    showHoverTip(QStringLiteral("歌词偏移 %1 · 未保存").arg(lyricOffsetLabel(m_lyricOffset)), m_lyrics,
                 m_lyrics->width() / 2);
}

bool FullScreenNowPlaying::hasPendingLyricOffset() const
{
    return m_lyricOffset != m_savedLyricOffset;
}

void FullScreenNowPlaying::updateLyricOffsetBar()
{
    if(!m_lyricOffsetText) {
        return;
    }

    m_lyricOffsetText->setText(QStringLiteral("歌词偏移 %1 · 未保存").arg(lyricOffsetLabel(m_lyricOffset)));
}

void FullScreenNowPlaying::layoutLyricOffsetBar()
{
    if(!m_lyricOffsetBar || !m_lyrics) {
        return;
    }

    m_lyricOffsetBar->adjustSize();
    const QSize hint       = m_lyricOffsetBar->sizeHint();
    const QRect lyricsRect = QRect{m_lyrics->mapTo(this, QPoint{0, 0}), m_lyrics->size()};
    const int available    = std::max(220, lyricsRect.width() - 24);
    const int barWidth     = std::min(hint.width(), available);
    const int x            = lyricsRect.center().x() - (barWidth / 2);
    const int y            = std::max(0, lyricsRect.bottom() - hint.height() - 16);

    m_lyricOffsetBar->setGeometry(QRect{QPoint{x, y}, QSize{barWidth, hint.height()}});
}

void FullScreenNowPlaying::showLyricOffsetBar()
{
    if(!m_lyricOffsetBar) {
        return;
    }

    if(!hasPendingLyricOffset()) {
        hideLyricOffsetBar();
        return;
    }

    updateLyricOffsetBar();
    layoutLyricOffsetBar();
    m_lyricOffsetBar->show();
    m_lyricOffsetBar->raise();
}

void FullScreenNowPlaying::hideLyricOffsetBar()
{
    if(m_lyricOffsetBar) {
        m_lyricOffsetBar->hide();
    }
}

void FullScreenNowPlaying::confirmLyricOffset()
{
    if(!m_lyrics) {
        return;
    }

    if(m_lyricOffsetConfirmTimer) {
        m_lyricOffsetConfirmTimer->stop();
    }

    if(hasPendingLyricOffset()) {
        m_savedLyricOffset = m_lyricOffset;
        storeLyricOffset(m_lyricOffset);
        showHoverTip(QStringLiteral("歌词时间已保存：%1").arg(lyricOffsetLabel(m_lyricOffset)), m_lyrics,
                     m_lyrics->width() / 2);
    }

    hideLyricOffsetBar();
}

void FullScreenNowPlaying::discardLyricOffset()
{
    if(!m_lyrics) {
        return;
    }

    if(m_lyricOffsetConfirmTimer) {
        m_lyricOffsetConfirmTimer->stop();
    }

    m_lyricOffset = m_savedLyricOffset;
    m_lyrics->setOffset(m_lyricOffset);
    hideLyricOffsetBar();
    showHoverTip(QStringLiteral("已放弃本次歌词时间调整"), m_lyrics, m_lyrics->width() / 2);
}

void FullScreenNowPlaying::resetLyricOffset()
{
    if(!m_lyrics) {
        return;
    }

    m_lyricOffset = 0;
    m_lyrics->setOffset(m_lyricOffset);
    updateLyricOffsetBar();

    if(!hasPendingLyricOffset()) {
        if(m_lyricOffsetConfirmTimer) {
            m_lyricOffsetConfirmTimer->stop();
        }
        hideLyricOffsetBar();
        return;
    }

    if(m_lyricOffsetBar && m_lyricOffsetBar->isVisible()) {
        layoutLyricOffsetBar();
    }
    else if(m_lyricOffsetConfirmTimer) {
        m_lyricOffsetConfirmTimer->start();
    }
}

void FullScreenNowPlaying::buildLyricOffsetBar()
{
    m_lyricOffsetConfirmTimer = new QTimer{this};
    m_lyricOffsetConfirmTimer->setSingleShot(true);
    m_lyricOffsetConfirmTimer->setInterval(LyricOffsetConfirmDelayMs);
    QObject::connect(m_lyricOffsetConfirmTimer, &QTimer::timeout, this, [this]() {
        if(hasPendingLyricOffset()) {
            showLyricOffsetBar();
        }
        else {
            hideLyricOffsetBar();
        }
    });

    m_lyricOffsetBar = new QFrame{this};
    m_lyricOffsetBar->setObjectName(QStringLiteral("lyricOffsetBar"));
    m_lyricOffsetBar->setAttribute(Qt::WA_StyledBackground, true);
    m_lyricOffsetBar->hide();

    auto* layout = new QHBoxLayout{m_lyricOffsetBar};
    layout->setContentsMargins(14, 8, 8, 8);
    layout->setSpacing(8);

    m_lyricOffsetText = new QLabel{m_lyricOffsetBar};
    m_lyricOffsetText->setTextFormat(Qt::PlainText);
    QFont textFont{font()};
    textFont.setPixelSize(std::max(11, qRound(13 * fontScale())));
    m_lyricOffsetText->setFont(textFont);
    m_lyricOffsetText->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);

    const auto makeButton = [this](const QString& text) {
        auto* button = new QPushButton{text, m_lyricOffsetBar};
        button->setFocusPolicy(Qt::NoFocus);
        button->setCursor(Qt::PointingHandCursor);
        return button;
    };

    m_lyricOffsetReset   = makeButton(QStringLiteral("归零"));
    m_lyricOffsetDiscard = makeButton(QStringLiteral("放弃"));
    m_lyricOffsetSave    = makeButton(QStringLiteral("保存"));
    m_lyricOffsetSave->setObjectName(QStringLiteral("lyricOffsetSave"));

    layout->addWidget(m_lyricOffsetText, 1);
    layout->addWidget(m_lyricOffsetReset);
    layout->addWidget(m_lyricOffsetDiscard);
    layout->addWidget(m_lyricOffsetSave);

    QObject::connect(m_lyricOffsetSave, &QPushButton::clicked, this, &FullScreenNowPlaying::confirmLyricOffset);
    QObject::connect(m_lyricOffsetDiscard, &QPushButton::clicked, this, &FullScreenNowPlaying::discardLyricOffset);
    QObject::connect(m_lyricOffsetReset, &QPushButton::clicked, this, &FullScreenNowPlaying::resetLyricOffset);

    m_lyricOffsetBar->adjustSize();
}

QString FullScreenNowPlaying::lyricOffsetFile() const
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    return dir.isEmpty() ? QString{} : dir + QStringLiteral("/lyric-offsets.ini");
}

QString FullScreenNowPlaying::lyricOffsetKey() const
{
    if(!m_track.isValid() || m_track.uniqueFilepath().isEmpty()) {
        return {};
    }

    // The path itself would turn into nested settings groups, so the key is a hash of it.
    return QString::fromLatin1(
        QCryptographicHash::hash(m_track.uniqueFilepath().toUtf8(), QCryptographicHash::Md5).toHex());
}

int FullScreenNowPlaying::storedLyricOffset() const
{
    const QString file = lyricOffsetFile();
    const QString key  = lyricOffsetKey();
    if(file.isEmpty() || key.isEmpty()) {
        return 0;
    }

    QSettings settings{file, QSettings::IniFormat};
    return settings.value(key, 0).toInt();
}

void FullScreenNowPlaying::storeLyricOffset(int offset)
{
    const QString file = lyricOffsetFile();
    const QString key  = lyricOffsetKey();
    if(file.isEmpty() || key.isEmpty()) {
        return;
    }

    QSettings settings{file, QSettings::IniFormat};
    if(offset == 0) {
        settings.remove(key);
    }
    else {
        settings.setValue(key, offset);
    }
}

void FullScreenNowPlaying::openCoverLightbox()
{
    if(m_cover.isNull()) {
        return;
    }

    CoverLightbox dialog{this};
    dialog.setWindowFlags(Qt::Dialog | Qt::FramelessWindowHint);
    dialog.setStyleSheet(QStringLiteral("background: #101013;"));

    QScreen* targetScreen = screen();
    const QSize available = targetScreen ? targetScreen->availableGeometry().size() : QSize{1280, 800};
    const QSize limit{static_cast<int>(available.width() * 0.88), static_cast<int>(available.height() * 0.88)};

    QPixmap shown = m_cover;
    if(shown.width() > limit.width() || shown.height() > limit.height()) {
        shown = shown.scaled(limit, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }

    auto* layout = new QVBoxLayout{&dialog};
    layout->setContentsMargins(0, 0, 0, 0);

    auto* label = new QLabel{&dialog};
    label->setAlignment(Qt::AlignCenter);
    label->setPixmap(shown);
    layout->addWidget(label);

    dialog.setFixedSize(shown.size());
    if(targetScreen) {
        const QRect availableRect = targetScreen->availableGeometry();
        dialog.move(availableRect.center().x() - (dialog.width() / 2),
                    availableRect.center().y() - (dialog.height() / 2));
    }

    dialog.exec();
}

void FullScreenNowPlaying::saveCoverImage()
{
    if(m_cover.isNull() || !m_track.isValid()) {
        return;
    }

    const QString suggested
        = QStringLiteral("%1.jpg").arg(m_titleText.isEmpty() ? QStringLiteral("cover") : m_titleText);
    const QString path = QFileDialog::getSaveFileName(this, QStringLiteral("保存封面"), suggested,
                                                      QStringLiteral("图片 (*.jpg *.jpeg *.png)"));

    if(path.isEmpty()) {
        return;
    }

    if(!m_cover.save(path)) {
        QMessageBox::warning(this, QStringLiteral("保存失败"), QStringLiteral("无法写入封面文件。"));
    }
}

void FullScreenNowPlaying::attachCoverImage()
{
    if(!m_track.isValid() || !m_library) {
        return;
    }

    const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("选择封面"), QString{},
                                                      QStringLiteral("图片 (*.jpg *.jpeg *.png *.webp *.bmp)"));

    if(path.isEmpty()) {
        return;
    }

    QFile file{path};
    if(!file.open(QIODevice::ReadOnly)) {
        QMessageBox::warning(this, QStringLiteral("无法读取"), QStringLiteral("打不开所选的图片文件。"));
        return;
    }

    const QByteArray image = file.readAll();
    if(image.isEmpty()) {
        return;
    }

    TrackCoverData coverData;
    coverData.tracks = TrackList{m_track};
    coverData.coverData.emplace(Track::Cover::Front,
                                CoverImage{.mimeType = QMimeDatabase().mimeTypeForData(image).name(), .data = image});

    m_library->writeTrackCovers(coverData).finished.then(this, [this](const WriteResult&) {
        m_cover = QPixmap{};
        m_coverProvider->removeFromCache(m_track);
        loadCover();
    });
}

void FullScreenNowPlaying::showCoverMenu(const QPoint& pos)
{
    QMenu menu{this};

    QAction* view   = menu.addAction(QStringLiteral("查看大图"));
    QAction* save   = menu.addAction(QStringLiteral("另存封面…"));
    QAction* search = menu.addAction(QStringLiteral("在线搜索封面…"));
    QAction* set    = menu.addAction(QStringLiteral("更换封面…"));
    QAction* rename = menu.addAction(QStringLiteral("编辑歌曲信息…"));

    const bool hasCover = !m_cover.isNull() && m_hasArtwork;
    view->setEnabled(hasCover);
    save->setEnabled(hasCover);
    search->setEnabled(m_track.isValid() && m_networkManager != nullptr);
    set->setEnabled(m_track.isValid() && m_library != nullptr);
    rename->setEnabled(m_track.isValid() && m_library != nullptr);

    QAction* chosen = menu.exec(m_turntable->mapToGlobal(pos));

    if(chosen == view) {
        openCoverLightbox();
    }
    else if(chosen == save) {
        saveCoverImage();
    }
    else if(chosen == search) {
        searchOnlineArtwork();
    }
    else if(chosen == set) {
        attachCoverImage();
    }
    else if(chosen == rename) {
        editTrackInfo();
    }
}

void FullScreenNowPlaying::searchOnlineArtwork()
{
    if(!m_track.isValid() || !m_networkManager) {
        return;
    }

    // The dialog is bound to the track it was opened for, so a track change while it is open cannot
    // write the chosen sleeve to the next song. The refresh notice follows the same snapshot.
    const Track target = m_track;
    auto* dialog
        = new ArtworkSearchDialog{target,     m_networkManager,
                                  m_library,  m_coverProvider != nullptr ? m_coverProvider->repository() : nullptr,
                                  m_settings, this};
    dialog->setAttribute(Qt::WA_DeleteOnClose);

    QObject::connect(dialog, &ArtworkSearchDialog::coverApplied, this, [this, target]() {
        if(m_track.isValid() && m_track.sameIdentityAs(target)) {
            showHoverTip(QStringLiteral("封面已更新"), m_turntable, m_turntable->width() / 2);
        }
    });

    dialog->open();
}

void FullScreenNowPlaying::fetchOnlineArtwork()
{
    if(!m_networkManager || m_coverProvider == nullptr || !m_track.isValid() || !isVisible()) {
        return;
    }

    const Track track = m_track;

    const QString artist = track.artist().trimmed();
    const QString album  = track.album().trimmed();
    const QString title  = track.title().trimmed();

    if(album.isEmpty() && title.isEmpty()) {
        return;
    }

    const QString key = artworkLookupKey(track);

    // One lookup per album for the life of the page, miss included: the next track of a coverless album
    // would otherwise ask every source again, and each of them rate limits its callers.
    if(m_artworkLookups.contains(key)) {
        return;
    }
    m_artworkLookups.insert(key);

    qCDebug(ARTWORK) << "no cover for" << artist << "-" << album << "-" << title << ", querying sources";

    if(m_onlineArtworkFinder != nullptr) {
        m_onlineArtworkFinder->disconnect(this);
        m_onlineArtworkFinder->deleteLater();
        m_onlineArtworkFinder = nullptr;
    }

    auto* finder          = new ArtworkFinder{m_networkManager, m_settings, this};
    m_onlineArtworkFinder = finder;

    QObject::connect(finder, &ArtworkFinder::coverLoaded, this,
                     [this, finder, track](const QUrl&, const ArtworkResult& result) {
                         if(m_onlineArtworkFinder != finder) {
                             return;
                         }

                         QImage image = ArtworkSource::readImage(result.image);
                         if(image.isNull()) {
                             return;
                         }

                         // A sleeve has four corners: a landscape or a banner is a storefront image or
                         // the back of the case, and a postage stamp cannot be enlarged onto the record.
                         const auto ratio = static_cast<double>(image.width()) / static_cast<double>(image.height());
                         if(image.width() < 300 || image.height() < 300 || ratio < 0.8 || ratio > 1.25) {
                             return;
                         }

                         // First usable image wins: the sources are ordered NetEase first, so anything
                         // else is only reached when the one before it found nothing.
                         m_onlineArtworkFinder = nullptr;
                         finder->disconnect(this);
                         finder->deleteLater();

                         finishOnlineArtwork(image, track);
                     });

    QObject::connect(finder, &ArtworkFinder::searchFinished, this, [this, finder]() {
        if(m_onlineArtworkFinder == finder) {
            m_onlineArtworkFinder = nullptr;
            finder->deleteLater();
        }
    });

    finder->findArtwork(Track::Cover::Front, artist, album, title);
}

void FullScreenNowPlaying::finishOnlineArtwork(const QImage& image, const Track& track)
{
    // The lookup outlives the track it was started for, so the page must not hand the cover of the
    // previous song to the next one.
    if(!m_track.isValid() || !m_track.sameIdentityAs(track)) {
        return;
    }

    QPixmap cover = QPixmap::fromImage(image);
    if(cover.width() > 2048 || cover.height() > 2048) {
        cover = cover.scaled(2048, 2048, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }

    m_onlineCover    = cover;
    m_onlineCoverKey = artworkLookupKey(track);
    m_cover          = cover;
    m_hasArtwork     = true;

    qCDebug(ARTWORK) << "online cover applied:" << cover.width() << "x" << cover.height();

    m_turntable->setCover(cover);
    refreshBackground();
    applyPageTheme();
    m_turntable->refreshTheme();
}

void FullScreenNowPlaying::editTrackInfo()
{
    if(!m_track.isValid() || !m_library) {
        return;
    }

    // The dialog and the metadata write are asynchronous, so the track being edited is captured here and
    // carried through the whole operation. Reading m_track later would edit whichever track happens to be
    // playing by then.
    const Track target = m_track;

    TrackInfoDialog dialog{target, this};
    if(dialog.exec() != QDialog::Accepted) {
        return;
    }

    const Track edited    = dialog.editedTrack();
    const QString newName = dialog.newFileName();
    QString targetPath;

    if(dialog.renameFile() && !edited.filepath().isEmpty()) {
        const QFileInfo info{edited.filepath()};
        const QString extension   = info.suffix();
        const QString fileNameExt = extension.isEmpty() ? newName : QStringLiteral("%1.%2").arg(newName, extension);
        const QString candidate   = QDir{info.absolutePath()}.filePath(fileNameExt);

        if(QDir::cleanPath(candidate) == QDir::cleanPath(edited.filepath())) {
            // Already the requested name.
        }
        else if(samePhysicalFile(candidate, edited.filepath())) {
            // Only the case of the name changes, which is still a real rename.
            targetPath = candidate;
        }
        else if(QFileInfo::exists(candidate)) {
            // Never delete another file to make room: it may be a library track of its own, and a failed
            // rename afterwards would leave the user with neither file.
            QMessageBox::warning(this, QStringLiteral("文件名已存在"),
                                 QStringLiteral("同一文件夹里已经有「%1」。为避免覆盖另一首歌曲，本次只保存标签，"
                                                "文件名保持不变。")
                                     .arg(fileNameExt));
        }
        else {
            targetPath = candidate;
        }
    }

    const Track playingTrack = m_playerController->currentTrack();
    bool resumePlayback      = !targetPath.isEmpty() && playingTrack.isValid() && playingTrack.sameIdentityAs(target)
                            && m_playerController->playState() != Player::PlayState::Stopped;
    const bool wasPaused     = m_playerController->playState() == Player::PlayState::Paused;
    uint64_t resumePosition{0};

    if(resumePlayback) {
        QMessageBox box{
            QMessageBox::Question, QStringLiteral("这首歌正在播放"),
            QStringLiteral("「%1」正在播放，播放器占着这个文件，改名之前需要先停止播放。\n"
                           "改完会从当前位置接着播放。")
                .arg(target.title().isEmpty() ? QFileInfo{target.filepath()}.completeBaseName() : target.title()),
            QMessageBox::NoButton, this};
        auto* renameButton = box.addButton(QStringLiteral("停止播放并改名"), QMessageBox::AcceptRole);
        box.addButton(QStringLiteral("只保存标签"), QMessageBox::RejectRole);
        box.exec();

        if(box.clickedButton() != renameButton) {
            targetPath.clear();
            resumePlayback = false;
        }
        else {
            resumePosition = m_playerController->currentPosition();
            m_playerController->stop();
        }
    }

    if(!targetPath.isEmpty()) {
        // Clears the active source and flushes metadata writes deferred while the file was being played,
        // so the write below reaches the file before the rename instead of racing with it.
        m_library->flushPendingWrites();
    }

    writeEditedTrack(target, edited, targetPath, resumePlayback, wasPaused, resumePosition, 0);
}

void FullScreenNowPlaying::writeEditedTrack(const Track& target, const Track& edited, const QString& targetPath,
                                            bool resumePlayback, bool wasPaused, uint64_t resumePosition, int attempt)
{
    WriteRequest request = m_library->writeTrackMetadata({edited});

    // A request without a future means the write already ran inline, which is what an unmanaged track
    // gets: there is nothing to wait for.
    if(!request.finished.isValid()) {
        finishTrackEdit(target, edited, targetPath, resumePlayback, wasPaused, resumePosition);
        return;
    }

    QFuture<WriteResult> finished = request.finished;
    finished.then(this, [this, target, edited, targetPath, resumePlayback, wasPaused, resumePosition,
                         attempt](const WriteResult& result) {
        if(result.failed > 0) {
            // Stopping playback only begins closing the file, and the write is refused while the engine
            // still holds its handle. Give it a moment and try again before calling this a failure.
            if(attempt < WriteAttempts) {
                QTimer::singleShot(
                    WriteRetryIntervalMs, this,
                    [this, target, edited, targetPath, resumePlayback, wasPaused, resumePosition, attempt] {
                        writeEditedTrack(target, edited, targetPath, resumePlayback, wasPaused, resumePosition,
                                         attempt + 1);
                    });
                return;
            }

            if(resumePlayback) {
                resumeAfterRename(target, target, resumePosition, wasPaused);
            }

            QMessageBox::warning(
                this, QStringLiteral("编辑歌曲信息"),
                QStringLiteral("标签没有写入成功：%1\n播放器或其它程序可能还占用着这个文件，也可能没有写权限。\n"
                               "未改动文件名。")
                    .arg(QDir::toNativeSeparators(target.filepath())));
            return;
        }

        finishTrackEdit(target, edited, targetPath, resumePlayback, wasPaused, resumePosition);
    });
}

void FullScreenNowPlaying::finishTrackEdit(const Track& original, const Track& edited, const QString& targetPath,
                                           bool resumePlayback, bool wasPaused, uint64_t resumePosition)
{
    Track updated{edited};
    bool renamed{false};

    if(!targetPath.isEmpty() && !updated.filepath().isEmpty()) {
        QString error;
        if(renameTrackFile(updated.filepath(), targetPath, &error)) {
            updated.setFilePath(targetPath);
            renamed = true;
        }
        else {
            QMessageBox::warning(this, QStringLiteral("重命名失败"),
                                 QStringLiteral("标签已保存，但文件改名没有成功：%1").arg(error));
        }
    }

    if(renamed) {
        const QFileInfo updatedInfo{updated.filepath()};
        if(updatedInfo.exists()) {
            updated.setModifiedTime(updatedInfo.lastModified().toMSecsSinceEpoch());
            updated.setFileSize(static_cast<uint64_t>(updatedInfo.size()));
        }

        migrateTrackSidecars(original, updated);

        // An unmanaged track has no database row to update; refreshing the in-memory library is all that
        // can be done for it.
        if(original.id() >= 0) {
            m_library->updateTrackMetadata({updated});
        }
        else {
            m_library->updateTracks({updated});
        }

        applyEditedTrack(original, updated);
    }
    else {
        applyEditedTrack(original, edited);
    }

    if(resumePlayback) {
        resumeAfterRename(original, renamed ? updated : original, resumePosition, wasPaused);
    }
}

void FullScreenNowPlaying::applyEditedTrack(const Track& previous, const Track& edited)
{
    const QString previousPath = previous.uniqueFilepath();

    // Only refresh the page when it still shows the track that was edited. A song that started during the
    // dialog or the asynchronous write must not be replaced by the one that was being edited.
    if(m_track.isValid() && m_track.sameIdentityAs(previous)) {
        m_track = edited;
        updateTrackInfo();
    }

    for(Track& track : m_libraryTracks) {
        if(track.sameIdentityAs(previous)) {
            track = edited;
            break;
        }
    }

    // The drawer row for this track was built from the old tags. Correcting that one row is enough, and
    // a full rebuild would read the whole library back from the database for a single word.
    if(m_trackListView) {
        for(int row{0}; row < m_trackListView->count(); ++row) {
            auto* item = m_trackListView->item(row);
            if(item->data(TrackRowDelegate::FilepathRole).toString() != previousPath) {
                continue;
            }

            const QString title
                = edited.title().isEmpty() ? QFileInfo{edited.filepath()}.completeBaseName() : edited.title();
            item->setText(title);
            item->setData(TrackRowDelegate::ArtistRole, edited.artist());
            item->setData(TrackRowDelegate::FilepathRole, edited.uniqueFilepath());
            item->setToolTip(edited.filepath());
            break;
        }

        updatePlayingRow();
    }
}

void FullScreenNowPlaying::migrateTrackSidecars(const Track& before, const Track& after)
{
    if(before.filepath().isEmpty() || after.filepath().isEmpty()) {
        return;
    }

    const QFileInfo beforeInfo{before.filepath()};
    const QFileInfo afterInfo{after.filepath()};
    const QDir beforeDir{beforeInfo.absolutePath()};
    const QDir afterDir{afterInfo.absolutePath()};
    const QString oldBase = beforeInfo.completeBaseName();
    const QString newBase = afterInfo.completeBaseName();

    // Lyrics are looked up beside the audio and in the Lyrics folders around it, with either suffix case.
    // Moving every candidate keeps the lyrics with the song instead of leaving them under the old name.
    const std::array<std::pair<QString, QString>, 5> lyricDirs{
        std::pair{beforeDir.absolutePath(), afterDir.absolutePath()},
        std::pair{beforeDir.filePath(QStringLiteral("Lyrics")), afterDir.filePath(QStringLiteral("Lyrics"))},
        std::pair{beforeDir.filePath(QStringLiteral("lyrics")), afterDir.filePath(QStringLiteral("lyrics"))},
        std::pair{QDir{beforeDir.absolutePath() + QStringLiteral("/..")}.absoluteFilePath(QStringLiteral("Lyrics")),
                  QDir{afterDir.absolutePath() + QStringLiteral("/..")}.absoluteFilePath(QStringLiteral("Lyrics"))},
        std::pair{QDir{beforeDir.absolutePath() + QStringLiteral("/..")}.absoluteFilePath(QStringLiteral("lyrics")),
                  QDir{afterDir.absolutePath() + QStringLiteral("/..")}.absoluteFilePath(QStringLiteral("lyrics"))},
    };

    for(const auto& [oldDirPath, newDirPath] : lyricDirs) {
        const QDir oldDir{oldDirPath};
        if(!oldDir.exists()) {
            continue;
        }

        const QStringList entries
            = oldDir.entryList({QStringLiteral("*.lrc"), QStringLiteral("*.LRC")}, QDir::Files | QDir::Readable);
        for(const QString& entry : entries) {
            const QFileInfo candidate{oldDir.filePath(entry)};
            if(candidate.completeBaseName().compare(oldBase, Qt::CaseInsensitive) != 0) {
                continue;
            }

            const QString newLyrics
                = QDir{newDirPath}.filePath(QStringLiteral("%1.%2").arg(newBase, candidate.suffix()));
            if(!QFileInfo::exists(newLyrics)) {
                QFile::rename(candidate.absoluteFilePath(), newLyrics);
            }
        }
    }

    // A lyric offset earned by the song is keyed by its path, so it moves with the file.
    const QString offsetFile = lyricOffsetFile();
    if(offsetFile.isEmpty()) {
        return;
    }

    const auto keyFor = [](const QString& path) {
        return QString::fromLatin1(QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Md5).toHex());
    };

    const QString oldKey = keyFor(before.uniqueFilepath());
    const QString newKey = keyFor(after.uniqueFilepath());

    QSettings settings{offsetFile, QSettings::IniFormat};
    if(oldKey != newKey && settings.contains(oldKey)) {
        settings.setValue(newKey, settings.value(oldKey));
        settings.remove(oldKey);
    }
}

void FullScreenNowPlaying::resumeAfterRename(const Track& previous, const Track& updated, uint64_t position,
                                             bool wasPaused)
{
    const Track current = m_playerController->currentTrack();
    const bool stillTheSameTrack
        = current.isValid() && (current.sameIdentityAs(previous) || current.sameIdentityAs(updated));

    // Something else was started while the tags were written or the file was moved; leave it alone.
    if(!stillTheSameTrack || m_playerController->playState() != Player::PlayState::Stopped) {
        return;
    }

    m_playerController->updateCurrentTrack(updated);
    if(!m_playerController->currentTrack().sameIdentityAs(updated)) {
        // updateCurrentTrack matches by identity, which cannot follow the path of an unmanaged track.
        m_playerController->changeCurrentTrack(updated);
    }

    if(position == 0 && !wasPaused) {
        m_playerController->play();
        return;
    }

    // The engine only knows the duration and can seek once the new file has been opened. Waiting for the
    // seekable signal restores the position at the right moment instead of guessing a delay.
    auto connection = std::make_shared<QMetaObject::Connection>();
    auto applied    = std::make_shared<bool>(false);

    const auto apply = [this, updated, position, wasPaused, connection, applied]() {
        if(*applied) {
            return;
        }

        if(!m_playerController->currentTrack().sameIdentityAs(updated)
           || m_playerController->playState() == Player::PlayState::Stopped) {
            // The user moved on or stopped while the file was loading; do not seek it later.
            *applied = true;
            if(*connection) {
                QObject::disconnect(*connection);
                *connection = {};
            }
            return;
        }

        *applied = true;
        if(*connection) {
            QObject::disconnect(*connection);
            *connection = {};
        }

        if(position > 0) {
            m_playerController->seek(position);
        }
        if(wasPaused) {
            m_playerController->pause();
        }
    };

    *connection = QObject::connect(m_playerController, &PlayerController::currentTrackSeekableChanged, this,
                                   [apply](bool seekable) {
                                       if(seekable) {
                                           apply();
                                       }
                                   });

    m_playerController->play();

    if(m_playerController->currentTrackSeekable()) {
        QTimer::singleShot(0, this, apply);
    }
    else {
        // Streams and outputs that never report seekability still get one attempt.
        QTimer::singleShot(1000, this, apply);
    }
}

void FullScreenNowPlaying::buildTrackListPanel()
{
    // A floating card along the right edge rather than a black slab: it keeps a margin all round, so
    // the page still shows behind it and the drawer reads as something laid on top of the surface.
    // The drawer used to carry a QGraphicsDropShadowEffect. Every frame of its slide then went through
    // an offscreen blur on a translucent window, which is the expensive path on Windows and made the
    // panel stutter over the backdrop. The border drawn by @fn applyPageTheme separates it from the
    // page on its own, at the cost of a single stroked rectangle.
    m_trackListPanel = new QWidget{this};
    m_trackListPanel->setObjectName(QStringLiteral("trackListPanel"));
    m_trackListPanel->setAttribute(Qt::WA_StyledBackground, true);

    auto* layout = new QVBoxLayout{m_trackListPanel};
    layout->setContentsMargins(20, 18, 16, 18);
    layout->setSpacing(14);

    auto* header = new QHBoxLayout;
    header->setContentsMargins(0, 0, 0, 0);
    header->setSpacing(8);

    QFont titleFont{font()};
    titleFont.setPixelSize(std::max(12, qRound(16 * fontScale())));
    titleFont.setWeight(QFont::DemiBold);

    QFont countFont{font()};
    countFont.setPixelSize(std::max(10, qRound(12 * fontScale())));

    m_trackListTitle = new QLabel{QStringLiteral("全部音乐"), m_trackListPanel};
    m_trackListTitle->setFont(titleFont);

    m_trackListCount = new QLabel{m_trackListPanel};
    m_trackListCount->setFont(countFont);

    auto* close = new QToolButton{m_trackListPanel};
    close->setIcon(themedIcon(Constants::Icons::Close));
    close->setIconSize(QSize{16, 16});
    close->setFixedSize(28, 28);
    close->setCursor(Qt::PointingHandCursor);
    setControlTip(close, QStringLiteral("收起音乐列表"));
    m_trackListClose = close;
    QObject::connect(close, &QToolButton::clicked, this, &FullScreenNowPlaying::toggleTrackList);

    header->addWidget(m_trackListTitle);
    header->addWidget(m_trackListCount, 0, Qt::AlignVCenter);
    header->addStretch();
    header->addWidget(close);

    layout->addLayout(header);

    m_trackListView = new QListWidget{m_trackListPanel};
    m_trackListView->setFrameShape(QFrame::NoFrame);
    m_trackListView->setUniformItemSizes(true);
    m_trackListView->setSelectionMode(QAbstractItemView::SingleSelection);
    m_trackListView->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_trackListView->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_trackListView->setItemDelegate(new TrackRowDelegate{m_trackListView, trackRowHeight(), fontScale()});
    m_trackListView->setCursor(Qt::PointingHandCursor);
    QObject::connect(m_trackListView, &QListWidget::itemClicked, this,
                     [this](QListWidgetItem* item) { playTrackAt(m_trackListView->row(item)); });

    layout->addWidget(m_trackListView, 1);

    m_trackListAnimation = new QPropertyAnimation{m_trackListPanel, "pos", this};
    m_trackListAnimation->setDuration(TrackPanelDuration);
    m_trackListAnimation->setEasingCurve(QEasingCurve::OutCubic);
    QObject::connect(m_trackListAnimation, &QPropertyAnimation::finished, this, [this]() {
        if(!m_trackListOpen && m_trackListPanel) {
            m_trackListPanel->hide();
            m_trackListWidth = 0;
        }
    });

    m_trackListPanel->hide();

    // A press anywhere outside the drawer dismisses it, wherever the click lands inside the window.
    qApp->installEventFilter(this);
}

void FullScreenNowPlaying::refreshTrackList()
{
    if(!m_trackListView) {
        return;
    }

    m_trackListView->clear();
    m_libraryTracks.clear();

    if(m_library) {
        m_libraryTracks = m_library->visibleLibraryTracks();
    }

    std::stable_sort(m_libraryTracks.begin(), m_libraryTracks.end(), [](const Track& lhs, const Track& rhs) {
        const int artistOrder = QString::localeAwareCompare(lhs.artist(), rhs.artist());
        if(artistOrder != 0) {
            return artistOrder < 0;
        }

        return QString::localeAwareCompare(lhs.title(), rhs.title()) < 0;
    });

    for(const Track& track : m_libraryTracks) {
        const QString title = track.title().isEmpty() ? QFileInfo{track.filepath()}.completeBaseName() : track.title();

        auto* item = new QListWidgetItem{m_trackListView};
        item->setText(title);
        item->setData(TrackRowDelegate::ArtistRole, track.artist());
        item->setData(TrackRowDelegate::DurationRole, formatTime(track.duration()));
        item->setData(TrackRowDelegate::FilepathRole, track.uniqueFilepath());
        item->setSizeHint(QSize{0, trackRowHeight()});
        item->setToolTip(track.filepath());
    }

    m_trackListCount->setText(QStringLiteral("%1 首").arg(m_libraryTracks.size()));
    updatePlayingRow();
}

void FullScreenNowPlaying::updatePlayingRow()
{
    if(!m_trackListView || m_trackListView->count() == 0) {
        return;
    }

    const QString currentFile = m_track.isValid() ? m_track.uniqueFilepath() : QString{};

    for(int row = 0; row < m_trackListView->count(); ++row) {
        auto* item = m_trackListView->item(row);
        const bool isPlaying
            = !currentFile.isEmpty() && item->data(TrackRowDelegate::FilepathRole).toString() == currentFile;

        if(item->data(TrackRowDelegate::PlayingRole).toBool() != isPlaying) {
            item->setData(TrackRowDelegate::PlayingRole, isPlaying);
            m_trackListView->update(m_trackListView->indexFromItem(item));
        }
    }
}

void FullScreenNowPlaying::toggleTrackList()
{
    setTrackListOpen(!m_trackListOpen);
}

void FullScreenNowPlaying::setTrackListOpen(bool open)
{
    if(!m_trackListPanel) {
        return;
    }

    if(open) {
        refreshTrackList();
    }

    const int panelWidth  = std::clamp(width() * TrackPanelShare / 100, TrackPanelMinWidth, TrackPanelMaxWidth);
    const int panelHeight = std::max(240, height() - (TrackPanelInset * 2));
    m_trackListWidth      = panelWidth;
    m_trackListPanel->setFixedSize(panelWidth, panelHeight);
    m_trackListPanel->raise();

    if(open) {
        m_trackListPanel->show();

        for(int row{0}; row < m_trackListView->count(); ++row) {
            if(m_trackListView->item(row)->data(TrackRowDelegate::PlayingRole).toBool()) {
                m_trackListView->scrollToItem(m_trackListView->item(row), QAbstractItemView::PositionAtCenter);
                break;
            }
        }
    }

    const int openX   = width() - panelWidth - TrackPanelInset;
    const int targetX = open ? openX : width();
    const int panelY  = TrackPanelInset;

    m_trackListOpen = open;

    // The floating entry hides while the drawer is out: it sits where the drawer lands, and a button
    // half swallowed by the drawer looks like a mistake.
    m_trackListButton->setVisible(!open && m_chromeVisible);
    setControlTip(m_trackListButton, open ? QStringLiteral("收起音乐列表 (L)") : QStringLiteral("音乐列表 (L)"));

    m_trackListAnimation->stop();
    m_trackListAnimation->setStartValue(QPoint{m_trackListPanel->x(), panelY});
    m_trackListAnimation->setEndValue(QPoint{targetX, panelY});
    m_trackListAnimation->start();
}

void FullScreenNowPlaying::layoutTrackListButton()
{
    if(!m_trackListButton) {
        return;
    }

    m_trackListButton->move(width() - TrackListButtonMargin - TrackListButtonSize,
                            height() - TrackListButtonMargin - TrackListButtonSize);

    // Keep the floating button on top of the layout widgets, otherwise the lyrics column swallows its clicks.
    m_trackListButton->raise();

    if(m_trackListOpen && m_trackListPanel) {
        m_trackListPanel->raise();
    }
}

void FullScreenNowPlaying::layoutTrackListPanel()
{
    if(!m_trackListPanel || !m_trackListPanel->isVisible()) {
        return;
    }

    const int panelWidth  = std::clamp(width() * TrackPanelShare / 100, TrackPanelMinWidth, TrackPanelMaxWidth);
    const int panelHeight = std::max(240, height() - (TrackPanelInset * 2));

    if(m_trackListAnimation && m_trackListAnimation->state() == QAbstractAnimation::Running) {
        m_trackListPanel->setFixedHeight(panelHeight);
        return;
    }

    m_trackListWidth = panelWidth;
    m_trackListPanel->setFixedSize(panelWidth, panelHeight);
    m_trackListPanel->move(m_trackListOpen ? width() - panelWidth - TrackPanelInset : width(), TrackPanelInset);
}

void FullScreenNowPlaying::playTrackAt(int row)
{
    if(!m_playlistHandler || row < 0 || row >= static_cast<int>(m_libraryTracks.size())) {
        return;
    }

    // Reuse one temp playlist so repeated picks do not pile up hidden playlists. It is rebuilt whenever
    // the shown list no longer matches the tracks it holds, which also catches a renamed track that is
    // not the first entry.
    bool needsRebuild{true};
    if(m_trackListPlaylist) {
        const TrackList& held = m_trackListPlaylist->tracks();
        needsRebuild          = held.size() != m_libraryTracks.size()
                             || !std::ranges::equal(held, m_libraryTracks, [](const Track& lhs, const Track& rhs) {
                           return lhs.uniqueFilepath() == rhs.uniqueFilepath();
                                });
    }

    if(needsRebuild) {
        m_trackListPlaylist = m_playlistHandler->createTempPlaylist(QStringLiteral("全屏播放页列表"), m_libraryTracks);
    }

    if(!m_trackListPlaylist) {
        return;
    }

    m_trackListPlaylist->changeCurrentIndex(row);
    m_playerController->startPlayback(m_trackListPlaylist);
}

QIcon FullScreenNowPlaying::darkIcon(const char* name) const
{
    const QIcon icon{QStringLiteral(":/icons/dark/scalable/actions/%1.svg").arg(QString::fromLatin1(name))};

    if(!icon.isNull()) {
        return icon;
    }

    return Gui::iconFromTheme(QString::fromLatin1(name));
}

QIcon FullScreenNowPlaying::lightIcon(const char* name) const
{
    const QIcon icon{QStringLiteral(":/icons/light/scalable/actions/%1.svg").arg(QString::fromLatin1(name))};

    if(!icon.isNull()) {
        return icon;
    }

    return Gui::iconFromTheme(QString::fromLatin1(name));
}

QIcon FullScreenNowPlaying::themedIcon(const char* name) const
{
    // The dark set carries light glyphs and the light set carries dark ones, so the page picks the set
    // that reads against the surface the current theme gives it.
    return pageColours().lightPage() ? lightIcon(name) : darkIcon(name);
}

QIcon FullScreenNowPlaying::accentIcon(const char* name) const
{
    // The play button sits on the accent fill, so its glyph follows the accent rather than the page.
    return luminance(pageColours().accent) > 140 ? lightIcon(name) : darkIcon(name);
}

QString FullScreenNowPlaying::formatTime(uint64_t ms)
{
    const uint64_t totalSeconds = ms / 1000U;
    const uint64_t minutes      = totalSeconds / 60U;
    const uint64_t seconds      = totalSeconds % 60U;

    return QStringLiteral("%1:%2").arg(minutes).arg(seconds, 2, 10, QLatin1Char('0'));
}

qreal FullScreenNowPlaying::fontScale() const
{
    // Base sizes are authored for a 96 dpi surface; a scaled display gets proportionally larger faces
    // instead of text that stays the same physical size while everything around it grows.
    const qreal scale = static_cast<qreal>(logicalDpiY()) / 96.0;
    return std::clamp(scale, 1.0, 1.35);
}

int FullScreenNowPlaying::trackRowHeight() const
{
    const QFontMetrics metrics{font()};
    const int minHeight = metrics.height() + 22;

    // Rows grow with the surface: 56 px is right for a 900 px tall page, but a 4K full screen leaves the
    // list looking like a ribbon of hairlines.
    const int adaptive = qRound(TrackRowHeight * std::clamp(static_cast<qreal>(height()) / 900.0, 0.84, 1.18));
    return std::max(minHeight, adaptive);
}

void FullScreenNowPlaying::updateTrackRowMetrics()
{
    if(!m_trackListView) {
        return;
    }

    const int rowHeight = trackRowHeight();

    if(auto* rowDelegate = dynamic_cast<TrackRowDelegate*>(m_trackListView->itemDelegate())) {
        rowDelegate->setRowHeight(rowHeight);
    }

    for(int row{0}; row < m_trackListView->count(); ++row) {
        if(auto* item = m_trackListView->item(row)) {
            item->setSizeHint(QSize{0, rowHeight});
        }
    }

    m_trackListView->doItemsLayout();
}

void FullScreenNowPlaying::paintEvent(QPaintEvent* event)
{
    Q_UNUSED(event)

    QPainter painter{this};
    painter.setRenderHint(QPainter::SmoothPixmapTransform);

    const auto colours = pageColours();
    const bool light   = colours.lightPage();

    // The window is opaque and its background is no longer erased for us, so the base tone is laid down
    // first. It stays hidden under the backdrop whenever one exists, and any partly transparent shade
    // above it then blends against the page rather than against stale pixels.
    painter.fillRect(rect(), colours.window);

    const QColor artworkTone = (m_turntable != nullptr) ? m_turntable->accent() : colours.accent;

    if(light) {
        // A light page is a clean neutral field rather than a blurry picture of the cover. The shade sits
        // almost opaque over the backdrop, so only the faintest cloud survives and the surface reads as one
        // flat tone that deepens slightly towards the transport strip.
        //
        // The page and the drawer deliberately stay on the theme's own surface: the pressing is the one
        // object carrying the artwork's colour, and a neutral page is what makes that colour stand out
        // instead of drowning the whole window in one family.
        const bool flat = !m_hasArtwork;

        const QColor top    = colours.window.lighter(102);
        const QColor middle = colours.window;
        const QColor bottom = colours.window.darker(104);

        if(!flat) {
            painter.drawPixmap(rect(), m_background);
        }

        QLinearGradient field{0.0, 0.0, 0.0, static_cast<qreal>(height())};
        field.setColorAt(0.0, withAlpha(top, flat ? 255 : 242));
        field.setColorAt(0.40, withAlpha(middle, flat ? 255 : 250));
        field.setColorAt(1.0, withAlpha(bottom, 255));
        painter.fillRect(rect(), field);

        // Barely there room light, so a cover-less page does not sit dead flat.
        QRadialGradient glow{static_cast<qreal>(width()) * 0.32, static_cast<qreal>(height()) * 0.40,
                             static_cast<qreal>(width()) * 0.46};
        glow.setColorAt(0.0, QColor{255, 255, 255, flat ? 20 : 40});
        glow.setColorAt(1.0, QColor{255, 255, 255, 0});
        painter.fillRect(rect(), glow);

        // A deeper floor under the transport strip, so the controls sit on the darkest part of the page
        // instead of floating on a flat field.
        QLinearGradient floor{0.0, static_cast<qreal>(height()) * 0.62, 0.0, static_cast<qreal>(height())};
        floor.setColorAt(0.0, withAlpha(bottom, 0));
        floor.setColorAt(1.0, withAlpha(colours.window.darker(112), 66));
        painter.fillRect(rect(), floor);
        return;
    }

    if(m_background.isNull()) {
        painter.fillRect(rect(), colours.window);
    }
    else {
        painter.drawPixmap(rect(), m_background);
    }

    // A dark page keeps the deep shade it was designed in, with the backdrop still faintly readable. The
    // veil is the theme surface, not the artwork tone: the pressing is the only object that carries the
    // album colour, and a neutral page is what lets that colour read at a glance.
    const QColor veil = colours.window;

    const int veilTop    = 152;
    const int veilMiddle = 198;
    const int veilBottom = 242;

    QLinearGradient shade{0.0, 0.0, 0.0, static_cast<qreal>(height())};
    shade.setColorAt(0.0, withAlpha(veil, veilTop));
    shade.setColorAt(0.42, withAlpha(veil, veilMiddle));
    shade.setColorAt(1.0, withAlpha(veil, veilBottom));
    painter.fillRect(rect(), shade);

    QRadialGradient glow{static_cast<qreal>(width()) * 0.32, static_cast<qreal>(height()) * 0.42,
                         static_cast<qreal>(width()) * 0.46};
    glow.setColorAt(0.0, withAlpha(colours.text, 18));
    glow.setColorAt(1.0, QColor{255, 255, 255, 0});
    painter.fillRect(rect(), glow);
}

void FullScreenNowPlaying::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);

    if(!m_bottomBar) {
        return;
    }

    updateMetadataLabels();

    // The transport strip shares the same left and right edges as the two columns above it, so the
    // seek bar and the mode / volume ends land on the same grid instead of floating in the middle.
    // On a narrow surface the strip has to keep clear of the floating playlist entry in the corner,
    // otherwise the level slider runs underneath it.
    const int cornerReserve = width() < 1100 ? TrackListButtonSize + 16 : 0;
    const int barWidth      = std::max(420, width() - 76 - cornerReserve);
    if(m_bottomBar->width() != barWidth) {
        m_bottomBar->setFixedWidth(barWidth);
    }

    // The lyric faces and the list rows follow the surface size instead of being pinned to one
    // resolution: a small window keeps them compact, a large one keeps them readable.
    if(m_lyrics) {
        m_lyrics->setScaleFactor(fontScale());
    }
    updateTrackRowMetrics();

    layoutTrackListPanel();
    layoutTrackListButton();
    if(m_lyricOffsetBar && m_lyricOffsetBar->isVisible()) {
        layoutLyricOffsetBar();
    }

    // A drag resize delivers a new size per frame, so the backdrop is rebuilt once it settles.
    if(m_backgroundTimer) {
        m_backgroundTimer->start();
    }
    else {
        refreshBackground();
    }
}

void FullScreenNowPlaying::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);

    refreshBackground();
    setFocus();

    layoutTrackListPanel();
    layoutTrackListButton();

    // The page always opens with its title strip visible, then fades it once the pointer rests. The
    // transport strip is never touched.
    if(!m_chromeVisible) {
        setChromeVisible(true);
    }
    restartIdleTimer();

    if(m_track.isValid() && m_cover.isNull()) {
        loadCover();
    }

    // Opening the page on a coverless track is the moment the lookup is worth making: while the page
    // was hidden the sources were left alone.
    if(m_track.isValid() && !m_hasArtwork) {
        fetchOnlineArtwork();
    }
}

void FullScreenNowPlaying::hideEvent(QHideEvent* event)
{
    QWidget::hideEvent(event);

    // The blurred backdrop is a full-screen bitmap and nothing shows it once the page is gone, so it is
    // dropped here rather than waiting for the next cover change.
    m_background = QPixmap{};
    m_backgroundKey.clear();
}

void FullScreenNowPlaying::closeEvent(QCloseEvent* event)
{
    // The title bar's close button is not "back to the main window": it closes the whole application,
    // starting from this page. Collapsing to the artwork stays with the chevron button and Escape.
    event->ignore();
    Q_EMIT closeAllRequested();
}

void FullScreenNowPlaying::keyPressEvent(QKeyEvent* event)
{
    switch(event->key()) {
        case Qt::Key_Escape:
            if(m_lyricOffsetBar && m_lyricOffsetBar->isVisible()) {
                discardLyricOffset();
            }
            else if(m_shortcutPanel && m_shortcutPanel->isVisible()) {
                m_shortcutPanel->hide();
            }
            else if(m_trackListOpen) {
                setTrackListOpen(false);
            }
            else {
                exitNowPlaying();
            }
            return;
        case Qt::Key_Question:
        case Qt::Key_F1:
            toggleShortcutPanel();
            return;
        case Qt::Key_L:
            toggleTrackList();
            return;
        case Qt::Key_F:
        case Qt::Key_F11:
            toggleWindowMode();
            return;
        case Qt::Key_Space:
            m_playerController->playPause();
            return;
        case Qt::Key_Left:
            m_playerController->seekBackward(SeekStepMs);
            return;
        case Qt::Key_Right:
            m_playerController->seekForward(SeekStepMs);
            return;
        case Qt::Key_Up:
            changeVolume(VolumeStep);
            return;
        case Qt::Key_Down:
            changeVolume(-VolumeStep);
            return;
        case Qt::Key_M:
            toggleMute();
            return;
        case Qt::Key_E:
            editTrackInfo();
            return;
        case Qt::Key_C:
            searchOnlineArtwork();
            return;
        case Qt::Key_BracketLeft:
            nudgeLyricOffset(-LyricOffsetStepMs);
            return;
        case Qt::Key_BracketRight:
            nudgeLyricOffset(LyricOffsetStepMs);
            return;
        case Qt::Key_Home:
            seekTo(0);
            return;
        case Qt::Key_End:
            seekTo(m_seek->maximum());
            return;
        default:
            break;
    }

    QWidget::keyPressEvent(event);
}

bool FullScreenNowPlaying::eventFilter(QObject* watched, QEvent* event)
{
    if(!event) {
        return QWidget::eventFilter(watched, event);
    }

    auto* widget      = qobject_cast<QWidget*>(watched);
    const bool inPage = widget && widget->window() == this;

    if(inPage) {
        switch(event->type()) {
            case QEvent::MouseButtonPress:
                // A press still brings the title strip back, but it is not consumed any more: the strip
                // below it is always live, so the click belongs to whatever the user aimed at.
                if(!m_chromeVisible) {
                    setChromeVisible(true);
                }
                restartIdleTimer();
                break;
            case QEvent::MouseMove:
            case QEvent::KeyPress:
                // Any input brings the chrome back and restarts the countdown, whichever widget it lands on.
                if(!m_chromeVisible) {
                    setChromeVisible(true);
                }
                else {
                    restartIdleTimer();
                }
                break;
            default:
                break;
        }
    }

    // Hints for the controls and sliders: the pill is shown on hover so every control speaks the same
    // language, and cleared as soon as the pointer leaves so nothing lingers over the page.
    if(inPage && widget) {
        const QString controlTip = widget->property(ControlTipProperty).toString();
        if(!controlTip.isEmpty()) {
            switch(event->type()) {
                case QEvent::Enter:
                    if(m_chromeVisible) {
                        showHoverTip(controlTip, widget, widget->width() / 2);
                    }
                    break;
                case QEvent::Leave:
                case QEvent::Hide:
                    hideHoverTip();
                    break;
                default:
                    break;
            }
        }
    }

    if(inPage && widget == m_title) {
        if(event->type() == QEvent::MouseButtonPress) {
            // QLabel ignores presses, which would bubble up to the page and start a system move in
            // windowed mode, swallowing the double click that follows.
            return true;
        }
        if(event->type() == QEvent::MouseButtonDblClick) {
            editTrackInfo();
            return true;
        }
    }

    if(inPage && widget == m_seek) {
        switch(event->type()) {
            case QEvent::MouseMove: {
                const auto* mouse = static_cast<QMouseEvent*>(event);
                if(m_seek->maximum() > 0 && m_seek->width() > 0) {
                    const qreal ratio = std::clamp(mouse->position().x() / m_seek->width(), 0.0, 1.0);
                    const int value   = static_cast<int>(ratio * m_seek->maximum());
                    showHoverTip(formatTime(static_cast<uint64_t>(value)), m_seek,
                                 static_cast<int>(mouse->position().x()));
                }
                break;
            }
            case QEvent::Leave:
                hideHoverTip();
                break;
            case QEvent::Wheel: {
                const auto* wheel = static_cast<QWheelEvent*>(event);
                const int step    = (wheel->modifiers() & Qt::ShiftModifier) ? SeekFineStepMs : SeekStepMs;
                const int forward = (wheel->angleDelta().y() >= 0) ? 1 : -1;
                const int position
                    = m_seeking ? m_seek->value() : static_cast<int>(m_playerController->currentPosition());
                const int target = std::clamp(position + (forward * step), 0, m_seek->maximum());

                // Holding Shift gives a one second nudge, which is what makes a precise cue possible
                // without dragging the thumb.
                m_playerController->seek(static_cast<uint64_t>(target));
                showHoverTip(formatTime(static_cast<uint64_t>(target)), m_seek, m_seek->width() / 2);
                return true;
            }
            default:
                break;
        }
    }

    if(inPage && widget == m_volume) {
        switch(event->type()) {
            case QEvent::MouseMove: {
                const auto* mouse = static_cast<QMouseEvent*>(event);
                if(m_volume->width() > 0) {
                    const qreal ratio = std::clamp(mouse->position().x() / m_volume->width(), 0.0, 1.0);
                    showHoverTip(QStringLiteral("音量 %1%").arg(static_cast<int>(std::round(ratio * 100.0))), m_volume,
                                 static_cast<int>(mouse->position().x()));
                }
                break;
            }
            case QEvent::Leave:
                hideHoverTip();
                break;
            case QEvent::Wheel: {
                const auto* wheel = static_cast<QWheelEvent*>(event);
                const int step    = (wheel->modifiers() & Qt::ShiftModifier) ? 1 : VolumeStep;
                changeVolume((wheel->angleDelta().y() >= 0) ? step : -step);
                showHoverTip(
                    QStringLiteral("音量 %1%")
                        .arg(static_cast<int>(qRound(m_settings->value<Settings::Core::OutputVolume>() * 100.0))),
                    m_volume, m_volume->width() / 2);
                return true;
            }
            default:
                break;
        }
    }

    if(m_trackListOpen && event->type() == QEvent::MouseButtonPress) {
        // Presses inside the drawer, or on its own trigger button, keep it open. Anything else in
        // this window - artwork, lyrics, controls, background - dismisses it.
        if(widget && widget->window() == this && widget != m_trackListButton && widget != m_trackListPanel
           && !m_trackListPanel->isAncestorOf(widget)) {
            setTrackListOpen(false);
        }
    }

    return QWidget::eventFilter(watched, event);
}

void FullScreenNowPlaying::mousePressEvent(QMouseEvent* event)
{
    // The transport strip never leaves the screen, so a press is always meant for the page itself: no
    // click is spent on waking the controls, and the artwork answers immediately even while the title
    // strip is still faded out.
    restartIdleTimer();

    if(event->button() == Qt::LeftButton && !isFullScreen()) {
        if(QWindow* handle = windowHandle()) {
            handle->startSystemMove();
            return;
        }
    }

    QWidget::mousePressEvent(event);
}

void FullScreenNowPlaying::mouseDoubleClickEvent(QMouseEvent* event)
{
    if(event->button() == Qt::LeftButton) {
        toggleWindowMode();
        return;
    }

    QWidget::mouseDoubleClickEvent(event);
}

} // namespace Fooyin::NowPlaying

#include "moc_fullscreennowplaying.cpp"
