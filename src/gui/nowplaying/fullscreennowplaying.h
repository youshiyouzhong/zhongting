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

#include <core/player/playerdefs.h>
#include <core/track.h>
#include <gui/internalguisettings.h>

#include <QColor>
#include <QIcon>
#include <QPixmap>
#include <QRect>
#include <QSet>
#include <QString>
#include <QWidget>

#include <functional>
#include <memory>

class QFrame;
class QImage;
class QLabel;
class QListWidget;
class QPropertyAnimation;
class QPushButton;
class QSlider;
class QTimer;
class QToolButton;
class QVariantAnimation;
class QGraphicsOpacityEffect;

namespace Fooyin {
namespace NowPlaying {
class GlassTip;
} // namespace NowPlaying
class ArtworkFinder;
class CoverProvider;
class MusicLibrary;
class NetworkAccessManager;
class PlaybackModeMenu;
class Playlist;
class PlayerController;
class PlaylistHandler;
class SettingsManager;

namespace NowPlaying {
class LyricScroller;

/*!
 * Turntable styled artwork: a dark brushed chassis carrying a vinyl disc with the album art printed
 * on its label, a tonearm above it, and an accent rim whose colour is sampled from the artwork.
 *
 * The record spins while playback runs and coasts to a stop when it pauses, while the tonearm swings
 * out over the chassis and drops onto the pressing with the same state change.
 */
class Turntable : public QWidget
{
    Q_OBJECT

public:
    explicit Turntable(QWidget* parent = nullptr);

    void setCover(const QPixmap& cover);
    void setPlaying(bool playing);
    void refreshTheme();

    /*!
     * Lets the user say whether saturated colour or covered area decides the colour of the pressing.
     * The accent is resampled and the cached layers rebuilt, so a change shows up on the current track.
     */
    void setAccentBias(Settings::Gui::Internal::AccentBias bias);

    /*! The colour the pressing reads as, taken from the artwork. The page tints its backdrop with it. */
    [[nodiscard]] QColor accent() const;

Q_SIGNALS:
    /*! Emitted on a left click on the artwork, which the page maps to play/pause. */
    void clicked();
    /*! Emitted on a right click, carrying the click position in local coordinates. */
    void contextMenuRequested(const QPoint& pos);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:
    void refreshAccent();
    void buildPlateCache();
    void buildRecordCache();
    void buildSheenCache();
    void buildLabelCaches();
    void advanceSpin();

    QPixmap m_cover;
    QPixmap m_plateCache;
    QPixmap m_recordCache;
    /*! The fixed light on the disc: it belongs to the room, not the pressing, so it is painted once
     *  instead of being rebuilt for every rotation frame. */
    QPixmap m_sheenCache;
    /*! The label artwork, pre-scaled to the label size so rotation never scales a full cover. */
    QPixmap m_labelArtCache;
    /*! Label rim, rim shadow and the printed edge a pale pressing needs, all fixed in place. */
    QPixmap m_labelOverlayCache;
    QColor m_accent;
    /*! The artwork reads as dark, so the pressing is a dark vinyl rather than white vinyl.
     *  Decided from the cover's own brightness, not from the page theme. */
    bool m_pressDark{false};
    Settings::Gui::Internal::AccentBias m_accentBias{Settings::Gui::Internal::AccentBias::Vivid};
    qreal m_recordSide;
    qreal m_sheenSide{0.0};
    QColor m_sheenAccent;
    bool m_sheenLight{false};
    qreal m_labelSide{0.0};
    QColor m_labelAccent;
    bool m_labelPalePress{false};
    qint64 m_labelCoverKey{-1};

    QTimer* m_spinTimer;
    QVariantAnimation* m_armAnimation;

    qreal m_angle;
    qreal m_spinVelocity;
    qreal m_armDrop;
    bool m_playing;
};

/*!
 * Full screen "now playing" window in the style of a mobile music player.
 *
 * The window replaces nothing: it is a separate top level surface that mirrors the current
 * playback state. It shows a blurred artwork backdrop, the artwork itself, titled metadata and
 * smoothly scrolling lyrics, with transport, seek, play mode and volume controls along the bottom.
 *
 * Playback state is read from @p playerController and artwork from @p coverProvider, so every
 * control stays in sync with the rest of the application. Lyrics are taken from embedded tags or a
 * sibling .lrc file, see @fn readLyrics.
 */
class FullScreenNowPlaying : public QWidget
{
    Q_OBJECT

public:
    FullScreenNowPlaying(PlayerController* playerController, CoverProvider* coverProvider, MusicLibrary* library,
                         PlaylistHandler* playlistHandler, SettingsManager* settings,
                         std::shared_ptr<NetworkAccessManager> networkManager, QWidget* parent = nullptr);
    ~FullScreenNowPlaying() override;

    /*! Shows the window and refreshes it from the current playback state. */
    void showNowPlaying();

    /*! Where the page should shrink to when it closes, in global coordinates. The provider is queried
     *  each time the page is exited, so a moved or resized artwork is always picked up. A null rect
     *  exits without an animation. */
    void setCollapseTargetProvider(std::function<QRect()> provider);

Q_SIGNALS:
    /*! Emitted as the exit animation starts, before the page is hidden, so the main window can come back
     *  underneath the collapsing page. */
    void closing();
    void closed();
    /*! Emitted when the window's own close button is used. Every window should go away, not just this
     *  page, so the application decides: quit, or keep playing from the system tray. */
    void closeAllRequested();

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void buildUi();
    void connectPlayer();
    void changeEvent(QEvent* event) override;
    void applyPageTheme();

    void currentTrackChanged(const Track& track);
    void playStateChanged(Player::PlayState state);
    void positionChanged(uint64_t ms);
    void playModeChanged();
    void outputVolumeChanged(double volume);
    void coverAdded(const Track& track);

    void updateTrackInfo();
    void updateMetadataLabels();
    void updatePlayState();
    void updatePlayMode();
    void updateVolumeIcon();
    void updateSeekRange();
    void updateUpNext();

    /*! Immersive mode: the chrome fades away while the pointer rests and comes back on any input. */
    void setChromeVisible(bool visible);
    void restartIdleTimer();

    /*! Small floating read-out above @p anchor, used by the seek and volume hover states. */
    void showHoverTip(const QString& text, QWidget* anchor, int xPos);
    void hideHoverTip();
    /*! Gives a control a hint that is shown in the glass pill on hover, replacing the native tooltip. */
    void setControlTip(QWidget* widget, const QString& text);

    /*! Preview a timing nudge; the value is only persisted after the user confirms it. */
    void nudgeLyricOffset(int deltaMs);
    void confirmLyricOffset();
    void discardLyricOffset();
    void resetLyricOffset();
    [[nodiscard]] bool hasPendingLyricOffset() const;
    void updateLyricOffsetBar();
    void layoutLyricOffsetBar();
    void showLyricOffsetBar();
    void hideLyricOffsetBar();

    /*! Lyric timing offsets are remembered per track, keyed by its file path. */
    [[nodiscard]] QString lyricOffsetFile() const;
    [[nodiscard]] QString lyricOffsetKey() const;
    [[nodiscard]] int storedLyricOffset() const;
    void storeLyricOffset(int offset);

    /*! One-screen cheat sheet of the page's keyboard and pointer shortcuts. */
    void buildShortcutPanel();
    void toggleShortcutPanel();
    void buildLyricOffsetBar();

    void openCoverLightbox();
    void saveCoverImage();
    void attachCoverImage();
    void searchOnlineArtwork();
    void showCoverMenu(const QPoint& pos);

    /*! Asks the enabled artwork sources for a front cover when the track has none, so the platter is
     *  not left blank. The sources are ordered NetEase first, and the first usable image wins. */
    void fetchOnlineArtwork();
    /*! Puts a cover fetched online on the page, provided @p track is still the one playing. */
    void finishOnlineArtwork(const QImage& image, const Track& track);

    /*! Edits the tags of the playing track, and optionally renames its file, without leaving the page. */
    void editTrackInfo();
    /*! Writes @p edited to its file and continues with finishTrackEdit on success.
     *
     *  Stopping playback only starts releasing the file, so the first write can still be refused by the
     *  access coordinator while the engine closes its handle. Attempts are retried briefly (@p attempt
     *  counts them) before the failure is reported. */
    void writeEditedTrack(const Track& target, const Track& edited, const QString& targetPath, bool resumePlayback,
                          bool wasPaused, uint64_t resumePosition, int attempt);
    /*! Renames the file (when @p targetPath is not empty), updates the library and page to match, and
     *  resumes playback if it was stopped for the rename. Any failure is reported instead of being
     *  swallowed: the tags stay written either way. */
    void finishTrackEdit(const Track& original, const Track& edited, const QString& targetPath, bool resumePlayback,
                         bool wasPaused, uint64_t resumePosition);
    /*! Brings the page in line with a track whose tags, and possibly path, were just changed. */
    void applyEditedTrack(const Track& previous, const Track& edited);
    /*! Carries the sidecar lyric file and the remembered lyric offset over to a renamed file. */
    void migrateTrackSidecars(const Track& before, const Track& after);
    /*! Starts playback again after a rename, restoring the position and paused state once the new file
     *  is open and seekable. */
    void resumeAfterRename(const Track& previous, const Track& updated, uint64_t position, bool wasPaused);

    [[nodiscard]] qreal fontScale() const;
    [[nodiscard]] int trackRowHeight() const;
    void updateTrackRowMetrics();

    void loadCover();
    void loadLyrics();
    void refreshBackground();

    /*! Looks the track up in the online lyrics database, lets the user pick a match, and files it as a
     *  .lrc beside the audio so the choice survives the next time the track is loaded. */
    void searchOnlineLyrics();
    void applyChosenLyrics(const QString& content);
    /*! The .lrc path that belongs to the playing track. Empty when the track has no local file, which
     *  is the case for radio streams. */
    [[nodiscard]] QString lyricsFilePath() const;

    void seekTo(int ms);
    void toggleWindowMode();
    void exitNowPlaying();
    void changeVolume(int delta);
    void toggleMute();

    void buildTrackListPanel();
    void refreshTrackList();
    void toggleTrackList();
    void setTrackListOpen(bool open);
    void layoutTrackListButton();
    void layoutTrackListPanel();
    void playTrackAt(int row);
    void updatePlayingRow();

    [[nodiscard]] QIcon darkIcon(const char* name) const;
    [[nodiscard]] QIcon lightIcon(const char* name) const;
    /*! Glyph set that reads against the page, which follows the theme rather than a fixed dark page. */
    [[nodiscard]] QIcon themedIcon(const char* name) const;
    /*! Glyph set that reads against the accent fill of the play button. */
    [[nodiscard]] QIcon accentIcon(const char* name) const;
    [[nodiscard]] static QString formatTime(uint64_t ms);

    PlayerController* m_playerController;
    CoverProvider* m_coverProvider;
    MusicLibrary* m_library;
    PlaylistHandler* m_playlistHandler;
    SettingsManager* m_settings;
    std::shared_ptr<NetworkAccessManager> m_networkManager;

    Track m_track;
    QPixmap m_cover;
    QPixmap m_background;
    bool m_hasArtwork;

    TrackList m_libraryTracks;
    Playlist* m_trackListPlaylist;
    QWidget* m_trackListPanel;
    QLabel* m_trackListTitle;
    QListWidget* m_trackListView;
    QLabel* m_trackListCount;
    QToolButton* m_trackListClose;
    QPropertyAnimation* m_trackListAnimation;
    bool m_trackListOpen;
    int m_trackListWidth;

    Turntable* m_turntable;
    LyricScroller* m_lyrics;

    QWidget* m_topBar;
    QGraphicsOpacityEffect* m_topBarFade;
    NowPlaying::GlassTip* m_hoverTip;
    QWidget* m_shortcutPanel;
    QTimer* m_idleTimer;
    bool m_chromeVisible;

    QLabel* m_title;
    QLabel* m_meta;
    QLabel* m_upNext;
    QLabel* m_elapsed;
    QLabel* m_total;

    QString m_backgroundKey;
    QTimer* m_backgroundTimer;
    QObject* m_coverWatcher;

    /*! Cover taken from the online sources for the current album: the repository has nothing for such
     *  a track, so it has to be kept here to survive a reload of the page. */
    QPixmap m_onlineCover;
    QString m_onlineCoverKey;
    ArtworkFinder* m_onlineArtworkFinder;
    /*! Albums already looked up, whether or not a cover was found. Repeating a miss on every track of
     *  the album would only spend the sources' request quota. */
    QSet<QString> m_artworkLookups;

    int m_lyricOffset;
    int m_savedLyricOffset;
    QTimer* m_lyricOffsetConfirmTimer;
    QFrame* m_lyricOffsetBar;
    QLabel* m_lyricOffsetText;
    QPushButton* m_lyricOffsetSave;
    QPushButton* m_lyricOffsetDiscard;
    QPushButton* m_lyricOffsetReset;

    QString m_titleText;
    QString m_artistText;
    QString m_albumText;

    QSlider* m_seek;
    QSlider* m_volume;

    QToolButton* m_collapse;
    QToolButton* m_fullScreenButton;
    QToolButton* m_trackListButton;
    QToolButton* m_prev;
    QToolButton* m_playPause;
    QToolButton* m_next;
    QToolButton* m_mode;
    PlaybackModeMenu* m_modeMenu;
    QToolButton* m_volumeIcon;
    QWidget* m_bottomBar;

    bool m_seeking;
    double m_lastVolume;

    std::function<QRect()> m_collapseTargetProvider;
    bool m_collapsing;
};
} // namespace NowPlaying
} // namespace Fooyin