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
struct LyricLine
{
    uint64_t time{0};
    QString text;
};

/*!
 * Returns the lyrics for @p track.
 *
 * Embedded lyrics are preferred, followed by a .lrc file sitting next to the track.
 * An empty string is returned when neither source has anything usable.
 */
QString readLyrics(const Track& track);

/*!
 * Parses LRC content into timed lines.
 *
 * A line may carry several timestamps. Plain (untimed) text is kept as a single block of
 * lines with a time of zero, which callers can detect with @fn isSynchronised.
 */
QVector<LyricLine> parseLyrics(const QString& content);

/*! Returns @c true when @p lines carry timing information. */
bool isSynchronised(const QVector<LyricLine>& lines);
} // namespace NowPlaying
} // namespace Fooyin