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

#include "lyricssearchdialog.h"
#include "simplifiedchinese.h"

#include <QAbstractItemView>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QShowEvent>
#include <QStringList>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QUrl>
#include <QUrlQuery>
#include <QVBoxLayout>

#include <algorithm>

namespace {
constexpr auto LrclibEndpoint  = "https://lrclib.net/api/search";
constexpr auto NeteaseEndpoint = "https://music.163.com/api/search/get";
constexpr auto NeteaseLyricUrl = "https://music.163.com/api/song/lyric";
constexpr auto UserAgent       = "zhongting-lyrics (https://github.com/youshiyouzhong/zhongting)";
// NetEase only answers browsers, a bare library user agent is refused by its gateway.
constexpr auto NeteaseUserAgent = "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36"
                                  " (KHTML, like Gecko) Chrome/120.0.0.0 Safari/537.36";
constexpr int RequestTimeoutMs  = 20000;
constexpr int MaxResults        = 40;
constexpr int MaxNeteaseHits    = 15;

// Same distance the page uses when it decides whether a hit is worth showing first.
constexpr int DurationToleranceMs = 5000;

QString formatDuration(int ms)
{
    if(ms <= 0) {
        return QStringLiteral("--:--");
    }

    const int totalSeconds = ms / 1000;
    return QStringLiteral("%1:%2").arg(totalSeconds / 60).arg(totalSeconds % 60, 2, 10, QLatin1Char('0'));
}

bool hasTimestamps(const QString& lyrics)
{
    static const QRegularExpression stamp{QStringLiteral(R"(\[\d{1,3}:\d{2})")};
    return stamp.match(lyrics).hasMatch();
}

QString stripTimestamps(const QString& lyrics)
{
    static const QRegularExpression stamp{QStringLiteral(R"(\[[^\]]*\]|\<\d{1,3}:\d{2}[^\>]*\>)")};

    QString text = lyrics;
    text.remove(stamp);
    text.replace(QRegularExpression{QStringLiteral("\n{3,}")}, QStringLiteral("\n\n"));
    return text.trimmed();
}

bool isPlaceholder(const QString& lyrics)
{
    return lyrics.trimmed().isEmpty() || lyrics.contains(QStringLiteral("纯音乐"))
        || lyrics.contains(QStringLiteral("暂无歌词")) || lyrics.contains(QStringLiteral("无歌词"));
}
} // namespace

namespace Fooyin::NowPlaying {
LyricsSearchDialog::LyricsSearchDialog(const QString& title, const QString& artist, const QString& album,
                                       int durationMs, QWidget* parent)
    : QDialog{parent}
    , m_titleEdit{new QLineEdit{title, this}}
    , m_artistEdit{new QLineEdit{artist, this}}
    , m_searchButton{new QPushButton{tr("搜索"), this}}
    , m_acceptButton{new QPushButton{tr("使用并保存"), this}}
    , m_results{new QTreeWidget{this}}
    , m_preview{new QPlainTextEdit{this}}
    , m_status{new QLabel{this}}
    , m_network{new QNetworkAccessManager{this}}
    , m_lrclibReply{nullptr}
    , m_neteaseReply{nullptr}
    , m_lyricReply{nullptr}
    , m_albumName{album}
    , m_durationMs{durationMs}
    , m_lyricRow{-1}
{
    setWindowTitle(tr("搜索在线歌词"));
    resize(820, 620);

    m_titleEdit->setPlaceholderText(tr("歌曲名"));
    m_artistEdit->setPlaceholderText(tr("歌手（可留空）"));
    m_titleEdit->setMinimumWidth(220);
    m_artistEdit->setMinimumWidth(160);
    m_searchButton->setDefault(true);

    auto* fields = new QHBoxLayout;
    fields->setContentsMargins(0, 0, 0, 0);
    fields->setSpacing(8);
    fields->addWidget(new QLabel{tr("歌曲名"), this});
    fields->addWidget(m_titleEdit, 2);
    fields->addWidget(new QLabel{tr("歌手"), this});
    fields->addWidget(m_artistEdit, 1);
    fields->addWidget(m_searchButton);

    m_results->setColumnCount(6);
    m_results->setHeaderLabels({tr("歌名"), tr("歌手"), tr("专辑"), tr("时长"), tr("歌词"), tr("来源")});
    m_results->setRootIsDecorated(false);
    m_results->setUniformRowHeights(true);
    m_results->setAlternatingRowColors(true);
    m_results->setSelectionMode(QAbstractItemView::SingleSelection);
    m_results->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_results->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_results->header()->setSectionResizeMode(1, QHeaderView::Interactive);
    m_results->header()->setSectionResizeMode(2, QHeaderView::Interactive);
    m_results->header()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    m_results->header()->setSectionResizeMode(4, QHeaderView::ResizeToContents);
    m_results->header()->setSectionResizeMode(5, QHeaderView::ResizeToContents);
    m_results->setColumnWidth(1, 150);
    m_results->setColumnWidth(2, 170);

    m_preview->setReadOnly(true);
    m_preview->setPlaceholderText(tr("选中一条结果后在这里预览歌词"));
    m_preview->setMinimumHeight(150);

    m_status->setWordWrap(true);

    auto* buttons = new QDialogButtonBox{this};
    buttons->addButton(m_acceptButton, QDialogButtonBox::AcceptRole);
    buttons->addButton(QDialogButtonBox::Cancel);
    m_acceptButton->setEnabled(false);

    auto* layout = new QVBoxLayout{this};
    layout->setContentsMargins(16, 16, 16, 12);
    layout->setSpacing(10);
    layout->addLayout(fields);
    layout->addWidget(m_results, 3);
    layout->addWidget(m_preview, 2);
    layout->addWidget(m_status);
    layout->addWidget(buttons);

    QObject::connect(m_searchButton, &QPushButton::clicked, this, &LyricsSearchDialog::search);
    QObject::connect(m_titleEdit, &QLineEdit::returnPressed, this, &LyricsSearchDialog::search);
    QObject::connect(m_artistEdit, &QLineEdit::returnPressed, this, &LyricsSearchDialog::search);
    QObject::connect(m_results, &QTreeWidget::itemSelectionChanged, this, &LyricsSearchDialog::updatePreview);
    QObject::connect(m_results, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem*, int) {
        if(m_acceptButton->isEnabled()) {
            accept();
        }
    });
    QObject::connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
}

LyricsSearchDialog::~LyricsSearchDialog()
{
    abortReplies();
}

QString LyricsSearchDialog::lyrics() const
{
    const Result* result = resultAt(m_results->currentIndex().row());
    if(result == nullptr) {
        return {};
    }

    return result->syncedLyrics.isEmpty() ? result->plainLyrics : result->syncedLyrics;
}

bool LyricsSearchDialog::isSynchronised() const
{
    const Result* result = resultAt(m_results->currentIndex().row());
    return result != nullptr && !result->syncedLyrics.isEmpty();
}

QString LyricsSearchDialog::chosenTitle() const
{
    const Result* result = resultAt(m_results->currentIndex().row());
    return result != nullptr ? result->trackName : QString{};
}

QString LyricsSearchDialog::chosenArtist() const
{
    const Result* result = resultAt(m_results->currentIndex().row());
    return result != nullptr ? result->artistName : QString{};
}

void LyricsSearchDialog::showEvent(QShowEvent* event)
{
    QDialog::showEvent(event);

    // The page opens the dialog because the track has no lyrics, so the search it would run anyway is
    // started once the window is up instead of making the user press the button first.
    if(m_entries.isEmpty() && m_lrclibReply == nullptr && m_neteaseReply == nullptr
       && !m_titleEdit->text().trimmed().isEmpty()) {
        search();
    }
}

QString LyricsSearchDialog::searchKeyword() const
{
    const QString title  = m_titleEdit->text().trimmed();
    const QString artist = m_artistEdit->text().trimmed();

    return artist.isEmpty() ? title : QStringLiteral("%1 %2").arg(title, artist);
}

bool LyricsSearchDialog::bothSearchesDone() const
{
    return m_lrclibReply == nullptr && m_neteaseReply == nullptr;
}

void LyricsSearchDialog::abortReplies()
{
    const auto drop = [this](QNetworkReply*& reply) {
        if(reply == nullptr) {
            return;
        }
        // Detached before it is dropped: the abandoned reply would otherwise report itself as finished
        // and clear the busy state the new search just set.
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
        reply = nullptr;
    };

    drop(m_lrclibReply);
    drop(m_neteaseReply);
    drop(m_lyricReply);
}

void LyricsSearchDialog::search()
{
    const QString title  = m_titleEdit->text().trimmed();
    const QString artist = m_artistEdit->text().trimmed();

    if(title.isEmpty()) {
        m_status->setText(tr("请先填写歌曲名"));
        m_titleEdit->setFocus();
        return;
    }

    abortReplies();

    m_entries.clear();
    m_lrclibResults.clear();
    m_neteaseResults.clear();
    m_results->clear();
    m_preview->clear();
    m_errorText.clear();
    m_lyricRow = -1;
    m_acceptButton->setEnabled(false);
    m_status->setText(tr("正在搜索 LRCLIB 与网易云音乐…"));
    setCursor(Qt::BusyCursor);

    QUrl lrclibUrl{QString::fromLatin1(LrclibEndpoint)};
    QUrlQuery lrclibQuery;
    lrclibQuery.addQueryItem(QStringLiteral("track_name"), title);
    if(!artist.isEmpty()) {
        lrclibQuery.addQueryItem(QStringLiteral("artist_name"), artist);
    }
    lrclibUrl.setQuery(lrclibQuery);

    QNetworkRequest lrclibRequest{lrclibUrl};
    lrclibRequest.setRawHeader("Accept", "application/json");
    lrclibRequest.setHeader(QNetworkRequest::UserAgentHeader, QString::fromLatin1(UserAgent));
    lrclibRequest.setTransferTimeout(RequestTimeoutMs);

    QUrl neteaseUrl{QString::fromLatin1(NeteaseEndpoint)};
    QUrlQuery neteaseQuery;
    neteaseQuery.addQueryItem(QStringLiteral("s"), searchKeyword());
    neteaseQuery.addQueryItem(QStringLiteral("type"), QStringLiteral("1"));
    neteaseQuery.addQueryItem(QStringLiteral("limit"), QString::number(MaxNeteaseHits));
    neteaseQuery.addQueryItem(QStringLiteral("offset"), QStringLiteral("0"));
    neteaseUrl.setQuery(neteaseQuery);

    QNetworkRequest neteaseRequest{neteaseUrl};
    neteaseRequest.setRawHeader("Accept", "application/json");
    neteaseRequest.setRawHeader("Referer", "https://music.163.com/");
    neteaseRequest.setHeader(QNetworkRequest::UserAgentHeader, QString::fromLatin1(NeteaseUserAgent));
    neteaseRequest.setTransferTimeout(RequestTimeoutMs);

    m_lrclibReply = m_network->get(lrclibRequest);
    QObject::connect(m_lrclibReply, &QNetworkReply::finished, this,
                     [this]() { handleSearchReply(qobject_cast<QNetworkReply*>(sender())); });

    m_neteaseReply = m_network->get(neteaseRequest);
    QObject::connect(m_neteaseReply, &QNetworkReply::finished, this,
                     [this]() { handleSearchReply(qobject_cast<QNetworkReply*>(sender())); });
}

void LyricsSearchDialog::handleSearchReply(QNetworkReply* reply)
{
    if(reply == nullptr) {
        return;
    }

    if(reply != m_lrclibReply && reply != m_neteaseReply) {
        reply->deleteLater();
        return;
    }

    const bool netease                      = reply == m_neteaseReply;
    const QNetworkReply::NetworkError error = reply->error();
    const QString errorString               = reply->errorString();
    const QByteArray payload                = reply->readAll();

    reply->deleteLater();
    if(netease) {
        m_neteaseReply = nullptr;
    }
    else {
        m_lrclibReply = nullptr;
    }

    if(error == QNetworkReply::OperationCanceledError) {
        return;
    }

    if(error != QNetworkReply::NoError) {
        m_errorText = (netease ? tr("网易云音乐") : tr("LRCLIB")) + tr("：%1").arg(errorString);
    }
    else if(netease) {
        parseNetease(payload);
    }
    else {
        parseLrclib(payload);
    }

    if(bothSearchesDone()) {
        unsetCursor();
        populate();
    }
}

void LyricsSearchDialog::parseLrclib(const QByteArray& payload)
{
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(payload, &parseError);
    if(parseError.error != QJsonParseError::NoError) {
        m_errorText = tr("LRCLIB 返回的数据无法解析");
        return;
    }

    if(!document.isArray()) {
        return;
    }

    const QJsonArray array = document.array();
    m_lrclibResults.reserve(array.size());

    for(const QJsonValue& value : array) {
        if(!value.isObject()) {
            continue;
        }

        const QJsonObject object = value.toObject();
        Result result;
        result.trackName    = object.value(QStringLiteral("trackName")).toString();
        result.artistName   = object.value(QStringLiteral("artistName")).toString();
        result.albumName    = object.value(QStringLiteral("albumName")).toString();
        result.syncedLyrics = object.value(QStringLiteral("syncedLyrics")).toString();
        result.plainLyrics  = object.value(QStringLiteral("plainLyrics")).toString();
        result.durationMs   = static_cast<int>(object.value(QStringLiteral("duration")).toDouble() * 1000.0);
        result.source       = Result::Source::Lrclib;

        // A purely instrumental entry has nothing to show, and an entry with neither version of the
        // lyrics cannot be saved either.
        if(object.value(QStringLiteral("instrumental")).toBool()) {
            continue;
        }
        if(result.syncedLyrics.trimmed().isEmpty() && result.plainLyrics.trimmed().isEmpty()) {
            continue;
        }

        // Most LRCLIB submissions come from Taiwanese and Hong Kong editors, so a Mandarin track often
        // arrives in traditional characters. Convert once here and the preview, the saved file and the
        // page all see the same simplified text. NetEase needs no conversion: its catalogue is written
        // in simplified characters already, and rewriting them would break words such as 乾隆.
        result.syncedLyrics = toSimplifiedChinese(result.syncedLyrics);
        result.plainLyrics  = toSimplifiedChinese(result.plainLyrics);

        m_lrclibResults.push_back(result);
    }
}

void LyricsSearchDialog::parseNetease(const QByteArray& payload)
{
    const QString searchedArtist = m_artistEdit->text().trimmed();

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(payload, &parseError);
    if(parseError.error != QJsonParseError::NoError) {
        m_errorText = tr("网易云音乐返回的数据无法解析");
        return;
    }

    const QJsonArray songs
        = document.object().value(QStringLiteral("result")).toObject().value(QStringLiteral("songs")).toArray();
    m_neteaseResults.reserve(songs.size());
    QVector<Result> candidates;
    candidates.reserve(songs.size());

    for(const QJsonValue& value : songs) {
        const QJsonObject song = value.toObject();
        Result result;
        result.sourceId     = song.value(QStringLiteral("id")).toVariant().toLongLong();
        result.trackName    = song.value(QStringLiteral("name")).toString();
        result.albumName    = song.value(QStringLiteral("album")).toObject().value(QStringLiteral("name")).toString();
        result.durationMs   = song.value(QStringLiteral("duration")).toInt();
        result.source       = Result::Source::Netease;
        result.lyricsLoaded = false;

        QStringList artists;
        const QJsonArray artistArray = song.value(QStringLiteral("artists")).toArray();
        for(const QJsonValue& artist : artistArray) {
            artists.append(artist.toObject().value(QStringLiteral("name")).toString());
        }
        result.artistName = artists.join(QStringLiteral("/"));

        if(result.sourceId <= 0 || result.trackName.isEmpty()) {
            continue;
        }
        // Karaoke and instrumental editions share the title but carry no lyrics worth saving.
        if(result.trackName.contains(QStringLiteral("伴奏")) || result.trackName.contains(QStringLiteral("纯音乐"))) {
            continue;
        }

        candidates.push_back(result);
    }

    // The search matches loosely, so the same performer's other songs come back alongside the one that
    // was asked for. Titles go first, then the artist, and each step falls back to what it was given when
    // nothing lines up with the text in the boxes.
    const QString searchedTitle = m_titleEdit->text().trimmed();
    QVector<Result> titled;
    titled.reserve(candidates.size());
    for(const Result& candidate : std::as_const(candidates)) {
        if(searchedTitle.isEmpty() || candidate.trackName.contains(searchedTitle, Qt::CaseInsensitive)) {
            titled.push_back(candidate);
        }
    }
    if(titled.isEmpty()) {
        titled = candidates;
    }

    if(!searchedArtist.isEmpty()) {
        for(const Result& candidate : std::as_const(titled)) {
            if(candidate.artistName.contains(searchedArtist, Qt::CaseInsensitive)) {
                m_neteaseResults.push_back(candidate);
            }
        }
    }
    if(m_neteaseResults.isEmpty()) {
        m_neteaseResults = titled;
    }
}

void LyricsSearchDialog::populate()
{
    m_entries = m_lrclibResults;
    m_entries += m_neteaseResults;

    if(m_entries.isEmpty()) {
        m_status->setText(m_errorText.isEmpty() ? tr("没有找到带歌词的结果，试试改一下歌曲名或歌手")
                                                : tr("搜索失败：%1").arg(m_errorText));
        updateButtons();
        return;
    }

    const QString albumLower = m_albumName.toLower();
    const auto distance      = [this](const Result& result) {
        if(m_durationMs <= 0 || result.durationMs <= 0) {
            return DurationToleranceMs * 2;
        }
        return std::abs(result.durationMs - m_durationMs);
    };

    // Best guess first: lyrics already known to be timed, then the NetEase hits whose lyrics are fetched
    // when picked (its catalogue is almost always timed), then the plain text left over. The album the
    // track says it belongs to and the runtime come next, which is how two identical titles are split.
    const auto rank = [](const Result& result) {
        if(!result.syncedLyrics.isEmpty()) {
            return 0;
        }
        return result.lyricsLoaded ? 2 : 1;
    };

    std::sort(m_entries.begin(), m_entries.end(), [&](const Result& left, const Result& right) {
        const int leftRank  = rank(left);
        const int rightRank = rank(right);
        if(leftRank != rightRank) {
            return leftRank < rightRank;
        }

        const bool leftAlbum  = !albumLower.isEmpty() && left.albumName.toLower() == albumLower;
        const bool rightAlbum = !albumLower.isEmpty() && right.albumName.toLower() == albumLower;
        if(leftAlbum != rightAlbum) {
            return leftAlbum;
        }

        return distance(left) < distance(right);
    });

    if(m_entries.size() > MaxResults) {
        m_entries.resize(MaxResults);
    }

    m_results->setUpdatesEnabled(false);
    for(const Result& result : m_entries) {
        auto* item = new QTreeWidgetItem{m_results};
        item->setText(0, result.trackName);
        item->setText(1, result.artistName);
        item->setText(2, result.albumName);
        item->setText(3, formatDuration(result.durationMs));
        item->setText(5, result.source == Result::Source::Netease ? tr("网易云") : QStringLiteral("LRCLIB"));
        item->setToolTip(0, result.trackName);
    }
    m_results->setUpdatesEnabled(true);

    for(int row = 0; row < m_entries.size(); ++row) {
        updateRow(row);
    }

    const int neteaseCount
        = static_cast<int>(std::count_if(m_entries.cbegin(), m_entries.cend(), [](const Result& result) {
              return result.source == Result::Source::Netease;
          }));
    QString status = tr("找到 %1 条结果（LRCLIB %2 条，网易云 %3 条），时间最接近当前歌曲的排在前面")
                         .arg(m_entries.size())
                         .arg(m_entries.size() - neteaseCount)
                         .arg(neteaseCount);
    if(!m_errorText.isEmpty()) {
        status += tr("。%1 没响应，只列出了另一个源的结果").arg(m_errorText);
    }
    m_status->setText(status);

    if(m_results->topLevelItemCount() > 0) {
        m_results->setCurrentItem(m_results->topLevelItem(0));
    }
    updatePreview();
}

void LyricsSearchDialog::updateRow(int row)
{
    auto* item           = m_results->topLevelItem(row);
    const Result* result = resultAt(row);
    if(item == nullptr || result == nullptr) {
        return;
    }

    if(!result->lyricsLoaded) {
        item->setText(4, tr("待获取"));
    }
    else if(!result->syncedLyrics.isEmpty()) {
        item->setText(4, tr("逐行同步"));
    }
    else if(!result->plainLyrics.isEmpty()) {
        item->setText(4, tr("纯文本"));
    }
    else {
        item->setText(4, tr("无歌词"));
    }
}

void LyricsSearchDialog::updatePreview()
{
    const int row        = m_results->currentIndex().row();
    const Result* result = resultAt(row);

    if(result == nullptr) {
        m_preview->clear();
        updateButtons();
        return;
    }

    if(!result->lyricsLoaded) {
        requestNeteaseLyrics(row);
        return;
    }

    if(result->syncedLyrics.isEmpty() && result->plainLyrics.isEmpty()) {
        m_preview->setPlainText(tr("这个源没有收录这首歌的歌词，换一条结果试试"));
    }
    else {
        m_preview->setPlainText(result->syncedLyrics.isEmpty() ? result->plainLyrics : result->syncedLyrics);
    }
    updateButtons();
}

void LyricsSearchDialog::requestNeteaseLyrics(int row)
{
    Result* result = mutableResultAt(row);
    if(result == nullptr || result->lyricsLoaded || result->source != Result::Source::Netease) {
        return;
    }

    // One fetch at a time: clicking through several NetEase rows should not leave a queue behind.
    if(m_lyricReply) {
        m_lyricReply->disconnect(this);
        m_lyricReply->abort();
        m_lyricReply->deleteLater();
        m_lyricReply = nullptr;
    }

    m_lyricRow = row;
    m_status->setText(tr("正在从网易云音乐获取「%1」的歌词…").arg(result->trackName));
    m_preview->setPlainText(tr("正在获取歌词…"));
    m_acceptButton->setEnabled(false);
    setCursor(Qt::BusyCursor);

    QUrl url{QString::fromLatin1(NeteaseLyricUrl)};
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("id"), QString::number(result->sourceId));
    query.addQueryItem(QStringLiteral("lv"), QStringLiteral("-1"));
    query.addQueryItem(QStringLiteral("kv"), QStringLiteral("-1"));
    query.addQueryItem(QStringLiteral("tv"), QStringLiteral("-1"));
    url.setQuery(query);

    QNetworkRequest request{url};
    request.setRawHeader("Accept", "application/json");
    request.setRawHeader("Referer", "https://music.163.com/");
    request.setHeader(QNetworkRequest::UserAgentHeader, QString::fromLatin1(NeteaseUserAgent));
    request.setTransferTimeout(RequestTimeoutMs);

    m_lyricReply = m_network->get(request);
    QObject::connect(m_lyricReply, &QNetworkReply::finished, this,
                     [this]() { handleLyricReply(qobject_cast<QNetworkReply*>(sender())); });
}

void LyricsSearchDialog::handleLyricReply(QNetworkReply* reply)
{
    if(reply == nullptr) {
        return;
    }

    if(reply != m_lyricReply) {
        reply->deleteLater();
        return;
    }

    const QNetworkReply::NetworkError error = reply->error();
    const QString errorString               = reply->errorString();
    const QByteArray payload                = reply->readAll();

    reply->deleteLater();
    m_lyricReply = nullptr;

    const int row = m_lyricRow;
    m_lyricRow    = -1;

    Result* result = mutableResultAt(row);
    if(result == nullptr) {
        unsetCursor();
        return;
    }

    result->lyricsLoaded = true;

    if(error == QNetworkReply::OperationCanceledError) {
        unsetCursor();
        return;
    }

    if(error != QNetworkReply::NoError) {
        m_status->setText(tr("获取歌词失败：%1").arg(errorString));
        updateRow(row);
        updateButtons();
        unsetCursor();
        return;
    }

    const QJsonDocument document = QJsonDocument::fromJson(payload);
    const QString lyrics
        = document.object().value(QStringLiteral("lrc")).toObject().value(QStringLiteral("lyric")).toString();

    if(isPlaceholder(lyrics)) {
        result->syncedLyrics.clear();
        result->plainLyrics.clear();
    }
    else if(hasTimestamps(lyrics)) {
        result->syncedLyrics = lyrics;
        result->plainLyrics.clear();
    }
    else {
        result->syncedLyrics.clear();
        result->plainLyrics = stripTimestamps(lyrics);
    }

    m_status->setText(tr("找到 %1 条结果，时间最接近当前歌曲的排在前面").arg(m_entries.size()));
    updateRow(row);

    if(m_results->currentIndex().row() == row) {
        updatePreview();
    }
    else {
        updateButtons();
    }
    unsetCursor();
}

void LyricsSearchDialog::updateButtons()
{
    const Result* result = resultAt(m_results->currentIndex().row());
    const bool usable    = result != nullptr && result->lyricsLoaded
                        && (!result->syncedLyrics.isEmpty() || !result->plainLyrics.isEmpty());
    m_acceptButton->setEnabled(usable);
}

const LyricsSearchDialog::Result* LyricsSearchDialog::resultAt(int row) const
{
    if(row < 0 || row >= m_entries.size()) {
        return nullptr;
    }

    return &m_entries.at(row);
}

LyricsSearchDialog::Result* LyricsSearchDialog::mutableResultAt(int row)
{
    if(row < 0 || row >= m_entries.size()) {
        return nullptr;
    }

    return &m_entries[row];
}
} // namespace Fooyin::NowPlaying
