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

namespace Fooyin::NowPlaying {
/*!
 * Rewrites traditional Chinese into simplified characters.
 *
 * Online lyrics are mostly submitted by Taiwanese and Hong Kong editors, so a Mandarin track often
 * comes back in traditional characters. The mapping is phrase first, character second, using the
 * OpenCC tables, which keeps ambiguous readings such as 乾/幹 and 著/着 correct.
 */
QString toSimplifiedChinese(const QString& text);
} // namespace Fooyin::NowPlaying
