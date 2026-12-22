// SPDX-License-Identifier: AGPL-3.0-only
#include "AudioFiles.h"

#include "Hashing.h"
#include "MemoryFill.h"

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

// What memory holds before the two reads: the destination's samples, and every byte of other memory.
struct Precondition
{
    juce::uint32 destination;
    unsigned char memory;
};

constexpr Precondition preconditions[] { { 0, 0x35 }, { 0x3e99999au, 0xca } };

bool readInto (juce::AudioFormatReader& reader, juce::int64 start, int frames, Channels& dest, const Precondition& before)
{
    const MemoryFill fill (before.memory);
    std::vector<float*> pointers;
    for (auto& channel : dest)
    {
        channel.resize ((size_t) frames);
        for (auto& s : channel)
            std::memcpy (&s, &before.destination, sizeof (s));
        pointers.push_back (channel.data());
    }
    fill.dirtyStack();
    return reader.read (pointers.data(), (int) pointers.size(), start, frames);
}
} // namespace

OpenedFile::OpenedFile (juce::AudioFormat& format, const juce::MemoryBlock& bytes)
{
    for (int i = 0; i < 2; ++i)
    {
        const MemoryFill fill (preconditions[i].memory);
        auto stream = std::make_unique<juce::MemoryInputStream> (bytes, true);
        fill.dirtyStack();
        readers[i].reset (format.createReaderFor (stream.release(), true));
    }
}

juce::var readSamples (const OpenedFile& file, juce::int64 start, juce::int64 frames)
{
    auto result = makeObject();
    const auto numChannels = (juce::int64) file.readers[0]->numChannels;

    if (numChannels != (juce::int64) file.readers[1]->numChannels)
    {
        set (result, "ok", false);
        set (result, "samples_f32", {});
        set (result, "omitted", "the number of channels depends on uninitialised memory");
        return result;
    }

    if (frames < 0 || frames > maxSamplesPerRead || numChannels * juce::jmax ((juce::int64) 1, frames) > maxSamplesPerRead)
    {
        set (result, "ok", false);
        set (result, "samples_f32", {});
        set (result, "omitted", "the reader reports a negative size or more than " + juce::String (maxSamplesPerRead) + " samples");
        return result;
    }

    Channels samples[2] { Channels ((size_t) numChannels), Channels ((size_t) numChannels) };
    bool ok = true;
    if (frames > 0)
        for (int i = 0; i < 2; ++i)
            ok = readInto (*file.readers[i], start, (int) frames, samples[i], preconditions[i]) && ok;

    // A sample that differs did not come from the file.
    int undetermined = 0;
    juce::Array<juce::var> channels;
    for (size_t c = 0; c < samples[0].size(); ++c)
    {
        juce::Array<juce::var> list;
        list.ensureStorageAllocated ((int) samples[0][c].size());
        for (size_t i = 0; i < samples[0][c].size(); ++i)
        {
            const bool same = std::memcmp (&samples[0][c][i], &samples[1][c][i], sizeof (float)) == 0;
            list.add (same ? sampleToVar (samples[0][c][i]) : juce::var());
            undetermined += same ? 0 : 1;
        }
        channels.add (list);
    }

    set (result, "ok", ok);
    set (result, "samples_f32", channels);
    if (undetermined > 0)
        set (result, "undetermined_samples", undetermined);
    return result;
}

namespace
{
juce::var describe (juce::AudioFormatReader* reader)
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
} // namespace

juce::var describeReader (const OpenedFile& file)
{
    const auto first = describe (file.readers[0].get()), second = describe (file.readers[1].get());
    if (toCanonicalJson (first) == toCanonicalJson (second))
        return first;

    // Keep what both readers report; the rest came from uninitialised memory.
    auto result = makeObject();
    juce::Array<juce::var> undetermined;
    for (const auto& field : fields::asObject (first, "reader"))
    {
        const auto name = field.name.toString();
        const bool same = toCanonicalJson (field.value) == toCanonicalJson (second[field.name]);
        set (result, name, same ? field.value : juce::var());
        if (! same)
            undetermined.add (name);
    }
    set (result, "undetermined_fields", undetermined);
    return result;
}

juce::var describeWholeFile (const OpenedFile& file)
{
    auto result = describeReader (file);
    if (! file.isOpen())
        return result;

    const auto samples = readSamples (file, 0, juce::jmin (file.readers[0]->lengthInSamples, file.readers[1]->lengthInSamples));
    set (result, "read_ok", samples["ok"]);
    set (result, "samples_f32", samples["samples_f32"]);
    for (const auto* note : { "omitted", "undetermined_samples" })
        if (has (samples, note))
            set (result, note, samples[note]);
    return result;
}

juce::var readFileBeside (juce::AudioFormat& format, const juce::String& extension, const juce::var& step,
                          const juce::File& scenarioDirectory)
{
    const auto name = fields::asString (step["file"], "file");
    const auto leaf = name.fromFirstOccurrenceOf ("inputs/", false, false);
    if (! name.startsWith ("inputs/") || ! leaf.endsWith (extension)
        || ! leaf.dropLastCharacters (extension.length()).containsOnly ("abcdefghijklmnopqrstuvwxyz0123456789_"))
        throw ScenarioError ("file must look like inputs/<name>" + extension);

    juce::MemoryBlock bytes;
    if (! scenarioDirectory.getChildFile (name).loadFileAsData (bytes))
        throw ScenarioError ("cannot read " + name);

    auto record = makeObject();
    set (record, "op", "read");
    set (record, "file", name);
    set (record, "file_sha256", sha256Hex (bytes)); // the scenario-set hash covers only the JSON files

    const OpenedFile file (format, bytes);
    auto described = describeReader (file);
    if (file.isOpen())
    {
        juce::Array<juce::var> ranges;
        for (const auto& r : fields::asArray (step["ranges"], "ranges"))
        {
            const auto range = fields::asArray (r, "ranges[]");
            if (range.size() != 2)
                throw ScenarioError ("a range is [start, frames]");
            const auto start = fields::asInt (range[0], "range start");
            const auto frames = fields::asInt (range[1], "range frames", 1);
            const auto samples = readSamples (file, start, frames);

            auto item = makeObject();
            set (item, "start", start);
            set (item, "frames", frames);
            set (item, "read_ok", samples["ok"]);
            set (item, "samples_f32", samples["samples_f32"]);
            for (const auto* note : { "omitted", "undetermined_samples" })
                if (has (samples, note))
                    set (item, note, samples[note]);
            ranges.add (item);
        }
        set (described, "ranges", ranges);
    }
    set (record, "read", described);
    return record;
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
