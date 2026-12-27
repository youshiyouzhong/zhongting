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

#include "artworksource.h"

#include <QList>

#include <set>

class QNetworkReply;

namespace Fooyin {
/*!
 * Album artwork from NetEase Cloud Music.
 *
 * The service is the one source of the set that is reliably reachable from mainland China, and it is
 * also the strongest catalogue for Chinese and Cantonese releases. Album searches answer with the
 * sleeve directly; a search by song name has to resolve the song's album first, so the album details
 * are fetched for a handful of hits before the results are handed back.
 */
class NeteaseArtwork : public ArtworkSource
{
    Q_OBJECT

public:
    NeteaseArtwork(NetworkAccessManager* network, SettingsManager* settings, int index, bool enabled,
                   QObject* parent = nullptr);
    ~NeteaseArtwork() override;

    [[nodiscard]] QString name() const override;
    [[nodiscard]] CoverTypes supportedTypes() const override;

    void search(const SearchParams& params) override;

private:
    void startSearch(bool songSearch);
    void handleSearchReply();
    void handleAlbumReply(QNetworkReply* reply);
    void finishDetails();
    void cancelPending();

    void addResult(const QString& artist, const QString& album, const QUrl& imageUrl, bool titleMatch = false);
    [[nodiscard]] QNetworkRequest makeRequest(const QUrl& url) const;

    SearchParams m_params;
    SearchResults m_results;
    std::set<QString> m_seenUrls;
    QList<QNetworkReply*> m_detailReplies;

    bool m_useSongSearch{false};
    int m_pendingDetails{0};
};
} // namespace Fooyin
