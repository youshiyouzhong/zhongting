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

#include <core/track.h>

#include <QDialog>

#include <memory>

class QLabel;
class QLineEdit;
class QPushButton;
class QShowEvent;

namespace Fooyin {
class ArtworkFinder;
class ArtworkModel;
class CoverRepository;
class ExpandedTreeView;
class MusicLibrary;
class NetworkAccessManager;
class SettingsManager;
struct ArtworkResult;

namespace NowPlaying {
/*!
 * Searches online artwork for one track and writes the chosen image back to it.
 *
 * The page already knows the playing track, so the title, artist and album are prefilled from the same
 * script settings the main artwork finder uses. All three stay editable: a single corrected word often
 * turns an empty search into a match, and a track with no album tag needs the song name to drive the
 * lookup. The dialog works on the track it was opened for, so a track change while it is open cannot
 * write a sleeve to the wrong song.
 */
class ArtworkSearchDialog : public QDialog
{
    Q_OBJECT

public:
    ArtworkSearchDialog(const Track& track, std::shared_ptr<NetworkAccessManager> networkManager, MusicLibrary* library,
                        CoverRepository* coverRepository, SettingsManager* settings, QWidget* parent = nullptr);
    ~ArtworkSearchDialog() override;

Q_SIGNALS:
    /*! Emitted once the chosen image has been written to the track. */
    void coverApplied();

protected:
    void showEvent(QShowEvent* event) override;
    void reject() override;

private:
    void search();
    void searchFinished();
    void updateSelection();
    void updateStatus();
    void applySelected();
    void saveSelected();
    void finishApply();
    /*! Writes @p data as the front cover and reports success through finishApply.
     *
     *  The file can be refused for a moment (playback that has just stopped is still closing its handle,
     *  or the page is writing a sleeve it fetched on its own), so attempts are retried briefly; @p attempt
     *  counts them.
     */
    void writeCover(const Track& track, const QString& mimeType, const QByteArray& data, int attempt);

    [[nodiscard]] ArtworkResult selectedResult() const;
    [[nodiscard]] bool hasSelection() const;

    Track m_track;
    std::shared_ptr<NetworkAccessManager> m_networkManager;
    MusicLibrary* m_library;
    CoverRepository* m_coverRepository;
    SettingsManager* m_settings;

    ArtworkFinder* m_finder;
    ArtworkModel* m_model;
    ExpandedTreeView* m_view;

    QLineEdit* m_titleEdit;
    QLineEdit* m_artistEdit;
    QLineEdit* m_albumEdit;
    QPushButton* m_searchButton;
    QPushButton* m_applyButton;
    QPushButton* m_saveButton;
    QLabel* m_status;

    bool m_searching;
    bool m_applying;
    bool m_searched;
};
} // namespace NowPlaying
} // namespace Fooyin
