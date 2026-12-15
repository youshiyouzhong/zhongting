/*
 * Fooyin
 * Copyright © 2022, Luke Taylor <luket@pm.me>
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

#include "playlistcontrol.h"

#include <core/player/playercontroller.h>
#include <gui/guiconstants.h>
#include <gui/guisettings.h>
#include <gui/guiutils.h>
#include <gui/iconloader.h>
#include <gui/widgets/playbackmodemenu.h>
#include <gui/widgets/toolbutton.h>
#include <utils/actions/actionmanager.h>
#include <utils/settings/settingsmanager.h>
#include <utils/utils.h>

#include <QBoxLayout>
#include <QContextMenuEvent>
#include <QHBoxLayout>
#include <QJsonObject>
#include <QMenu>
#include <QResizeEvent>

using namespace Qt::StringLiterals;

namespace Fooyin {
PlaylistControl::PlaylistControl(PlayerController* playerController, SettingsManager* settings, QWidget* parent)
    : FyWidget{parent}
    , m_playerController{playerController}
    , m_layout{new QHBoxLayout(this)}
    , m_mode{new ToolButton(settings, this)}
    , m_modeMenu{nullptr}
    , m_orientation{Qt::Horizontal}
    , m_autoOrientation{true}

{
    m_layout->setContentsMargins({});
    m_layout->setSpacing(0);

    m_layout->addWidget(m_mode);

    setMode(playerController->playMode());

    QObject::connect(m_mode, &ToolButton::clicked, this, &PlaylistControl::showModeMenu);

    QObject::connect(playerController, &PlayerController::playModeChanged, this, &PlaylistControl::setMode);

    settings->subscribe<Settings::Gui::IconTheme>(this, [this]() { setMode(m_playerController->playMode()); });
    settings->subscribe<Settings::Gui::ResolvedAppStyle>(this, [this]() { setMode(m_playerController->playMode()); });
}

QString PlaylistControl::name() const
{
    return tr("Playlist Controls");
}

QString PlaylistControl::layoutName() const
{
    return u"PlaylistControls"_s;
}

void PlaylistControl::saveLayoutData(QJsonObject& layout)
{
    if(!m_autoOrientation) {
        layout["Orientation"_L1] = m_orientation;
    }
}

void PlaylistControl::loadLayoutData(const QJsonObject& layout)
{
    if(layout.contains("Orientation"_L1)) {
        const auto orientation = static_cast<Qt::Orientation>(layout.value("Orientation"_L1).toInt());
        if(orientation == Qt::Horizontal || orientation == Qt::Vertical) {
            m_orientation     = orientation;
            m_autoOrientation = false;
            updateOrientation();
        }
    }
}

void PlaylistControl::populateContextMenu(QMenu* menu)
{
    Gui::addOrientationMenu(menu, this,
                            {.title      = tr("Orientation"),
                             .automatic  = tr("Automatic"),
                             .horizontal = tr("Horizontal"),
                             .vertical   = tr("Vertical")},
                            m_autoOrientation, m_orientation, [this](std::optional<Qt::Orientation> orientation) {
                                m_autoOrientation = !orientation.has_value();
                                if(orientation) {
                                    m_orientation = *orientation;
                                }
                                updateOrientation();
                            });
}

void PlaylistControl::changeEvent(QEvent* event)
{
    FyWidget::changeEvent(event);
    if(event->type() == QEvent::PaletteChange) {
        setMode(m_playerController->playMode());
    }
}

void PlaylistControl::contextMenuEvent(QContextMenuEvent* event)
{
    auto* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    populateContextMenu(menu);
    menu->popup(event->globalPos());
}

void PlaylistControl::resizeEvent(QResizeEvent* event)
{
    updateOrientation();
    FyWidget::resizeEvent(event);
}

void PlaylistControl::updateOrientation()
{
    auto orientation{m_orientation};
    if(m_autoOrientation) {
        orientation = automaticOrientation();
    }
    const auto direction = orientation == Qt::Vertical ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight;
    if(m_layout->direction() != direction) {
        m_layout->setDirection(direction);
    }
    updateOrientationConstraints(m_autoOrientation, m_layout->minimumSize());
}

void PlaylistControl::showModeMenu()
{
    if(!m_modeMenu) {
        m_modeMenu = new PlaybackModeMenu{this};
        QObject::connect(m_modeMenu, &PlaybackModeMenu::modeSelected, this,
                         [this](Playlist::PlayModes mode) { m_playerController->setPlayMode(mode); });
    }

    m_modeMenu->setPlayMode(m_playerController->playMode());
    m_modeMenu->showAbove(m_mode);
}

void PlaylistControl::setMode(Playlist::PlayModes mode) const
{
    m_mode->setIcon(PlaybackModeMenu::modeIcon(mode, palette()));

    if(mode & Playlist::RepeatTrack) {
        m_mode->setToolTip(tr("Repeat track"));
    }
    else if(mode & (Playlist::RepeatPlaylist | Playlist::RepeatAlbum)) {
        m_mode->setToolTip(tr("Repeat playlist"));
    }
    else if(mode & (Playlist::ShuffleTracks | Playlist::ShuffleAlbums | Playlist::Random)) {
        m_mode->setToolTip(tr("Shuffle tracks"));
    }
    else {
        m_mode->setToolTip(tr("Play in order"));
    }
}
} // namespace Fooyin

#include "moc_playlistcontrol.cpp"
