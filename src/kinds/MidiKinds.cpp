// SPDX-License-Identifier: AGPL-3.0-only
// Scenario kinds "midi/midi_file" (reading and writing standard MIDI files) and "midi/ump" (conversions
// between MIDI 1.0 bytes and Universal MIDI Packets). Written against the public API only.
#include "Fields.h"
#include "MemoryFill.h"
#include "ScenarioKind.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <cmath>
#include <map>

namespace oracle
{
namespace
{
/** Observes a step twice, with different patterns in fresh memory. The record gets "undetermined": true in
    place of what was observed when the two differ, because JUCE then answered from uninitialised memory. */
template <typename Observe>
void observeStep (juce::var& record, Observe&& observe)
{
    juce::var seen[2];
    for (int i = 0; i < 2; ++i)
    {
        const MemoryFill fill (i == 0 ? (unsigned char) 0x35 : (unsigned char) 0xca);
        fill.dirtyStack();
        seen[i] = observe();
    }

    if (toCanonicalJson (seen[0]) != toCanonicalJson (seen[1]))
        set (record, "undetermined", true);
    else
        for (const auto& field : fields::asObject (seen[0], "observation"))
            set (record, field.name.toString(), field.value);
}

template <typename Observe>
Outcome runList (const juce::var& scenario, const juce::String& list, const juce::String& kind, OutputSink& sink, Observe&& observe)
{
    juce::Array<juce::var> observed;
    juce::String where = list;

    try
    {
        const auto items = fields::asArray (scenario[juce::Identifier (list)], list);
        for (int i = 0; i < items.size(); ++i)
        {
            where = list + "[" + juce::String (i) + "]";
            const auto& item = items.getReference (i);
            const auto op = fields::asString (item["op"], "op");
            auto record = makeObject();
            set (record, "op", op);
            set (record, "name", fields::asString (item["name"], "name"));
            observeStep (record, [&] { return observe (op, item); });
            observed.add (record);
        }
    }
    catch (const ScenarioError& e)
    {
        return Outcome::error (where + ": " + e.message());
    }

    return writeObservations (scenario, kind, observed, sink);
}

juce::var timeToVar (double t)
{
    if (std::isnan (t))
        return "nan";
    if (std::isinf (t))
        return t > 0 ? "inf" : "-inf";
    return t;
}

juce::String bytesOf (const juce::MidiMessage& m)
{
    return juce::String::toHexString (m.getRawData(), m.getRawDataSize(), 0);
}

/** Every event as [timestamp, bytes], and for a note on also the index of its note off (-1 for none). */
juce::var eventsOf (const juce::MidiMessageSequence& sequence)
{
    juce::Array<juce::var> events;
    for (int i = 0; i < sequence.getNumEvents(); ++i)
    {
        const auto& message = sequence.getEventPointer (i)->message;
        juce::Array<juce::var> event { timeToVar (message.getTimeStamp()), bytesOf (message) };
        if (message.isNoteOn())
            event.add (sequence.getIndexOfMatchingKeyUp (i));
        events.add (event);
    }
    return events;
}

class MidiFileKind final : public ScenarioKind
{
public:
    juce::String getPrefix() const override      { return "midi/midi_file"; }
    juce::String getDescription() const override { return "MidiFile: events and times read from given files, and the bytes written"; }
    juce::StringArray getOutputs() const override { return { "result.json" }; }

    Outcome run (const juce::var& scenario, const juce::File&, OutputSink& sink) override
    {
        return runList (scenario, "steps", getPrefix(), sink, [] (const juce::String& op, const juce::var& step)
        {
            if (op == "read")
                return read (fields::asHexBytes (step["hex"], "hex"));
            if (op == "write")
                return write (step);
            throw ScenarioError ("unknown op '" + op + "'");
        });
    }

private:
    static juce::var read (const juce::MemoryBlock& bytes)
    {
        auto answer = makeObject();
        for (const bool createNoteOffs : { false, true })
        {
            constexpr int untouched = -12345;
            juce::MidiFile file;
            juce::MemoryInputStream stream (bytes, false);
            int type = untouched;

            auto result = makeObject();
            set (result, "ok", file.readFrom (stream, createNoteOffs, &type));
            set (result, "type", type == untouched ? juce::var() : juce::var (type));
            set (result, "time_format", (int) file.getTimeFormat());
            set (result, "last_timestamp", timeToVar (file.getLastTimestamp()));
            set (result, "tracks", tracksOf (file));

            if (createNoteOffs)
            {
                const auto found = [&] (auto find)
                {
                    juce::MidiMessageSequence events;
                    (file.*find) (events);
                    return eventsOf (events);
                };
                set (result, "tempo_events", found (&juce::MidiFile::findAllTempoEvents));
                set (result, "time_signature_events", found (&juce::MidiFile::findAllTimeSigEvents));
                set (result, "key_signature_events", found (&juce::MidiFile::findAllKeySigEvents));

                file.convertTimestampTicksToSeconds();
                juce::Array<juce::var> seconds;
                for (int t = 0; t < file.getNumTracks(); ++t)
                {
                    juce::Array<juce::var> times;
                    for (const auto* event : *file.getTrack (t))
                        times.add (timeToVar (event->message.getTimeStamp()));
                    seconds.add (times);
                }
                set (result, "seconds", seconds);
            }
            set (answer, createNoteOffs ? "with_note_offs" : "without_note_offs", result);
        }
        return answer;
    }

    static juce::var tracksOf (const juce::MidiFile& file)
    {
        juce::Array<juce::var> tracks;
        for (int t = 0; t < file.getNumTracks(); ++t)
            tracks.add (eventsOf (*file.getTrack (t)));
        return tracks;
    }

    static juce::var write (const juce::var& step)
    {
        juce::MidiFile file;
        const auto format = (int) fields::asInteger (step["time_format"], "time_format", -32768, 32767);
        if (format < 0)
            file.setSmpteTimeFormat (-(int) (juce::int8) ((format >> 8) & 0xff), format & 0xff);
        else
            file.setTicksPerQuarterNote (format);

        for (const auto& track : fields::asArray (step["tracks"], "tracks"))
        {
            juce::MidiMessageSequence sequence;
            for (const auto& event : fields::asArray (track, "tracks[]"))
            {
                const auto pair = fields::asArray (event, "event");
                if (pair.size() != 2)
                    throw ScenarioError ("an event is [timestamp, bytes]");
                const auto bytes = fields::asHexBytes (pair[1], "event bytes");
                if (bytes.isEmpty())
                    throw ScenarioError ("an event needs at least one byte");
                sequence.addEvent (juce::MidiMessage (bytes.getData(), (int) bytes.getSize(),
                                                      fields::asNumber (pair[0], "timestamp")));
            }
            file.addTrack (sequence);
        }

        juce::MemoryOutputStream stream;
        auto answer = makeObject();
        set (answer, "ok", file.writeTo (stream, (int) fields::asInteger (step["type"], "type", 0, 2)));
        set (answer, "hex", toHex (stream.getMemoryBlock()));
        return answer;
    }
};

namespace midi2 = juce::universal_midi_packets;

juce::String hexWord (juce::uint32 word)
{
    return juce::String::toHexString (word).paddedLeft ('0', 8);
}

juce::var wordsOf (const midi2::View& packet)
{
    juce::Array<juce::var> words;
    for (juce::uint32 i = 0; i < packet.size(); ++i)
        words.add (hexWord (packet[i]));
    return words;
}

class UmpKind final : public ScenarioKind
{
public:
    juce::String getPrefix() const override      { return "midi/ump"; }
    juce::String getDescription() const override { return "Conversions between MIDI 1.0 bytes and packets of either MIDI protocol"; }
    juce::StringArray getOutputs() const override { return { "result.json" }; }

    Outcome run (const juce::var& scenario, const juce::File&, OutputSink& sink) override
    {
        return runList (scenario, "cases", getPrefix(), sink, [] (const juce::String& op, const juce::var& item)
        {
            if (op == "midi1ToMidi2")
                return translate (item, midi2::PacketProtocol::MIDI_2_0);
            if (op == "midi2ToMidi1")
                return translate (item, midi2::PacketProtocol::MIDI_1_0);
            if (op == "bytesToUmp")
                return toPackets (item);
            if (op == "umpToBytes")
                return toBytes (item);
            throw ScenarioError ("unknown op '" + op + "'");
        });
    }

private:
    static constexpr int storageSize = 4096;

    /** Feeds a case's chunks to a dispatcher, which joins packets split between chunks. */
    template <typename OnPacket>
    static void forEachPacket (const juce::var& item, OnPacket&& onPacket)
    {
        const auto dispatcher = std::make_unique<midi2::Dispatcher>();
        for (const auto& chunk : fields::asArray (item["words"], "words"))
        {
            std::vector<juce::uint32> words;
            for (const auto& word : fields::asArray (chunk, "words[]"))
            {
                const auto text = fields::asString (word, "word");
                if (text.length() != 8 || ! text.containsOnly ("0123456789abcdef"))
                    throw ScenarioError ("a word is 8 lower-case hex digits");
                words.push_back ((juce::uint32) text.getHexValue64());
            }
            dispatcher->dispatch (words, 0.0, [&] (const midi2::View& packet, double) { onPacket (packet); });
        }
    }

    static juce::var packetsAnswer (const juce::Array<juce::var>& packets)
    {
        auto answer = makeObject();
        set (answer, "packets", packets);
        return answer;
    }

    static juce::var translate (const juce::var& item, midi2::PacketProtocol target)
    {
        juce::Array<juce::var> packets;
        const auto converter = std::make_unique<midi2::GenericUMPConverter> (target);
        forEachPacket (item, [&] (const midi2::View& packet)
        {
            converter->convert (packet, [&] (const midi2::View& converted) { packets.add (wordsOf (converted)); });
        });
        return packetsAnswer (packets);
    }

    static juce::var toPackets (const juce::var& item)
    {
        const auto protocol = fields::asString (item["protocol"], "protocol");
        if (protocol != "midi1" && protocol != "midi2")
            throw ScenarioError ("protocol must be midi1 or midi2");

        juce::Array<juce::var> packets;
        const auto dispatcher = std::make_unique<midi2::BytestreamToUMPDispatcher> (
            (juce::uint8) fields::asInteger (item["group"], "group", 0, 15),
            protocol == "midi1" ? midi2::PacketProtocol::MIDI_1_0 : midi2::PacketProtocol::MIDI_2_0, storageSize);

        for (const auto& chunk : fields::asArray (item["bytes"], "bytes"))
        {
            const auto bytes = fields::asHexBytes (chunk, "bytes[]");
            dispatcher->dispatch ({ static_cast<const std::byte*> (bytes.getData()), bytes.getSize() }, 0.0,
                                  [&] (const midi2::View& packet, double) { packets.add (wordsOf (packet)); });
        }
        return packetsAnswer (packets);
    }

    /** JUCE's converter to bytes is for one group, so each group that appears gets its own. */
    static juce::var toBytes (const juce::var& item)
    {
        std::map<int, std::unique_ptr<midi2::ToBytestreamConverter>> converters;
        std::map<int, juce::String> bytes;
        forEachPacket (item, [&] (const midi2::View& packet)
        {
            const auto group = (int) ((packet[0] >> 24) & 0xf);
            auto& converter = converters[group];
            if (converter == nullptr)
                converter = std::make_unique<midi2::ToBytestreamConverter> (storageSize);
            converter->convert (packet, 0.0, [&] (const midi2::BytesOnGroup& message, double)
            {
                bytes[group] << juce::String::toHexString (message.bytes.data(), (int) message.bytes.size(), 0);
            });
        });

        auto groups = makeObject();
        for (const auto& [group, text] : bytes)
            set (groups, juce::String (group), text);
        auto answer = makeObject();
        set (answer, "bytes_by_group", groups);
        return answer;
    }
};
} // namespace

std::unique_ptr<ScenarioKind> makeMidiFileKind() { return std::make_unique<MidiFileKind>(); }
std::unique_ptr<ScenarioKind> makeUmpKind()      { return std::make_unique<UmpKind>(); }
} // namespace oracle
