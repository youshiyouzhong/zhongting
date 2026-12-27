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

#include "neteaseartwork.h"

#include <core/network/networkaccessmanager.h>

#include <QJsonArray>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>
#include <QUrlQuery>

using namespace Qt::StringLiterals;

namespace {
constexpr auto SearchEndpoint = "https://music.163.com/api/search/get";
constexpr auto AlbumEndpoint  = "https://music.163.com/api/v1/album/%1";
// NetEase refuses a bare library user agent at its gateway, and the album endpoint is only served to
// browser-shaped requests.
constexpr auto NeteaseUserAgent = "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36"
                                  " (KHTML, like Gecko) Chrome/120.0.0.0 Safari/537.36";
constexpr int RequestTimeoutMs  = 8000;
constexpr int MaxResults        = 8;
constexpr int MaxAlbumDetails   = 4;

QUrl normalizeImageUrl(QString url)
{
    url = url.trimmed();
    if(url.isEmpty()) {
        return {};
    }

    // The search payload still reports http:// for some releases. The same host serves https, and a
    // plain http image is refused by modern policies, so upgrade before handing the URL out.
    if(url.startsWith(u"http://"_s)) {
        url.replace(0, 7, u"https://"_s);
    }

    return QUrl{url};
}

QString artistsFromArray(const QJsonArray& artists)
{
    QStringList names;
    for(const QJsonValue& value : artists) {
        const QString name = value.toObject().value(u"name"_s).toString();
        if(!name.isEmpty()) {
            names.append(name);
        }
    }
    return names.join(u"/"_s);
}

QString albumArtist(const QJsonObject& album)
{
    QString artist = artistsFromArray(album.value(u"artists"_s).toArray());
    if(artist.isEmpty()) {
        artist = album.value(u"artist"_s).toObject().value(u"name"_s).toString();
    }
    return artist;
}

QUrl albumImage(const QJsonObject& album)
{
    QUrl image = normalizeImageUrl(album.value(u"picUrl"_s).toString());
    if(image.isEmpty()) {
        image = normalizeImageUrl(album.value(u"blurPicUrl"_s).toString());
    }
    return image;
}
} // namespace

namespace Fooyin {
NeteaseArtwork::NeteaseArtwork(NetworkAccessManager* network, SettingsManager* settings, int index, bool enabled,
                               QObject* parent)
    : ArtworkSource{network, settings, index, enabled, parent}
{ }

NeteaseArtwork::~NeteaseArtwork()
{
    cancelPending();
}

QString NeteaseArtwork::name() const
{
    return u"网易云音乐"_s;
}

CoverTypes NeteaseArtwork::supportedTypes() const
{
    return {Track::Cover::Front};
}

void NeteaseArtwork::search(const SearchParams& params)
{
    cancelPending();

    m_params = params;
    m_results.clear();
    m_seenUrls.clear();

    if(params.type != Track::Cover::Front) {
        Q_EMIT searchResult({});
        return;
    }

    const QString artist = params.artist.trimmed();
    const QString album  = params.album.trimmed();
    const QString title  = params.title.trimmed();

    if(artist.isEmpty() && album.isEmpty() && title.isEmpty()) {
        Q_EMIT searchResult({});
        return;
    }

    // An album name is what the catalogue indexes most reliably, so it wins when present. Without one
    // the song title is the only handle on the release, which means a track search followed by album
    // detail requests.
    const bool songSearch = album.isEmpty() && !title.isEmpty();
    startSearch(songSearch);
}

void NeteaseArtwork::startSearch(bool songSearch)
{
    m_useSongSearch = songSearch;

    QString query = m_params.artist.trimmed();
    const QString target = songSearch ? m_params.title.trimmed() : m_params.album.trimmed();

    if(!target.isEmpty()) {
        if(!query.isEmpty()) {
            query += u' ';
        }
        query += target;
    }

    if(query.trimmed().isEmpty()) {
        Q_EMIT searchResult({});
        return;
    }

    QUrl url{QString::fromLatin1(SearchEndpoint)};
    QUrlQuery searchQuery;
    searchQuery.addQueryItem(u"s"_s, query);
    searchQuery.addQueryItem(u"type"_s, songSearch ? u"1"_s : u"10"_s);
    searchQuery.addQueryItem(u"limit"_s, songSearch ? u"20"_s : u"10"_s);
    searchQuery.addQueryItem(u"offset"_s, u"0"_s);
    url.setQuery(searchQuery);

    QNetworkReply* reply = network()->get(makeRequest(url));
    setReply(reply);
    QObject::connect(reply, &QNetworkReply::finished, this, &NeteaseArtwork::handleSearchReply);
}

QNetworkRequest NeteaseArtwork::makeRequest(const QUrl& url) const
{
    QNetworkRequest request{url};
    request.setRawHeader("Accept", "application/json");
    request.setRawHeader("Referer", "https://music.163.com/");
    request.setHeader(QNetworkRequest::UserAgentHeader, QString::fromLatin1(NeteaseUserAgent));
    request.setTransferTimeout(RequestTimeoutMs);
    return request;
}

void NeteaseArtwork::handleSearchReply()
{
    auto* reply = qobject_cast<QNetworkReply*>(sender());
    if(reply == nullptr || reply != this->reply()) {
        if(reply != nullptr) {
            reply->deleteLater();
        }
        return;
    }

    QJsonObject object;
    const bool ok = getJsonFromReply(reply, &object);
    resetReply();

    if(!ok) {
        Q_EMIT searchResult({});
        return;
    }

    const QJsonObject result = object.value(u"result"_s).toObject();

    if(m_useSongSearch) {
        const QJsonArray songs = result.value(u"songs"_s).toArray();

        QList<qint64> albumIds;
        for(const QJsonValue& value : songs) {
            const QJsonObject song       = value.toObject();
            const QJsonObject album      = song.value(u"album"_s).toObject();
            const qint64 albumId         = album.value(u"id"_s).toVariant().toLongLong();
            const QUrl directImage       = albumImage(album);
            const QString artist         = artistsFromArray(song.value(u"artists"_s).toArray());
            const QString albumName      = album.value(u"name"_s).toString();

            if(!directImage.isEmpty()) {
                addResult(artist.isEmpty() ? m_params.artist : artist, albumName, directImage, true);
                continue;
            }

            if(albumId > 0 && !albumIds.contains(albumId) && albumIds.size() < MaxAlbumDetails) {
                albumIds.append(albumId);
            }
        }

        if(albumIds.isEmpty()) {
            Q_EMIT searchResult(m_results);
            return;
        }

        m_pendingDetails = static_cast<int>(albumIds.size());
        for(const qint64 albumId : albumIds) {
            QUrl albumUrl{QString::fromLatin1(AlbumEndpoint).arg(albumId)};
            QNetworkReply* detailReply = network()->get(makeRequest(albumUrl));
            m_detailReplies.append(detailReply);
            QObject::connect(detailReply, &QNetworkReply::finished, this,
                             [this, detailReply]() { handleAlbumReply(detailReply); });
        }
        return;
    }

    const QJsonArray albums = result.value(u"albums"_s).toArray();
    for(const QJsonValue& value : albums) {
        const QJsonObject album = value.toObject();
        const QString name      = album.value(u"name"_s).toString();
        const QString artist    = albumArtist(album);
        addResult(artist.isEmpty() ? m_params.artist : artist, name, albumImage(album));
    }

    // An album search can come back empty for a track whose sleeve is filed under another edition.
    // Falling back to the song's album keeps a song-name query useful even when the album tag is right
    // but the catalogue spells the release differently.
    if(m_results.empty() && !m_params.album.trimmed().isEmpty() && !m_params.title.trimmed().isEmpty()) {
        startSearch(true);
        return;
    }

    Q_EMIT searchResult(m_results);
}

void NeteaseArtwork::handleAlbumReply(QNetworkReply* reply)
{
    if(reply == nullptr) {
        finishDetails();
        return;
    }

    m_detailReplies.removeAll(reply);

    QJsonObject object;
    const bool ok = getJsonFromReply(reply, &object);
    reply->deleteLater();

    if(ok) {
        const QJsonObject album = object.value(u"album"_s).toObject();
        const QString name      = album.value(u"name"_s).toString();
        const QString artist    = albumArtist(album);
        addResult(artist.isEmpty() ? m_params.artist : artist, name, albumImage(album), true);
    }

    finishDetails();
}

void NeteaseArtwork::finishDetails()
{
    if(m_pendingDetails > 0) {
        --m_pendingDetails;
    }

    if(m_pendingDetails > 0) {
        return;
    }

    Q_EMIT searchResult(m_results);
}

void NeteaseArtwork::cancelPending()
{
    for(QNetworkReply* reply : std::as_const(m_detailReplies)) {
        if(reply != nullptr) {
            reply->disconnect(this);
            reply->abort();
            reply->deleteLater();
        }
    }
    m_detailReplies.clear();
    m_pendingDetails = 0;

    if(QNetworkReply* current = this->reply(); current != nullptr) {
        current->disconnect(this);
        current->abort();
        resetReply();
    }
}

void NeteaseArtwork::addResult(const QString& artist, const QString& album, const QUrl& imageUrl, bool titleMatch)
{
    if(imageUrl.isEmpty() || !imageUrl.isValid() || m_results.size() >= MaxResults) {
        return;
    }

    if(!m_seenUrls.insert(imageUrl.toString()).second) {
        return;
    }

    m_results.emplace_back(QStringList{artist}, album, imageUrl, titleMatch);
}
} // namespace Fooyin
