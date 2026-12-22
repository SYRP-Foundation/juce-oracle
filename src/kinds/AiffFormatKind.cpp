// SPDX-License-Identifier: AGPL-3.0-only
// Scenario kind "formats/aiff": reads one AIFF file given as hex, or writes one with AiffAudioFormat and
// reads it back, recording the fields the scenario's "record" list names.
#include "AudioFiles.h"
#include "ScenarioKind.h"

#include <map>

namespace oracle
{
namespace
{
/** The metadata pairs that carry a scenario's cues, loops and text, in the keys the AIFF reader reports
    and the AIFF writer accepts. Text entries with no such key are listed in notPassed. */
struct Metadata
{
    std::map<juce::String, juce::String> pairs;
    juce::Array<juce::var> notPassed;
};

Metadata makeMetadata (const juce::var& write)
{
    Metadata m;
    std::map<int, int> markerAt; // position -> identifier
    int numCues = 0, highestId = 0;

    const auto addCue = [&] (int id, int position, const juce::String& label)
    {
        const juce::String n (numCues++);
        m.pairs["Cue" + n + "Identifier"] = juce::String (id);
        m.pairs["Cue" + n + "Offset"] = juce::String (position);
        m.pairs["CueLabel" + n + "Identifier"] = juce::String (id);
        m.pairs["CueLabel" + n + "Text"] = label;
        markerAt.emplace (position, id);
        highestId = juce::jmax (highestId, id);
    };

    if (has (write, "cues"))
        for (const auto& cue : fields::asArray (write["cues"], "cues"))
            addCue (fields::asInt (cue["id"], "cue id", 1), fields::asInt (cue["position"], "cue position", 0),
                    has (cue, "label") ? fields::asString (cue["label"], "cue label") : juce::String());

    if (has (write, "loops"))
    {
        const auto loops = fields::asArray (write["loops"], "loops");
        if (loops.size() > 2)
            throw ScenarioError ("AIFF holds at most two loops (sustain and release)");

        // Loop ends are marker identifiers, so a position without a marker gets one of its own.
        const auto markerFor = [&] (const juce::var& position)
        {
            const auto p = fields::asInt (position, "loop position", 0);
            if (markerAt.count (p) == 0)
                addCue (highestId + 1, p, {});
            return juce::String (markerAt[p]);
        };

        for (int i = 0; i < loops.size(); ++i)
        {
            const auto kind = fields::asString (loops[i]["kind"], "loop kind");
            if (kind != "forward" && kind != "ping_pong")
                throw ScenarioError ("unknown loop kind '" + kind + "'");
            const auto prefix = "Loop" + juce::String (i);
            m.pairs[prefix + "Type"] = kind == "forward" ? "1" : "2"; // the AIFF play-mode numbers
            m.pairs[prefix + "StartIdentifier"] = markerFor (loops[i]["start"]);
            m.pairs[prefix + "EndIdentifier"] = markerFor (loops[i]["end"]);
        }

        if (! loops.isEmpty())
        {
            m.pairs["NumSampleLoops"] = juce::String (loops.size());
            m.pairs["MidiUnityNote"] = "60"; // loops travel with the instrument settings, which need a note
        }
    }

    if (numCues > 0)
    {
        m.pairs["NumCuePoints"] = juce::String (numCues);
        m.pairs["NumCueLabels"] = juce::String (numCues);
    }

    if (has (write, "text"))
    {
        for (const auto& t : fields::asObject (write["text"], "text"))
        {
            const auto text = fields::asString (t.value, "text." + t.name.toString());
            if (t.name.toString() == "comment")
            {
                m.pairs["NumCueNotes"] = "1";
                m.pairs["CueNote0Identifier"] = "0"; // not attached to a marker
                m.pairs["CueNote0TimeStamp"] = "0";
                m.pairs["CueNote0Text"] = text;
            }
            else
                m.notPassed.add (t.name.toString());
        }
    }

    return m;
}

class AiffFormatKind final : public ScenarioKind
{
public:
    juce::String getPrefix() const override      { return "formats/aiff"; }
    juce::String getDescription() const override { return "AiffAudioFormat: what the reader reports for a given or freshly written file"; }
    juce::StringArray getOutputs() const override { return { "result.json" }; }

    Outcome run (const juce::var& scenario, const juce::File&, OutputSink& sink) override
    {
        auto record = makeObject();

        try
        {
            const auto op = fields::asString (scenario["op"], "op");
            set (record, "op", op);
            juce::MemoryBlock bytes;

            if (op == "read")
                bytes = fields::asHexBytes (scenario["input_hex"], "input_hex");
            else if (op == "write")
                bytes = write (scenario["write"], record);
            else
                throw ScenarioError ("unknown op '" + op + "'");

            if (op == "read" || static_cast<bool> (record["writer_created"]))
                set (record, "read", select (describeWholeFile (OpenedFile (format, bytes)),
                                             fields::asArray (scenario["record"], "record")));
        }
        catch (const ScenarioError& e)
        {
            return Outcome::error (e.message());
        }

        return writeObservations (scenario, getPrefix(), { record }, sink);
    }

private:
    juce::AiffAudioFormat format;

    /** Keeps the requested fields. When no reader was made there is only "opened". */
    static juce::var select (const juce::var& all, const juce::Array<juce::var>& wanted)
    {
        static const juce::StringArray known { "opened", "sample_rate", "num_channels", "channel_layout", "bits_per_sample",
                                               "uses_floating_point_data", "length_in_samples", "metadata_values", "samples_f32" };
        auto result = makeObject();
        for (const auto& w : wanted)
        {
            const auto name = fields::asString (w, "record[]");
            if (! known.contains (name))
                throw ScenarioError ("record: unknown field '" + name + "'");
            if (has (all, name))
                set (result, name, all[juce::Identifier (name)]);
        }

        // Always say so when the samples are not a plain successful read.
        for (const auto* note : { "omitted", "metadata_pairs_omitted", "undetermined_fields", "undetermined_samples" })
            if (has (all, note))
                set (result, note, all[note]);
        if (has (all, "read_ok") && ! static_cast<bool> (all["read_ok"]))
            set (result, "read_ok", false);
        return result;
    }

    juce::MemoryBlock write (const juce::var& spec, juce::var& record)
    {
        using Options = juce::AudioFormatWriterOptions;
        const auto channels = asChannels (spec["channels"], "write.channels");
        const auto metadata = makeMetadata (spec);

        auto options = Options().withSampleRate (fields::asNumber (spec["sample_rate"], "write.sample_rate"))
                                .withNumChannels ((int) channels.size())
                                .withBitsPerSample (fields::asInt (spec["bits_per_sample"], "write.bits_per_sample", 1))
                                .withSampleFormat (fields::asBool (spec["floating_point"], "write.floating_point")
                                                       ? Options::SampleFormat::floatingPoint
                                                       : Options::SampleFormat::integral);
        auto passed = makeObject();
        for (const auto& [key, value] : metadata.pairs)
        {
            options = options.withMetadata (key, value);
            set (passed, key, value);
        }

        const auto written = writeChannels (format, options, channels);
        set (record, "metadata_passed", passed);
        set (record, "text_without_a_key", metadata.notPassed);
        set (record, "writer_created", written.writerCreated);
        if (written.writerCreated)
            set (record, "write_ok", written.writeOk);
        return written.bytes;
    }
};
} // namespace

std::unique_ptr<ScenarioKind> makeAiffFormatKind()
{
    return std::make_unique<AiffFormatKind>();
}
} // namespace oracle
