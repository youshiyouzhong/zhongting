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

#pragma once

#include <core/playlist/playlist.h>

#include <QIcon>
#include <QStringList>
#include <QWidget>

class QHideEvent;

namespace Fooyin {
/*!
 * A popup card listing the playback modes, styled as a floating sheet that opens above the button
 * which triggered it. The four entries are mutually exclusive versions of what used to live in two
 * separate repeat/shuffle menus.
 */
class PlaybackModeMenu : public QWidget
{
    Q_OBJECT

public:
    explicit PlaybackModeMenu(QWidget* parent = nullptr);
    ~PlaybackModeMenu() override;

    /*! Icon showing the current playback mode, for the button that opens this menu. */
    [[nodiscard]] static QIcon modeIcon(Playlist::PlayModes mode, const QPalette& palette);

    void setPlayMode(Playlist::PlayModes mode);

    /*! Shows the card above @p anchor, with the pointer lined up with its centre. */
    void showAbove(QWidget* anchor);

Q_SIGNALS:
    void modeSelected(Playlist::PlayModes mode);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    [[nodiscard]] int rowAt(int y) const;

    Playlist::PlayModes m_mode;
    QStringList m_labels;
    int m_hoverRow;
    int m_arrowCentre;
};
} // namespace Fooyin
