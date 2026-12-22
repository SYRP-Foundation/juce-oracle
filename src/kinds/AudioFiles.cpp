// SPDX-License-Identifier: AGPL-3.0-only
#include "AudioFiles.h"

#include <cmath>
#include <cstring>
#include <map>

namespace oracle
{
namespace
{
// A malformed header can claim any size; never allocate more than this for one read.
constexpr juce::int64 maxSamplesPerRead = 1 << 20;

// A bad count can also make JUCE report hundreds of thousands of metadata pairs; keep the first ones.
constexpr int maxMetadataPairs = 1000;

juce::var sampleToVar (float s)
{
    if (std::isnan (s))
        return "nan";
    if (std::isinf (s))
        return s > 0 ? "inf" : "-inf";
    return (double) s;
}

bool readInto (juce::AudioFormatReader& reader, juce::int64 start, int frames, Channels& dest, juce::uint32 fill)
{
    std::vector<float*> pointers;
    for (auto& channel : dest)
    {
        channel.resize ((size_t) frames);
        for (auto& s : channel)
            std::memcpy (&s, &fill, sizeof (s));
        pointers.push_back (channel.data());
    }
    return reader.read (pointers.data(), (int) pointers.size(), start, frames);
}
} // namespace

std::unique_ptr<juce::AudioFormatReader> openReader (juce::AudioFormat& format, const juce::MemoryBlock& bytes)
{
    return std::unique_ptr<juce::AudioFormatReader> (
        format.createReaderFor (new juce::MemoryInputStream (bytes, true), true));
}

juce::var readSamples (juce::AudioFormatReader& reader, juce::int64 start, juce::int64 frames)
{
    auto result = makeObject();
    const auto numChannels = (juce::int64) reader.numChannels;

    if (frames < 0 || frames > maxSamplesPerRead || numChannels * juce::jmax ((juce::int64) 1, frames) > maxSamplesPerRead)
    {
        set (result, "ok", false);
        set (result, "samples_f32", {});
        set (result, "omitted", "the reader reports a negative size or more than " + juce::String (maxSamplesPerRead) + " samples");
        return result;
    }

    // Read twice over different fill patterns: a sample that differs was never written by JUCE.
    Channels first ((size_t) numChannels), second ((size_t) numChannels);
    bool ok = true;
    if (frames > 0)
    {
        ok = readInto (reader, start, (int) frames, first, 0);
        ok = readInto (reader, start, (int) frames, second, 0x3e99999au) && ok;
    }

    juce::Array<juce::var> channels;
    for (size_t c = 0; c < first.size(); ++c)
    {
        juce::Array<juce::var> samples;
        samples.ensureStorageAllocated ((int) first[c].size());
        for (size_t i = 0; i < first[c].size(); ++i)
        {
            const bool written = std::memcmp (&first[c][i], &second[c][i], sizeof (float)) == 0;
            samples.add (written ? sampleToVar (first[c][i]) : juce::var());
        }
        channels.add (samples);
    }

    set (result, "ok", ok);
    set (result, "samples_f32", channels);
    return result;
}

juce::var describeReader (juce::AudioFormatReader* reader)
{
    auto result = makeObject();
    set (result, "opened", reader != nullptr);
    if (reader == nullptr)
        return result;

    set (result, "sample_rate", reader->sampleRate);
    set (result, "num_channels", (juce::int64) reader->numChannels);
    set (result, "channel_layout", reader->getChannelLayout().getDescription());
    set (result, "bits_per_sample", (juce::int64) reader->bitsPerSample);
    set (result, "uses_floating_point_data", reader->usesFloatingPointData);
    set (result, "length_in_samples", reader->lengthInSamples);

    auto metadata = makeObject();
    const auto& keys = reader->metadataValues.getAllKeys();
    const auto& values = reader->metadataValues.getAllValues();
    std::map<juce::String, juce::String> sorted;
    for (int i = 0; i < keys.size(); ++i)
        sorted.emplace (keys[i], values[i]);

    int kept = 0;
    for (const auto& [key, value] : sorted)
        if (kept++ < maxMetadataPairs)
            set (metadata, key, value);
    set (result, "metadata_values", metadata);
    if (kept > maxMetadataPairs)
        set (result, "metadata_pairs_omitted", kept - maxMetadataPairs);
    return result;
}

juce::var describeWholeFile (juce::AudioFormatReader* reader)
{
    auto result = describeReader (reader);
    if (reader == nullptr)
        return result;

    const auto samples = readSamples (*reader, 0, reader->lengthInSamples);
    set (result, "read_ok", samples["ok"]);
    set (result, "samples_f32", samples["samples_f32"]);
    if (has (samples, "omitted"))
        set (result, "omitted", samples["omitted"]);
    return result;
}

Written writeChannels (juce::AudioFormat& format, const juce::AudioFormatWriterOptions& options, const Channels& channels)
{
    Written written;
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::MemoryOutputStream> (written.bytes, false);
    auto writer = format.createWriterFor (stream, options);
    if (writer == nullptr)
    {
        stream.reset();
        written.bytes.reset();
        return written;
    }

    written.writerCreated = true;
    std::vector<const float*> pointers;
    for (const auto& c : channels)
        pointers.push_back (c.data());
    written.writeOk = writer->writeFromFloatArrays (pointers.data(), (int) pointers.size(), (int) channels.front().size());
    writer.reset(); // finishes the file and hands the bytes over
    return written;
}

Channels asChannels (const juce::var& v, const juce::String& what)
{
    Channels channels;
    for (const auto& list : fields::asArray (v, what))
    {
        std::vector<float> samples;
        for (const auto& s : fields::asArray (list, what + "[]"))
            samples.push_back ((float) fields::asNumber (s, what + "[][]"));
        if (! channels.empty() && samples.size() != channels.front().size())
            throw ScenarioError (what + ": channels differ in length");
        channels.push_back (std::move (samples));
    }
    if (channels.empty() || channels.size() > 255)
        throw ScenarioError (what + " needs 1 to 255 channels");
    return channels;
}
} // namespace oracle
