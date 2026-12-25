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
#include <QString>

class QCheckBox;
class QLabel;
class QLineEdit;

namespace Fooyin::NowPlaying {
/*!
 * Edits the tags of a single track from the full screen page.
 *
 * Only the fields a listener is likely to fix by hand are shown: a cover can be tagged with the wrong
 * artist or a filename instead of a title, and correcting that should not mean leaving the page for the
 * tag editor panel. Everything not shown is carried over untouched, so a save never drops fields the
 * dialog has no say about.
 *
 * The same dialog can rename the file. A retagged title usually should follow into the filename, so the
 * new name is derived from the edited fields while it has not been touched by hand, and can still be
 * typed over for any other scheme.
 */
class TrackInfoDialog : public QDialog
{
    Q_OBJECT

public:
    explicit TrackInfoDialog(const Track& track, QWidget* parent = nullptr);

    /*! The track with the edited fields applied. File path and everything else are unchanged, the page
     *  renames the file separately once the tags are written. */
    [[nodiscard]] Track editedTrack() const;

    /*! Whether the file should be renamed on save. Always false when the track has no local file. */
    [[nodiscard]] bool renameFile() const;
    /*! The new file name without extension. Only meaningful when @fn renameFile is true. */
    [[nodiscard]] QString newFileName() const;

protected:
    void accept() override;

private:
    void refreshNameSuggestion();
    void updateStates();

    Track m_track;

    QLineEdit* m_title;
    QLineEdit* m_artists;
    QLineEdit* m_album;
    QLineEdit* m_albumArtists;
    QLineEdit* m_year;
    QLineEdit* m_trackNumber;
    QLineEdit* m_discNumber;
    QLineEdit* m_genres;
    QLineEdit* m_comment;

    QCheckBox* m_rename;
    QLineEdit* m_fileName;
    QLabel* m_namePreview;
    /*! Set once the name has been typed over, so a later edit of the tags leaves it alone. */
    bool m_nameEdited;
    /*! The file name the rename starts from, used when no tag suggests a better one. */
    QString m_suggestedName;
};
} // namespace Fooyin::NowPlaying
