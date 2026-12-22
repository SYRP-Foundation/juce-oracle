// SPDX-License-Identifier: AGPL-3.0-only
#include "Json.h"

#include <charconv>
#include <cmath>
#include <string>

namespace oracle
{
namespace
{
void appendIndent (std::string& out, int depth)
{
    out.append ((size_t) depth * 2, ' ');
}

void appendString (std::string& out, const juce::String& s)
{
    out += '"';
    for (auto p = s.getCharPointer(); ! p.isEmpty();)
    {
        const auto c = p.getAndAdvance();
        switch (c)
        {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            default:
                if (c < 0x20)
                    out += ("\\u" + juce::String::toHexString ((int) c).paddedLeft ('0', 4)).toStdString();
                else
                    out += juce::String::charToString (c).toStdString();
        }
    }
    out += '"';
}

void appendDouble (std::string& out, double d)
{
    if (! std::isfinite (d))
    {
        out += "null";
        return;
    }

    char buffer[64] {};
    const auto r = std::to_chars (buffer, buffer + sizeof (buffer) - 1, d);
    std::string text (buffer, (size_t) (r.ptr - buffer));

    if (text.find_first_of (".eE") == std::string::npos)
        text += ".0";

    out += text;
}

bool isNumberList (const juce::Array<juce::var>& array)
{
    for (const auto& v : array)
        if (! (v.isVoid() || v.isInt() || v.isInt64() || v.isDouble()))
            return false;
    return true;
}

void appendValue (std::string& out, const juce::var& v, int depth, JsonLayout layout)
{
    if (v.isVoid() || v.isUndefined())
        out += "null";
    else if (v.isBool())
        out += (static_cast<bool> (v) ? "true" : "false");
    else if (v.isInt() || v.isInt64())
        out += std::to_string (static_cast<juce::int64> (v));
    else if (v.isDouble())
        appendDouble (out, static_cast<double> (v));
    else if (v.isString())
        appendString (out, v.toString());
    else if (auto* array = v.getArray())
    {
        if (array->isEmpty())
        {
            out += "[]";
            return;
        }

        if (layout == JsonLayout::numbersOnOneLine && isNumberList (*array))
        {
            out += "[";
            for (int i = 0; i < array->size(); ++i)
            {
                if (i > 0)
                    out += ", ";
                appendValue (out, array->getReference (i), depth, layout);
            }
            out += "]";
            return;
        }

        out += "[\n";
        for (int i = 0; i < array->size(); ++i)
        {
            appendIndent (out, depth + 1);
            appendValue (out, array->getReference (i), depth + 1, layout);
            out += (i + 1 < array->size() ? ",\n" : "\n");
        }
        appendIndent (out, depth);
        out += "]";
    }
    else if (auto* object = v.getDynamicObject())
    {
        const auto& props = object->getProperties();
        if (props.isEmpty())
        {
            out += "{}";
            return;
        }

        out += "{\n";
        for (int i = 0; i < props.size(); ++i)
        {
            appendIndent (out, depth + 1);
            appendString (out, props.getName (i).toString());
            out += ": ";
            appendValue (out, props.getValueAt (i), depth + 1, layout);
            out += (i + 1 < props.size() ? ",\n" : "\n");
        }
        appendIndent (out, depth);
        out += "}";
    }
    else
    {
        // Binary blobs, methods and other var kinds never appear in oracle outputs.
        out += "null";
    }
}
} // namespace

std::string toCanonicalJson (const juce::var& value, JsonLayout layout)
{
    std::string out;
    appendValue (out, value, 0, layout);
    out += "\n";
    return out;
}

juce::Result readJsonFile (const juce::File& file, juce::var& result)
{
    if (! file.existsAsFile())
        return juce::Result::fail ("no such file: " + file.getFullPathName());

    const auto parsed = juce::JSON::parse (file.loadFileAsString(), result);
    if (parsed.failed())
        return juce::Result::fail (file.getFileName() + ": invalid JSON: " + parsed.getErrorMessage());

    return juce::Result::ok();
}

juce::var makeObject()
{
    return juce::var (new juce::DynamicObject());
}

void set (juce::var& object, const juce::String& key, const juce::var& value)
{
    if (auto* o = object.getDynamicObject())
        o->setProperty (juce::Identifier (key), value);
}

bool has (const juce::var& object, const juce::String& key)
{
    if (auto* o = object.getDynamicObject())
        return o->hasProperty (juce::Identifier (key));

    return false;
}
} // namespace oracle
