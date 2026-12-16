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

#include "lyricsparser.h"

#include <core/track.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QStringConverter>
#include <QStringList>

#include <algorithm>

namespace Fooyin::NowPlaying {
namespace {
const QStringList& lyricTags()
{
    static const QStringList tags{
        QStringLiteral("LYRICS"),
        QStringLiteral("SYNCEDLYRICS"),
        QStringLiteral("UNSYNCEDLYRICS"),
        QStringLiteral("UNSYNCED LYRICS"),
    };
    return tags;
}

QString decode(const QByteArray& data)
{
    QStringDecoder utf8{QStringDecoder::Utf8};
    const QString text = utf8.decode(data);

    if(utf8.hasError()) {
        return QString::fromLocal8Bit(data);
    }

    return text;
}

bool looksLikeCreditLine(const QString& text)
{
    // "词：某某" / "编曲：某某" style headings are credits, never lyrics, even when a sloppy
    // exporter timestamps them at the zero mark.
    static const QRegularExpression creditRe{
        QStringLiteral("^(作词|作曲|编曲|词|曲|演唱|歌手|专辑|出品|制作人|制作|监制|混音|录音|和声|"
                       "吉他|贝斯|鼓|键盘|统筹|企划|发行|宣传|母带)\\s*[:：]")};
    return creditRe.match(text).hasMatch();
}

uint64_t stampToMs(uint minutes, uint seconds, const QString& fraction)
{
    uint64_t ms = (static_cast<uint64_t>(minutes) * 60U + static_cast<uint64_t>(seconds)) * 1000U;

    if(!fraction.isEmpty()) {
        const uint64_t value = fraction.toUInt();
        if(fraction.size() == 1) {
            ms += value * 100U;
        }
        else if(fraction.size() == 2) {
            ms += value * 10U;
        }
        else {
            ms += value;
        }
    }

    return ms;
}

QStringList lyricFileCandidates(const Track& track)
{
    QStringList names;
    const QFileInfo info{track.filepath()};

    const QString base = info.completeBaseName();
    const QString artist = track.artist();
    const QString title = track.title();

    if(!base.isEmpty()) {
        names << base;
    }
    if(!title.isEmpty()) {
        names << title;
    }
    if(!artist.isEmpty() && !title.isEmpty()) {
        names << QStringLiteral("%1 - %2").arg(artist, title);
        names << QStringLiteral("%1-%2").arg(artist, title);
    }

    return names;
}

QString readLocalLyrics(const Track& track)
{
    const QFileInfo info{track.filepath()};
    if(!info.exists()) {
        return {};
    }

    const QStringList wanted = lyricFileCandidates(track);
    if(wanted.isEmpty()) {
        return {};
    }

    // The file's own folder first, then a Lyrics folder beside it, then one above it: rippers put
    // lyrics in either place, and a lyric pack often keeps them out of the audio folder entirely.
    const QDir dir{info.absolutePath()};
    const QStringList searchDirs{
        dir.absolutePath(),
        dir.absoluteFilePath(QStringLiteral("Lyrics")),
        dir.absoluteFilePath(QStringLiteral("lyrics")),
        QDir{dir.absolutePath() + QStringLiteral("/..")}.absoluteFilePath(QStringLiteral("Lyrics")),
        QDir{dir.absolutePath() + QStringLiteral("/..")}.absoluteFilePath(QStringLiteral("lyrics")),
    };

    QStringList lowerWanted;
    lowerWanted.reserve(wanted.size());
    for(const QString& name : wanted) {
        lowerWanted.push_back(name.toLower());
    }

    for(const QString& searchDir : searchDirs) {
        const QDir candidateDir{searchDir};
        if(!candidateDir.exists()) {
            continue;
        }

        const QStringList entries
            = candidateDir.entryList({QStringLiteral("*.lrc"), QStringLiteral("*.LRC")}, QDir::Files | QDir::Readable);
        const QSet<QString> lowerWantedSet{lowerWanted.cbegin(), lowerWanted.cend()};

        for(const QString& entry : entries) {
            const QFileInfo candidate{candidateDir.filePath(entry)};
            if(!lowerWantedSet.contains(candidate.completeBaseName().toLower())) {
                continue;
            }

            QFile file{candidate.absoluteFilePath()};
            if(!file.open(QIODevice::ReadOnly)) {
                continue;
            }

            const QString lyrics = decode(file.readAll());
            if(!lyrics.trimmed().isEmpty()) {
                return lyrics;
            }
        }
    }

    return {};
}

/*! Pulls "<mm:ss.xx>" style word markers out of a line and returns them with their text. */
QVector<LyricWord> extractInlineWords(QString& text, uint64_t lineTime)
{
    static const QRegularExpression wordRe{
        QStringLiteral("<(\\d{1,3}):(\\d{1,2})(?:[.:](\\d{1,3}))?>")};

    QVector<LyricWord> words;
    auto matches = wordRe.globalMatch(text);
    if(!matches.hasNext()) {
        return words;
    }

    QString stripped;
    stripped.reserve(text.size());

    qsizetype lastEnd{0};
    uint64_t pendingTime{lineTime};

    while(matches.hasNext()) {
        const auto match = matches.next();

        const QString chunk = text.mid(lastEnd, match.capturedStart() - lastEnd);
        if(!chunk.isEmpty()) {
            // Text before the first marker has no timing of its own, so it rides along with the word
            // that follows it instead of dropping out of the line.
            words.push_back({pendingTime, chunk});
        }
        stripped += chunk;

        pendingTime = stampToMs(match.captured(1).toUInt(), match.captured(2).toUInt(), match.captured(3));
        lastEnd     = match.capturedEnd();
    }

    const QString tail = text.mid(lastEnd);
    if(!tail.isEmpty()) {
        words.push_back({pendingTime, tail});
    }
    stripped += tail;

    text = stripped;

    return words;
}

/*! Parses QRC/KRC style segments: "[start,duration]" then "word(offset,dur)" or "word<offset,dur>". */
bool extractSegmentWords(QString& body, uint64_t lineStart, QVector<LyricWord>& words)
{
    static const QRegularExpression segmentRe{
        QStringLiteral("([^<(]*)(?:[<(](\\d{1,9}),(\\d{1,9})[>)])")};

    auto matches = segmentRe.globalMatch(body);
    if(!matches.hasNext()) {
        return false;
    }

    QString stripped;
    stripped.reserve(body.size());

    qsizetype lastEnd{0};

    while(matches.hasNext()) {
        const auto match = matches.next();

        const QString segment = match.captured(1);
        const uint64_t offset = match.captured(2).toULongLong();

        if(!segment.isEmpty()) {
            words.push_back({lineStart + offset, segment});
        }
        stripped += segment;
        lastEnd = match.capturedEnd();
    }

    stripped += body.mid(lastEnd);
    body = stripped.trimmed();

    return !words.isEmpty();
}
} // namespace

QString readLyrics(const Track& track)
{
    if(!track.isValid()) {
        return {};
    }

    for(const QString& tag : lyricTags()) {
        const QStringList values = track.extraTag(tag);
        for(const QString& value : values) {
            if(!value.trimmed().isEmpty()) {
                return value;
            }
        }
    }

    return readLocalLyrics(track);
}

QVector<LyricLine> parseLyrics(const QString& content)
{
    static const QRegularExpression timeRe{QStringLiteral("\\[(\\d{1,3}):(\\d{1,2})(?:[.:](\\d{1,3}))?\\]")};
    static const QRegularExpression offsetRe{QStringLiteral("\\[offset:\\s*([+-]?\\d+)\\]"),
                                             QRegularExpression::CaseInsensitiveOption};
    static const QRegularExpression segmentHeaderRe{QStringLiteral("^\\[(\\d{1,9}),(\\d{1,9})\\]")};

    QVector<LyricLine> lines;
    QVector<LyricLine> untimedLines;
    qint64 offset{0};

    const QStringList rawLines = content.split(QLatin1Char('\n'));

    for(QString line : rawLines) {
        line = line.trimmed();
        if(line.isEmpty()) {
            continue;
        }

        const auto offsetMatch = offsetRe.match(line);
        if(offsetMatch.hasMatch()) {
            bool ok{false};
            const qint64 value = offsetMatch.captured(1).toLongLong(&ok);
            if(ok) {
                offset = value;
            }
            continue;
        }

        // QRC/KRC: the whole line is timed by a "[start,duration]" header and each segment carries
        // its own offset, so this branch must run before the LRC timestamp scan.
        const auto segmentMatch = segmentHeaderRe.match(line);
        if(segmentMatch.hasMatch()) {
            const qint64 startRaw = segmentMatch.captured(1).toLongLong();
            const qint64 shifted  = startRaw + offset;
            const uint64_t start  = shifted > 0 ? static_cast<uint64_t>(shifted) : 0U;
            QString body          = line.mid(segmentMatch.capturedEnd()).trimmed();

            if(body.isEmpty()) {
                continue;
            }

            QVector<LyricWord> words;
            extractSegmentWords(body, start, words);

            // A line whose segments all turned into words leaves nothing to print, and a header with
            // neither segments nor text is an empty line of the source file.
            if(body.trimmed().isEmpty() && words.isEmpty()) {
                continue;
            }

            if(looksLikeCreditLine(body)) {
                continue;
            }

            LyricLine parsed;
            parsed.time = start;
            parsed.text = body;
            parsed.words = words;
            lines.push_back(parsed);
            continue;
        }

        QVector<uint64_t> stamps;

        auto it = timeRe.globalMatch(line);
        while(it.hasNext()) {
            const auto match = it.next();
            stamps.push_back(stampToMs(match.captured(1).toUInt(), match.captured(2).toUInt(), match.captured(3)));
        }

        QString text{line};
        text.remove(timeRe);
        text = text.trimmed();

        if(stamps.empty()) {
            // Heading lines such as "词：某某" carry no timestamp. Keep them only for a file that is
            // not synchronised at all, otherwise they would scroll past as if they were lyrics.
            if(!text.isEmpty() && text.at(0) != QLatin1Char('[')) {
                untimedLines.push_back({0, text, {}, {}});
            }
            continue;
        }

        const uint64_t firstStamp = *std::min_element(stamps.begin(), stamps.end());
        QVector<LyricWord> words = extractInlineWords(text, firstStamp);

        if(text.isEmpty()) {
            continue;
        }

        if(looksLikeCreditLine(text)) {
            continue;
        }

        // A very first entry shaped like "song title - artist" is the file heading, not a lyric.
        if(firstStamp == 0U && text.contains(QStringLiteral(" - ")) && text.size() <= 40) {
            continue;
        }

        for(const uint64_t stamp : stamps) {
            const qint64 shifted = static_cast<qint64>(stamp) + offset;

            LyricLine parsed;
            parsed.time  = shifted > 0 ? static_cast<uint64_t>(shifted) : 0U;
            parsed.text  = text;
            parsed.words = words;
            lines.push_back(parsed);
        }
    }

    if(!isSynchronised(lines)) {
        return untimedLines;
    }

    std::stable_sort(lines.begin(), lines.end(),
                     [](const LyricLine& lhs, const LyricLine& rhs) { return lhs.time < rhs.time; });

    // A second line sharing a line's timestamp is a translation of it, not the next lyric: bilingual
    // exports repeat the stamp rather than marking the translation.
    QVector<LyricLine> merged;
    merged.reserve(lines.size());

    for(const LyricLine& line : std::as_const(lines)) {
        if(!merged.isEmpty() && merged.back().time == line.time) {
            LyricLine& previous = merged.back();
            if(previous.translation.isEmpty() && previous.text != line.text) {
                previous.translation = line.text;
            }
            else if(previous.translation != line.text && line.text != previous.text) {
                previous.translation += QLatin1Char(' ') + line.text;
            }
            continue;
        }

        merged.push_back(line);
    }

    return merged;
}

bool isSynchronised(const QVector<LyricLine>& lines)
{
    for(const LyricLine& line : lines) {
        if(line.time > 0) {
            return true;
        }
    }
    return false;
}
} // namespace Fooyin::NowPlaying
