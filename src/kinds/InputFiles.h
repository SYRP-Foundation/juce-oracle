// SPDX-License-Identifier: AGPL-3.0-only
// Files that a scenario keeps beside itself, under "inputs/".
#pragma once

#include "Fields.h"

namespace oracle
{
/** The file step["file"] names: "inputs/<name>" with an optional extension, beside the scenario. */
inline juce::File findInput (const juce::var& step, const juce::File& scenarioDirectory)
{
    const auto name = fields::asString (step["file"], "file");
    const auto leaf = name.fromFirstOccurrenceOf ("inputs/", false, false);
    if (! name.startsWith ("inputs/") || leaf.isEmpty() || leaf.startsWithChar ('.') || leaf.contains ("..")
        || ! leaf.containsOnly ("abcdefghijklmnopqrstuvwxyz0123456789_."))
        throw ScenarioError ("file must look like inputs/<name>.<extension>");

    const auto file = scenarioDirectory.getChildFile (name);
    if (! file.existsAsFile())
        throw ScenarioError ("cannot read " + name);
    return file;
}

inline juce::MemoryBlock loadInput (const juce::File& file)
{
    juce::MemoryBlock bytes;
    if (! file.loadFileAsData (bytes))
        throw ScenarioError ("cannot read " + file.getFileName());
    return bytes;
}
} // namespace oracle
