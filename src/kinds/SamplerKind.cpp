// SPDX-License-Identifier: AGPL-3.0-only
// Scenario kind "formats/sampler": renders notes with a Synthesiser made of SamplerVoice and SamplerSound.
#include "Hashing.h"
#include "InputFiles.h"
#include "ScenarioKind.h"
#include "Steps.h"

#include <juce_audio_formats/juce_audio_formats.h>

namespace oracle
{
namespace
{
constexpr int midiChannel = 1;

struct Event
{
    int frame = 0;
    bool on = false;
    int note = 0;
    float velocity = 0;
};

std::vector<Event> asEvents (const juce::var& v, int frames)
{
    std::vector<Event> events;
    for (const auto& item : fields::asArray (v, "events"))
    {
        const auto parts = fields::asArray (item, "events[]");
        if (parts.size() != 4)
            throw ScenarioError ("an event is [frame, on or off, note, velocity]");

        Event e;
        e.frame = (int) fields::asInteger (parts[0], "event frame", events.empty() ? 0 : events.back().frame, frames);
        const auto type = fields::asString (parts[1], "event type");
        if (type != "on" && type != "off")
            throw ScenarioError ("an event is on or off");
        e.on = type == "on";
        e.note = (int) fields::asInteger (parts[2], "event note", 0, 127);
        e.velocity = (float) fields::asNumber (parts[3], "event velocity");
        events.push_back (e);
    }
    return events;
}

void addSounds (juce::Synthesiser& synth, const juce::var& sounds, const juce::File& directory)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();

    for (const auto& sound : fields::asArray (sounds, "sounds"))
    {
        const std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (findInput (sound, directory)));
        if (reader == nullptr)
            throw ScenarioError ("JUCE cannot open " + sound["file"].toString());

        const auto range = fields::asArray (sound["notes"], "notes");
        if (range.size() != 2)
            throw ScenarioError ("notes is [lowest, highest]");
        const auto lowest = (int) fields::asInteger (range[0], "lowest note", 0, 127);
        const auto highest = (int) fields::asInteger (range[1], "highest note", lowest, 127);
        juce::BigInteger notes;
        notes.setRange (lowest, highest - lowest + 1, true);

        synth.addSound (new juce::SamplerSound (sound["file"].toString(), *reader, notes,
                                                (int) fields::asInteger (sound["root"], "root", 0, 127),
                                                fields::asNumber (sound["attack"], "attack"),
                                                fields::asNumber (sound["release"], "release"),
                                                fields::asNumber (sound["max_seconds"], "max_seconds")));
    }
}

/** Blocks are also divided where an event falls, and events go straight to noteOn and noteOff. A MidiBuffer would
    round the velocity to 7 bits, and by default the Synthesiser may move an event within a block. */
juce::var render (const juce::var& step, const juce::File& directory)
{
    const auto numOutputs = (int) fields::asInteger (step["outputs"], "outputs", 1, 16);
    const auto frames = (int) fields::asInteger (step["frames"], "frames", 1, 1 << 16);
    const auto blockSize = fields::asInt (step["block"], "block", 1);
    const auto events = asEvents (step["events"], frames);

    juce::Synthesiser synth;
    for (auto i = fields::asInteger (step["voices"], "voices", 1, 256); --i >= 0;)
        synth.addVoice (new juce::SamplerVoice());
    addSounds (synth, step["sounds"], directory);
    synth.setCurrentPlaybackSampleRate (fields::asNumber (step["sample_rate"], "sample_rate"));

    juce::AudioBuffer<float> output (numOutputs, frames);
    output.clear();
    const juce::MidiBuffer noMidi;
    auto next = events.begin();

    for (int position = 0; position < frames;)
    {
        for (; next != events.end() && next->frame == position; ++next)
        {
            if (next->on)
                synth.noteOn (midiChannel, next->note, next->velocity);
            else
                synth.noteOff (midiChannel, next->note, next->velocity, true);
        }

        auto end = juce::jmin (frames, (position / blockSize + 1) * blockSize);
        if (next != events.end())
            end = juce::jmin (end, next->frame);
        synth.renderNextBlock (output, noMidi, position, end - position);
        position = end;
    }

    juce::Array<juce::var> channels;
    for (int c = 0; c < numOutputs; ++c)
    {
        juce::Array<juce::var> samples;
        samples.ensureStorageAllocated (frames);
        for (int i = 0; i < frames; ++i)
            samples.add (numberOrName (output.getSample (c, i)));
        channels.add (samples);
    }
    auto answer = makeObject();
    set (answer, "samples_f32", channels);
    return answer;
}

class SamplerKind final : public ScenarioKind
{
public:
    juce::String getPrefix() const override      { return "formats/sampler"; }
    juce::String getDescription() const override { return "Synthesiser with SamplerVoice and SamplerSound: rendered notes"; }
    juce::StringArray getOutputs() const override { return { "result.json" }; }

    Outcome run (const juce::var& scenario, const juce::File& scenarioFile, OutputSink& sink) override
    {
        const auto directory = scenarioFile.getParentDirectory();
        return runSteps (scenario, getPrefix(), sink, [&] (const juce::String& op, const juce::var& step, juce::var& record)
        {
            if (op != "render")
                throw ScenarioError ("unknown op '" + op + "'");

            juce::Array<juce::var> hashes;
            for (const auto& sound : fields::asArray (step["sounds"], "sounds"))
                hashes.add (sha256Hex (loadInput (findInput (sound, directory))));
            set (record, "file_sha256", hashes);
            observeStep (record, [&] { return render (step, directory); });
        });
    }
};
} // namespace

std::unique_ptr<ScenarioKind> makeSamplerKind() { return std::make_unique<SamplerKind>(); }
} // namespace oracle
