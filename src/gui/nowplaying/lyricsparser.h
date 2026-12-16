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

#include <QString>
#include <QVector>

namespace Fooyin {
class Track;

namespace NowPlaying {
/*! One timed word inside a line, used by enhanced LRC/QRC-style lyrics to highlight as it is sung. */
struct LyricWord
{
    uint64_t time{0};
    QString text;
};

struct LyricLine
{
    uint64_t time{0};
    QString text;
    /*! Translation of @p text, shown under it in a smaller line. Empty when the source has none. */
    QString translation;
    /*! Word-by-word timings, empty when the source only carries line timings. */
    QVector<LyricWord> words;
};

/*!
 * Returns the lyrics for @p track.
 *
 * Embedded lyrics are preferred, followed by a .lrc file sitting next to the track, in a
 * sibling Lyrics folder, either named after the file or as "artist - title".
 * An empty string is returned when no source has anything usable.
 */
QString readLyrics(const Track& track);

/*!
 * Parses lyric content into timed lines.
 *
 * Supported sources: standard LRC, LRC with inline word timings (<mm:ss.xx>), QRC lines
 * ("[start,duration]" with "word(offset,duration)" segments) and the plain (unencrypted)
 * KRC layout using "word<offset,duration>" segments. A line that repeats another line's
 * timestamp is treated as its translation.
 */
QVector<LyricLine> parseLyrics(const QString& content);

/*! Returns @c true when @p lines carry timing information. */
bool isSynchronised(const QVector<LyricLine>& lines);
} // namespace NowPlaying
} // namespace Fooyin
