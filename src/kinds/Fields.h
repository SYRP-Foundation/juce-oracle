// SPDX-License-Identifier: AGPL-3.0-only
// Strict readers for scenario fields: a missing or mistyped field is a ScenarioError, never a default.
#pragma once

#include "Json.h"

#include <juce_core/juce_core.h>

#include <cmath>
#include <limits>
#include <stdexcept>

namespace oracle
{
/** The scenario cannot be run as written. Kinds turn it into Outcome::error. */
struct ScenarioError : std::runtime_error
{
    explicit ScenarioError (const juce::String& message) : std::runtime_error (message.toStdString()) {}
    juce::String message() const { return juce::String::fromUTF8 (what()); }
};

namespace fields
{
inline juce::String asString (const juce::var& v, const juce::String& what)
{
    if (! v.isString())
        throw ScenarioError (what + " must be a string");
    return v.toString();
}

inline juce::int64 asInteger (const juce::var& v, const juce::String& what, juce::int64 lowest, juce::int64 highest)
{
    if (! (v.isInt() || v.isInt64()))
        throw ScenarioError (what + " must be an integer");
    const auto n = static_cast<juce::int64> (v);
    if (n < lowest || n > highest)
        throw ScenarioError (what + ": " + juce::String (n) + " is outside " + juce::String (lowest) + ".." + juce::String (highest));
    return n;
}

inline int asInt (const juce::var& v, const juce::String& what, int lowest = std::numeric_limits<int>::min())
{
    return (int) asInteger (v, what, lowest, std::numeric_limits<int>::max());
}

inline double asNumber (const juce::var& v, const juce::String& what)
{
    if (! (v.isInt() || v.isInt64() || v.isDouble()))
        throw ScenarioError (what + " must be a number");
    return static_cast<double> (v);
}

inline bool asBool (const juce::var& v, const juce::String& what)
{
    if (! v.isBool())
        throw ScenarioError (what + " must be true or false");
    return static_cast<bool> (v);
}

inline juce::Array<juce::var> asArray (const juce::var& v, const juce::String& what)
{
    if (auto* a = v.getArray())
        return *a;
    throw ScenarioError (what + " must be an array");
}

inline juce::NamedValueSet asObject (const juce::var& v, const juce::String& what)
{
    if (auto* o = v.getDynamicObject())
        return o->getProperties();
    throw ScenarioError (what + " must be an object");
}

/** Bytes written as pairs of hex digits, first byte first. */
inline juce::MemoryBlock asHexBytes (const juce::var& v, const juce::String& what)
{
    const auto text = asString (v, what);
    if (text.length() % 2 != 0 || ! text.containsOnly ("0123456789abcdefABCDEF"))
        throw ScenarioError (what + " must be pairs of hex digits");
    juce::MemoryBlock bytes;
    bytes.loadFromHexString (text);
    return bytes;
}
} // namespace fields

/** A number for the output; JSON has no nan or infinity, so those are the strings "nan", "inf" and "-inf". */
inline juce::var numberOrName (float n)
{
    if (std::isnan (n))
        return "nan";
    if (std::isinf (n))
        return n > 0 ? "inf" : "-inf";
    return (double) n;
}

inline juce::String toHex (const juce::MemoryBlock& bytes)
{
    return juce::String::toHexString (bytes.getData(), (int) bytes.getSize(), 0);
}
} // namespace oracle
