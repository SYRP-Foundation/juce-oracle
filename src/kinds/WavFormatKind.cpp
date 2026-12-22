// SPDX-License-Identifier: AGPL-3.0-only
// Scenario kind "formats/wav": builds WAV files chunk by chunk, reads and writes them with WavAudioFormat.
#include "AudioFiles.h"
#include "ScenarioKind.h"

#include <map>

namespace oracle
{
namespace
{
/** Scenarios name metadata by the WavAudioFormat member that holds the key. */
const char* metadataKey (const juce::String& member)
{
    using W = juce::WavAudioFormat;
    static const std::map<juce::String, const char*> keys
    {
        { "bwavDescription", W::bwavDescription },
        { "bwavOriginator", W::bwavOriginator },
        { "bwavOriginatorRef", W::bwavOriginatorRef },
        { "bwavOriginationDate", W::bwavOriginationDate },
        { "bwavOriginationTime", W::bwavOriginationTime },
        { "bwavTimeReference", W::bwavTimeReference },
        { "bwavCodingHistory", W::bwavCodingHistory },
        { "riffInfoTitle", W::riffInfoTitle },
        { "riffInfoArtist", W::riffInfoArtist },
        { "riffInfoProductName", W::riffInfoProductName },
        { "riffInfoTrackNumber", W::riffInfoTrackNumber },
        { "riffInfoGenre", W::riffInfoGenre },
        { "riffInfoComment", W::riffInfoComment },
        { "riffInfoCopyright", W::riffInfoCopyright },
        { "riffInfoDateCreated", W::riffInfoDateCreated },
        { "riffInfoEngineer", W::riffInfoEngineer },
        { "riffInfoKeywords", W::riffInfoKeywords },
        { "riffInfoSoftware", W::riffInfoSoftware },
        { "riffInfoSource", W::riffInfoSource },
        { "riffInfoSubject", W::riffInfoSubject },
    };
    const auto it = keys.find (member);
    if (it == keys.end())
        throw ScenarioError ("metadata name '" + member + "' is not in the oracle's table (WavFormatKind.cpp)");
    return it->second;
}

juce::AudioChannelSet layout (const juce::String& name)
{
    if (name == "mono")   return juce::AudioChannelSet::mono();
    if (name == "stereo") return juce::AudioChannelSet::stereo();
    if (name == "5.1")    return juce::AudioChannelSet::create5point1();
    if (name == "7.1")    return juce::AudioChannelSet::create7point1();
    throw ScenarioError ("unknown layout '" + name + "'");
}

void putId (juce::MemoryOutputStream& out, const juce::String& id)
{
    if (id.length() != 4 || id.getNumBytesAsUTF8() != 4)
        throw ScenarioError ("'" + id + "' is not four ASCII characters");
    out.write (id.toRawUTF8(), 4);
}

int sizeField (const juce::var& v, const juce::String& what)
{
    return (int) (juce::uint32) fields::asInteger (v, what, 0, 0xffffffffLL);
}

/** Lays a file out as the scenario schema describes. */
juce::MemoryBlock buildFile (const juce::var& spec)
{
    juce::MemoryOutputStream body;
    putId (body, has (spec, "form_type") ? fields::asString (spec["form_type"], "form_type") : "WAVE");

    juce::int64 ds64At = -1;
    for (const auto& chunk : fields::asArray (spec["chunks"], "chunks"))
    {
        const auto id = fields::asString (chunk["id"], "chunk id");
        const auto data = fields::asHexBytes (chunk["hex"], "chunk hex");
        putId (body, id);
        body.writeInt (has (chunk, "size") ? sizeField (chunk["size"], "chunk size") : (int) data.getSize());
        if (id == "ds64" && ds64At < 0 && data.getSize() >= 8)
            ds64At = body.getPosition();
        body << data;
        if (data.getSize() % 2 != 0)
            body.writeByte (0);
    }

    auto bytes = body.getMemoryBlock();
    const auto trueSize = (juce::int64) bytes.getSize(); // the whole file minus the 8-byte RIFF header

    if (has (spec, "ds64_riff_size"))
    {
        if (spec["ds64_riff_size"].toString() != "actual" || ds64At < 0)
            throw ScenarioError ("ds64_riff_size must be 'actual' and needs a ds64 chunk of 8 bytes or more");
        const auto little = juce::ByteOrder::swapIfBigEndian ((juce::uint64) trueSize);
        bytes.copyFrom (&little, (int) ds64At, sizeof (little));
    }

    juce::MemoryOutputStream file;
    const auto form = has (spec, "form") ? fields::asString (spec["form"], "form") : juce::String ("RIFF");
    putId (file, form);
    file.writeInt (has (spec, "riff_size") ? sizeField (spec["riff_size"], "riff_size") : (int) trueSize);
    file << bytes;

    auto result = file.getMemoryBlock();
    if (has (spec, "truncate_by"))
        result.setSize (result.getSize()
                        - (size_t) fields::asInteger (spec["truncate_by"], "truncate_by", 0, (juce::int64) result.getSize()));
    return result;
}

class WavFormatKind final : public ScenarioKind
{
public:
    juce::String getPrefix() const override      { return "formats/wav"; }
    juce::String getDescription() const override { return "WavAudioFormat: what the reader reports, and the bytes the writer makes"; }
    juce::StringArray getOutputs() const override { return { "result.json" }; }

    Outcome run (const juce::var& scenario, const juce::File&, OutputSink& sink) override
    {
        juce::Array<juce::var> observed;
        juce::String where = "files";

        try
        {
            std::map<juce::String, juce::MemoryBlock> files;
            for (const auto& f : fields::asObject (scenario["files"], "files"))
            {
                where = "files." + f.name.toString();
                files[f.name.toString()] = buildFile (f.value);
            }

            where = "steps";
            const auto steps = fields::asArray (scenario["steps"], "steps");
            for (int i = 0; i < steps.size(); ++i)
            {
                where = "steps[" + juce::String (i) + "]";
                const auto op = fields::asString (steps[i]["op"], "op");
                const auto args = fields::asArray (steps[i]["args"], "args");
                if (args.size() != 1)
                    throw ScenarioError (op + " takes 1 argument");

                auto record = makeObject();
                set (record, "op", op);
                if (op == "read")
                {
                    const auto name = fields::asString (args[0], "args[0]");
                    const auto file = files.find (name);
                    if (file == files.end())
                        throw ScenarioError ("unknown file '" + name + "'");
                    set (record, "file", name);
                    set (record, "read", describeWholeFile (openReader (format, file->second).get()));
                }
                else if (op == "write")
                    write (args[0], record);
                else
                    throw ScenarioError ("unknown op '" + op + "'");
                observed.add (record);
            }
        }
        catch (const ScenarioError& e)
        {
            return Outcome::error (where + ": " + e.message());
        }

        return writeObservations (scenario, getPrefix(), observed, sink);
    }

private:
    juce::WavAudioFormat format;

    void write (const juce::var& spec, juce::var& record)
    {
        using Options = juce::AudioFormatWriterOptions;
        const auto channels = asChannels (spec["channels"], "channels");
        const auto channelSet = layout (fields::asString (spec["layout"], "layout"));
        if (channelSet.size() != (int) channels.size())
            throw ScenarioError ("channels does not match the layout");

        auto options = Options().withSampleRate (fields::asInt (spec["sample_rate"], "sample_rate", 1))
                                .withChannelLayout (channelSet)
                                .withBitsPerSample (fields::asInt (spec["bits_per_sample"], "bits_per_sample", 1))
                                .withSampleFormat (fields::asBool (spec["float"], "float") ? Options::SampleFormat::floatingPoint
                                                                                          : Options::SampleFormat::integral);
        for (const auto& m : fields::asObject (spec["metadata"], "metadata"))
            options = options.withMetadata (metadataKey (m.name.toString()), fields::asString (m.value, m.name.toString()));

        const auto written = writeChannels (format, options, channels);
        set (record, "writer_created", written.writerCreated);
        if (! written.writerCreated)
            return;
        set (record, "write_ok", written.writeOk);
        set (record, "file_hex", toHex (written.bytes));
        set (record, "read", describeWholeFile (openReader (format, written.bytes).get()));
    }
};
} // namespace

std::unique_ptr<ScenarioKind> makeWavFormatKind()
{
    return std::make_unique<WavFormatKind>();
}
} // namespace oracle
