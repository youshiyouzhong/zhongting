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

#include <QApplication>
#include <QColor>
#include <QPalette>
#include <QtGlobal>

#include <algorithm>

namespace Fooyin::NowPlaying {

/*! Returns @p colour with @p alpha substituted, leaving the rgb channels alone. */
inline QColor withAlpha(QColor colour, int alpha)
{
    colour.setAlpha(alpha);
    return colour;
}

/*! Rec. 601 luminance, used only to decide whether a surface reads as light or dark. */
inline int luminance(const QColor& colour)
{
    return ((colour.red() * 299) + (colour.green() * 587) + (colour.blue() * 114)) / 1000;
}

/*!
 * A rung of the artwork's own colour ladder: the hue of @p accent kept, but saturation and value set
 * outright instead of clamped. The page, the drawer and the pressing each take a different rung, so the
 * three surfaces read as one family with a direction rather than as three copies of the same swatch.
 */
inline QColor accentShade(const QColor& accent, qreal saturation, qreal value)
{
    float hue{0.0F};
    float accentSaturation{0.0F};
    float accentValue{0.0F};
    accent.getHsvF(&hue, &accentSaturation, &accentValue);

    // A neutral accent carries no hue worth spreading over the page, so the ladder collapses to grey.
    if((hue < 0.0F) || (accentSaturation < 0.06F)) {
        QColor grey;
        grey.setHsvF(0.0, 0.0, value);
        return grey;
    }

    QColor shade;
    shade.setHsvF(static_cast<qreal>(hue), saturation, value);
    return shade;
}

/*!
 * A pale wash of @p accent: same hue, saturation capped at @p maxSaturation and the value held near
 * paper. Under a light theme the backdrop and the pressing are tinted from the artwork instead of
 * carrying its full strength, which is what keeps a white layout from looking like a grey one.
 */
inline QColor pastelWash(const QColor& accent, qreal maxSaturation, qreal value)
{
    float hue{0.0F};
    float saturation{0.0F};
    float brightness{0.0F};
    accent.getHsvF(&hue, &saturation, &brightness);

    if(hue < 0.0F) {
        hue        = 0.0F;
        saturation = 0.0F;
    }

    QColor wash;
    wash.setHsvF(static_cast<qreal>(hue), static_cast<qreal>(std::min(saturation, static_cast<float>(maxSaturation))),
                 value);
    return wash;
}

/*!
 * Colours of the now playing surface, resolved from the application palette.
 *
 * The page paints its own backdrop, so a plain stylesheet cascade would leave it looking the same
 * under every theme. Everything that has to follow the theme is taken from the palette here, and the
 * chassis is derived from the same tone: darker under a light page, a touch lighter under a dark one,
 * so the deck keeps separating from the surface behind it while staying in the theme's family.
 */
struct PageColours
{
    QColor window;   // page base, the theme surface
    QColor text;     // primary text and glyphs
    QColor muted;    // secondary text
    QColor faint;    // tertiary text
    QColor accent;   // interactive accent, from the theme highlight
    QColor onAccent; // glyph drawn on the accent
    QColor deck;     // turntable chassis
    QColor panel;    // glass panel inlaid into the chassis
    QColor onDeck;   // tonearm, kept the inverse of the chassis

    [[nodiscard]] bool lightPage() const
    {
        return luminance(window) > 140;
    }
};

inline PageColours pageColours()
{
    const QPalette palette = QApplication::palette();

    PageColours colours;
    colours.window   = palette.color(QPalette::Window);
    colours.text     = palette.color(QPalette::WindowText);
    colours.accent   = palette.color(QPalette::Highlight);
    colours.onAccent = palette.color(QPalette::HighlightedText);

    // A theme that leaves text and surface on the same tone has no readable foreground, so settle on
    // plain black or white instead of drawing a ghost.
    if(qAbs(luminance(colours.text) - luminance(colours.window)) < 40) {
        colours.text = colours.window.lightness() > 128 ? QColor{0, 0, 0} : QColor{255, 255, 255};
    }

    colours.muted = withAlpha(colours.text, 178);
    colours.faint = withAlpha(colours.text, 148);

    // Under a light page the body is a white machine: the deck is lifted to paper white and the inlay
    // only a shade below it, which is what the light layout is built from. Under a dark page the body
    // is lifted away from the backdrop instead, and the glass inlay stays clearly below the deck.
    if(colours.window.lightness() < 110) {
        colours.deck  = colours.window.lighter(155);
        colours.panel = colours.deck.darker(120);
    }
    else {
        colours.deck  = colours.window.lighter(118);
        colours.panel = colours.deck;
    }

    // The arm stays the inverse of the chassis but never a washed out mid tone: a light alloy beam on
    // a dark body, a silver alloy beam once the body itself turns white.
    colours.onDeck = colours.deck.lightness() < 175 ? QColor{214, 216, 224} : QColor{150, 154, 166};

    return colours;
}
} // namespace Fooyin::NowPlaying
