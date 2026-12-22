// SPDX-License-Identifier: AGPL-3.0-only
// What the audio-format kinds share: writing a stream with a JUCE format and recording what a reader reports.
#pragma once

#include "Fields.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <functional>
#include <memory>
#include <vector>

namespace oracle
{
using Channels = std::vector<std::vector<float>>;

/** The bytes opened with the format twice, while uninitialised memory held two different patterns: JUCE can
    report values it never read from the file, and those differ between the two. */
struct OpenedFile
{
    OpenedFile (juce::AudioFormat& format, const juce::MemoryBlock& bytes);

    /** The same for a reader made in some other way; open is called twice. */
    explicit OpenedFile (const std::function<std::unique_ptr<juce::AudioFormatReader>()>& open);

    /** False when JUCE makes no reader. */
    bool isOpen() const { return readers[0] != nullptr && readers[1] != nullptr; }

    std::unique_ptr<juce::AudioFormatReader> readers[2];
};

/** Reads frames [start, start + frames) of an open file and returns { "ok", "samples_f32" }: one array of
    numbers per channel. A sample that depends on what memory held before the read (JUCE left it untouched, or
    made it from uninitialised memory) is null, and "undetermined_samples" counts those, when there are any.
    Non-finite samples are the strings "nan", "inf" and "-inf". Ranges above a size limit are not read:
    "samples_f32" is then null and "omitted" says why. */
juce::var readSamples (const OpenedFile& file, juce::int64 start, juce::int64 frames);

/** Everything a reader reports, in a fixed order: "opened", then (if a reader was made) "sample_rate",
    "num_channels", "channel_layout", "bits_per_sample", "uses_floating_point_data",
    "length_in_samples" and "metadata_values" (keys sorted; past 1000 pairs, "metadata_pairs_omitted" counts the rest).
    A field that depends on uninitialised memory is null and named in "undetermined_fields". */
juce::var describeReader (const OpenedFile& file);

/** describeReader plus "read_ok" and "samples_f32" for the whole file. */
juce::var describeWholeFile (const OpenedFile& file);

/** Reads each [start, frames] of ranges and returns one { "start", "frames", "read_ok", "samples_f32" } for each. */
juce::Array<juce::var> readRanges (const OpenedFile& file, const juce::var& ranges);

/** Runs a "read" step: opens step["file"] ("inputs/<name><extension>", beside the scenario) and records what
    the reader reports and the samples of each [start, frames] in step["ranges"]. */
juce::var readFileBeside (juce::AudioFormat& format, const juce::String& extension, const juce::var& step,
                          const juce::File& scenarioDirectory);

struct Written
{
    bool writerCreated = false;
    bool writeOk = false;
    juce::MemoryBlock bytes;
};

/** Writes the channels in one call. writerCreated is false when the format refuses the options. */
Written writeChannels (juce::AudioFormat& format, const juce::AudioFormatWriterOptions& options, const Channels& channels);

/** Reads a scenario's array of equally long sample arrays; at least one channel. */
Channels asChannels (const juce::var& v, const juce::String& what);
} // namespace oracle
