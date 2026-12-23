// SPDX-License-Identifier: AGPL-3.0-only
// Images made by the harness, and colours and pixels as text.
#pragma once

#include "Fields.h"

#include <juce_graphics/juce_graphics.h>

namespace oracle
{
constexpr int maxSide = 1024;

inline juce::Colour asColour (const juce::var& v, const juce::String& what)
{
    const auto text = fields::asString (v, what);
    if (text.length() != 8 || ! text.containsOnly ("0123456789abcdef"))
        throw ScenarioError (what + " must be 8 lowercase hex digits (ARGB)");
    return juce::Colour ((juce::uint32) text.getHexValue64());
}

/** Images made here are software images on every platform, so that JUCE's own code does the drawing. */
inline juce::Image makeImage (int width, int height)
{
    return { juce::Image::ARGB, width, height, true, juce::SoftwareImageType() };
}

/** One string per row from the top: argbOf (x, y) of each pixel as 8 hex digits, separated by spaces. */
template <typename ArgbOf>
juce::var pixelRows (const juce::Image& image, ArgbOf&& argbOf)
{
    juce::Array<juce::var> rows;
    for (int y = 0; y < image.getHeight(); ++y)
    {
        juce::StringArray row;
        for (int x = 0; x < image.getWidth(); ++x)
            row.add (juce::String::toHexString ((int) argbOf (x, y)).paddedLeft ('0', 8));
        rows.add (row.joinIntoString (" "));
    }
    return rows;
}
} // namespace oracle
