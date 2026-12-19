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

#include <QDialog>
#include <QVector>

class QLabel;
class QLineEdit;
class QNetworkAccessManager;
class QNetworkReply;
class QPlainTextEdit;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace Fooyin::NowPlaying {
/*!
 * Looks up lyrics for the playing track in two online databases and lets the user choose one of the
 * matches.
 *
 * LRCLIB is asked first because it is free and open, but its Chinese catalogue is thin and often holds
 * plain text only, which the page cannot follow along with. NetEase Cloud Music covers Mandarin and
 * Cantonese tracks far better and publishes timed lyrics, so its hits are listed beside LRCLIB's. A
 * NetEase hit only carries an id until it is picked: the lyrics are fetched then, one request instead
 * of one per listed song.
 *
 * The track's own title and artist prefill the search, but both stay editable: covers are often
 * mistagged, and a single corrected word can turn an empty search into a match.
 */
class LyricsSearchDialog : public QDialog
{
    Q_OBJECT

public:
    LyricsSearchDialog(const QString& title, const QString& artist, const QString& album, int durationMs,
                       QWidget* parent = nullptr);
    ~LyricsSearchDialog() override;

    /*! The lyrics of the chosen result, timed when the database has a timed version. Empty when nothing
     *  was chosen. */
    [[nodiscard]] QString lyrics() const;
    /*! Whether @fn lyrics carries a timing grid. */
    [[nodiscard]] bool isSynchronised() const;
    /*! Title and artist of the chosen result, for the page's read-out of what was saved. */
    [[nodiscard]] QString chosenTitle() const;
    [[nodiscard]] QString chosenArtist() const;

protected:
    void showEvent(QShowEvent* event) override;

private:
    struct Result
    {
        enum class Source
        {
            Lrclib,
            Netease,
        };

        QString trackName;
        QString artistName;
        QString albumName;
        QString syncedLyrics;
        QString plainLyrics;
        int durationMs{0};
        Source source{Source::Lrclib};
        /*! Song id on the source, which is what the NetEase lyric request is keyed by. */
        qint64 sourceId{0};
        /*! False for a NetEase hit whose lyrics have not been fetched yet. */
        bool lyricsLoaded{true};
    };

    void search();
    void handleSearchReply(QNetworkReply* reply);
    void handleLyricReply(QNetworkReply* reply);
    void parseLrclib(const QByteArray& payload);
    void parseNetease(const QByteArray& payload);
    void requestNeteaseLyrics(int row);
    void abortReplies();
    void populate();
    [[nodiscard]] QString searchKeyword() const;
    [[nodiscard]] bool bothSearchesDone() const;
    void updatePreview();
    void updateButtons();
    void updateRow(int row);

    [[nodiscard]] const Result* resultAt(int row) const;
    [[nodiscard]] Result* mutableResultAt(int row);

    QLineEdit* m_titleEdit;
    QLineEdit* m_artistEdit;
    QPushButton* m_searchButton;
    QPushButton* m_acceptButton;
    QTreeWidget* m_results;
    QPlainTextEdit* m_preview;
    QLabel* m_status;
    QNetworkAccessManager* m_network;
    QNetworkReply* m_lrclibReply;
    QNetworkReply* m_neteaseReply;
    QNetworkReply* m_lyricReply;
    QVector<Result> m_entries;
    QVector<Result> m_lrclibResults;
    QVector<Result> m_neteaseResults;
    QString m_albumName;
    QString m_errorText;
    int m_durationMs;
    /*! Row whose NetEase lyrics are being fetched, or -1 when nothing is in flight. */
    int m_lyricRow;
};
} // namespace Fooyin::NowPlaying
