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
#include <QStringConverter>
#include <QStringList>

#include <algorithm>

namespace Fooyin::NowPlaying {
namespace {
const QStringList& lyricTags()
{
    static const QStringList tags{
        QStringLiteral("LYRICS"),        QStringLiteral("SYNCEDLYRICS"),
        QStringLiteral("UNSYNCEDLYRICS"), QStringLiteral("UNSYNCED LYRICS"),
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

QString readLocalLyrics(const Track& track)
{
    const QFileInfo info{track.filepath()};
    if(!info.exists()) {
        return {};
    }

    const QDir dir{info.absolutePath()};
    const QString baseName{info.completeBaseName()};

    const QStringList entries
        = dir.entryList({QStringLiteral("*.lrc")}, QDir::Files | QDir::Readable, QDir::Name);

    for(const QString& entry : entries) {
        const QFileInfo candidate{dir.filePath(entry)};
        if(candidate.completeBaseName().compare(baseName, Qt::CaseInsensitive) != 0) {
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

    return {};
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
    static const QRegularExpression timeRe{
        QStringLiteral("\\[(\\d{1,3}):(\\d{1,2})(?:[.:](\\d{1,3}))?\\]")};
    static const QRegularExpression offsetRe{QStringLiteral("\\[offset:\\s*([+-]?\\d+)\\s*\\]"),
                                             QRegularExpression::CaseInsensitiveOption};

    QVector<LyricLine> lines;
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

        QVector<uint64_t> stamps;

        auto it = timeRe.globalMatch(line);
        while(it.hasNext()) {
            const auto match = it.next();

            const uint64_t minutes = match.captured(1).toUInt();
            const uint64_t seconds = match.captured(2).toUInt();
            const QString fraction = match.captured(3);

            uint64_t ms = (minutes * 60U + seconds) * 1000U;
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

            stamps.push_back(ms);
        }

        QString text{line};
        text.remove(timeRe);
        text = text.trimmed();

        if(stamps.empty()) {
            // Metadata tags such as [ar:…] are dropped, everything else is treated as plain lyrics.
            if(!text.isEmpty() && text.at(0) != QLatin1Char('[')) {
                lines.push_back({0, text});
            }
            continue;
        }

        if(text.isEmpty()) {
            continue;
        }

        for(const uint64_t stamp : stamps) {
            const qint64 shifted = static_cast<qint64>(stamp) + offset;
            lines.push_back({shifted > 0 ? static_cast<uint64_t>(shifted) : 0U, text});
        }
    }

    if(isSynchronised(lines)) {
        std::stable_sort(lines.begin(), lines.end(),
                         [](const LyricLine& lhs, const LyricLine& rhs) { return lhs.time < rhs.time; });
    }

    return lines;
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