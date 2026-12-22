// SPDX-License-Identifier: AGPL-3.0-only
// What the audio-format kinds share: writing a stream with a JUCE format and recording what a reader reports.
#pragma once

#include "Fields.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <memory>
#include <vector>

namespace oracle
{
using Channels = std::vector<std::vector<float>>;

/** Opens the bytes with the format; null when JUCE makes no reader. */
std::unique_ptr<juce::AudioFormatReader> openReader (juce::AudioFormat& format, const juce::MemoryBlock& bytes);

/** Reads frames [start, start + frames) and returns { "ok", "samples_f32" }: one array of numbers per
    channel. A sample JUCE left untouched in the destination buffer is null, and non-finite samples are
    the strings "nan", "inf" and "-inf". Ranges above a size limit are not read: "samples_f32" is then
    null and "omitted" says why. */
juce::var readSamples (juce::AudioFormatReader& reader, juce::int64 start, juce::int64 frames);

/** Everything a reader reports, in a fixed order: "opened", then (if a reader was made) "sample_rate",
    "num_channels", "channel_layout", "bits_per_sample", "uses_floating_point_data",
    "length_in_samples" and "metadata_values" (keys sorted; past 1000 pairs, "metadata_pairs_omitted" counts the rest). */
juce::var describeReader (juce::AudioFormatReader* reader);

/** describeReader plus "read_ok" and "samples_f32" for the whole file. */
juce::var describeWholeFile (juce::AudioFormatReader* reader);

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
