// SPDX-License-Identifier: AGPL-3.0-only
// Scenario kinds "devices/midi_collector", "devices/playback" and "devices/state_xml". None of them opens a
// real device: blocks are asked for directly, and the device manager gets devices that the harness made up.
#include "ScenarioKind.h"
#include "Steps.h"

#include <juce_audio_devices/juce_audio_devices.h>

#include <utility>
#include <vector>

namespace oracle
{
namespace
{
double asRate (const juce::var& v, const juce::String& what)
{
    const auto rate = fields::asNumber (v, what);
    if (! (rate > 0))
        throw ScenarioError (what + " must be above 0");
    return rate;
}

/** Runs all steps twice from the start, with different patterns in fresh memory, on a new session each time. In a
    record, a field that differs is replaced: JUCE made it from uninitialised memory. */
template <typename Session>
Outcome runSession (const juce::var& scenario, const juce::String& kind, OutputSink& sink)
{
    juce::Array<juce::var> seen[2];
    juce::String where = "steps";
    try
    {
        const auto steps = fields::asArray (scenario["steps"], "steps");
        for (int pass = 0; pass < 2; ++pass)
        {
            const MemoryFill fill (pass == 0 ? (unsigned char) 0x35 : (unsigned char) 0xca);
            Session session;
            for (int i = 0; i < steps.size(); ++i)
            {
                where = "steps[" + juce::String (i) + "]";
                auto record = makeObject();
                set (record, "op", fields::asString (steps[i]["op"], "op"));
                fill.dirtyStack();
                session.run (steps[i], record);
                seen[pass].add (record);
            }
        }
    }
    catch (const ScenarioError& e)
    {
        return Outcome::error (where + ": " + e.message());
    }

    for (int i = 0; i < seen[0].size(); ++i)
        for (const auto& field : fields::asObject (seen[0][i], "record"))
            if (toCanonicalJson (field.value) != toCanonicalJson (seen[1][i][field.name]))
            {
                auto undetermined = makeObject();
                set (undetermined, "undetermined", true);
                set (seen[0].getReference (i), field.name.toString(), undetermined);
            }
    return writeObservations (scenario, kind, seen[0], sink);
}

//==============================================================================
class MidiCollectorKind final : public ScenarioKind
{
public:
    juce::String getPrefix() const override      { return "devices/midi_collector"; }
    juce::String getDescription() const override { return "MidiMessageCollector in real time: which block and offset each message gets"; }
    juce::StringArray getOutputs() const override { return { "result.json" }; }

    Outcome run (const juce::var& scenario, const juce::File&, OutputSink& sink) override
    {
        juce::Array<juce::var> observed;
        juce::String where = "steps";
        try
        {
            const auto steps = fields::asArray (scenario["steps"], "steps");
            juce::MidiMessageCollector collector;
            const auto start = juce::Time::getMillisecondCounterHiRes();
            for (int i = 0; i < steps.size(); ++i)
            {
                where = "steps[" + juce::String (i) + "]";
                observed.add (runStep (collector, steps[i], start));
            }
        }
        catch (const ScenarioError& e)
        {
            return Outcome::error (where + ": " + e.message());
        }
        // The times, and with them the offsets, are never the same twice.
        return writeObservations (scenario, getPrefix(), observed, sink, OutputStability::variesByRun);
    }

private:
    static juce::var runStep (juce::MidiMessageCollector& collector, const juce::var& step, double start)
    {
        const auto op = fields::asString (step["op"], "op");
        const auto at = fields::asNumber (step["at"], "at");
        if (! (at >= 0 && at <= 60000))
            throw ScenarioError ("at must be 0 to 60000");

        // Everything that takes time is done before the wait.
        const auto rate = op == "reset" ? asRate (step["rate"], "rate") : 0;
        const auto note = op == "add" ? (int) fields::asInteger (step["note"], "note", 0, 127) : 0;
        const auto stamped = has (step, "stamp");
        const auto stamp = stamped ? fields::asNumber (step["stamp"], "stamp") : 0;
        const auto frames = op == "block" ? fields::asInt (step["frames"], "frames", 1) : 0;
        juce::MidiBuffer buffer;
        buffer.addEvent (juce::MidiMessage::controllerEvent (1, 7, 100), 5);
        auto message = juce::MidiMessage::noteOn (1, juce::jmax (0, note), (juce::uint8) 100);

        while (juce::Time::getMillisecondCounterHiRes() < start + at - 2)
            juce::Thread::sleep (1);
        while (juce::Time::getMillisecondCounterHiRes() < start + at) {}
        const auto now = juce::Time::getMillisecondCounterHiRes();

        if (op == "reset")
            collector.reset (rate);
        else if (op == "add")
        {
            message.setTimeStamp ((stamped ? start + stamp : now) * 0.001);
            collector.addMessageToQueue (message);
        }
        else if (op == "block")
            collector.removeNextBlockOfMessages (buffer, frames);
        else
            throw ScenarioError ("unknown op '" + op + "'");

        auto record = makeObject();
        set (record, "op", op);
        set (record, "at", at);
        set (record, "called_at", now - start);
        if (op == "add")
        {
            set (record, "note", note);
            set (record, "stamp", stamped ? stamp : now - start);
        }
        if (op == "block")
        {
            set (record, "frames", frames);
            juce::Array<juce::var> events;
            for (const auto event : buffer)
                events.add (juce::Array<juce::var> { juce::String::toHexString (event.data, event.numBytes, 0), event.samplePosition });
            set (record, "events", events);
        }
        return record;
    }
};

//==============================================================================
/** A transport, and perhaps a player, as the steps left them. */
class PlaybackSession final : private juce::ChangeListener
{
public:
    PlaybackSession() { transport.addChangeListener (this); }

    ~PlaybackSession() override
    {
        if (player != nullptr)
            player->setSource (nullptr);
        transport.setSource (nullptr);
        transport.removeChangeListener (this);
    }

    void run (const juce::var& step, juce::var& record)
    {
        const auto op = fields::asString (step["op"], "op");
        const auto isFirst = std::exchange (atStart, false);

        if (op == "render")
        {
            const auto frames = (int) fields::asInteger (step["frames"], "frames", 1, 1 << 16);
            const auto blocks = fields::asInteger (step["blocks"], "blocks", 1, 1 << 10);
            juce::Array<juce::var> list;
            for (int i = 0; i < blocks; ++i)
            {
                auto block = makeObject();
                set (block, "samples_f32", render (frames));
                describeState (block);
                list.add (block);
            }
            set (record, "blocks", list);
            return;
        }

        if (op == "player")
        {
            if (! isFirst)
                throw ScenarioError ("the player step must come first");
            player = std::make_unique<juce::AudioSourcePlayer>();
            player->setSource (&transport);
        }
        else if (op == "source")
            setSource (step);
        else if (op == "prepare")
        {
            const auto block = fields::asInt (step["block"], "block", 1);
            const auto rate = asRate (step["rate"], "rate");
            if (player != nullptr)
                player->prepareToPlay (rate, block);
            else
                transport.prepareToPlay (block, rate);
        }
        else if (op == "set_gain")
        {
            const auto gain = (float) fields::asNumber (step["gain"], "gain");
            if (player != nullptr)
                player->setGain (gain);
            else
                transport.setGain (gain);
        }
        else if (op == "release")
            transport.releaseResources();
        else if (op == "start")
            transport.start();
        else if (op == "stop")
            transport.stop();
        else if (op == "set_position")
            transport.setPosition (fields::asNumber (step["seconds"], "seconds"));
        else if (op == "set_next_read_position")
            transport.setNextReadPosition (fields::asInt (step["frame"], "frame"));
        else
            throw ScenarioError ("unknown op '" + op + "'");

        describeState (record);
    }

private:
    juce::ScopedJuceInitialiser_GUI messageManager;
    std::vector<std::unique_ptr<juce::MemoryAudioSource>> sources; // all of them, because the transport uses the last
    juce::AudioTransportSource transport;
    std::unique_ptr<juce::AudioSourcePlayer> player;
    int changeMessages = 0;
    bool atStart = true;

    void changeListenerCallback (juce::ChangeBroadcaster*) override { ++changeMessages; }

    void setSource (const juce::var& step)
    {
        const auto frames = (int) fields::asInteger (step["frames"], "frames", 1, 1 << 16);
        juce::AudioBuffer<float> ramp (1, frames);
        for (int i = 0; i < frames; ++i)
            ramp.setSample (0, i, (float) (i + 1) / 65536.0f);
        sources.push_back (std::make_unique<juce::MemoryAudioSource> (ramp, true, fields::asBool (step["looping"], "looping")));
        transport.setSource (sources.back().get(), 0, nullptr, fields::asNumber (step["correct_for"], "correct_for"), 1);
    }

    juce::var render (int frames)
    {
        juce::AudioBuffer<float> output (1, frames);
        juce::FloatVectorOperations::fill (output.getWritePointer (0), 0.5f, frames);
        if (player != nullptr)
        {
            juce::AudioBuffer<float> input (1, frames);
            input.clear();
            player->audioDeviceIOCallbackWithContext (input.getArrayOfReadPointers(), 1, output.getArrayOfWritePointers(), 1, frames, {});
        }
        else
            transport.getNextAudioBlock (juce::AudioSourceChannelInfo (output));

        juce::Array<juce::var> samples;
        for (int i = 0; i < frames; ++i)
            samples.add (numberOrName (output.getSample (0, i)));
        return samples;
    }

    void describeState (juce::var& record)
    {
        set (record, "current_position", transport.getCurrentPosition());
        set (record, "length_in_seconds", transport.getLengthInSeconds());
        set (record, "is_playing", transport.isPlaying());
        set (record, "has_stream_finished", transport.hasStreamFinished());
        set (record, "next_read_position", transport.getNextReadPosition());
        set (record, "total_length", transport.getTotalLength());
        changeMessages = 0;
        transport.dispatchPendingMessages();
        set (record, "change_messages", changeMessages);
    }
};

class PlaybackKind final : public ScenarioKind
{
public:
    juce::String getPrefix() const override      { return "devices/playback"; }
    juce::String getDescription() const override { return "AudioTransportSource and AudioSourcePlayer, rendered without a device"; }
    juce::StringArray getOutputs() const override { return { "result.json" }; }

    Outcome run (const juce::var& scenario, const juce::File&, OutputSink& sink) override
    {
        return runSession<PlaybackSession> (scenario, getPrefix(), sink);
    }
};

//==============================================================================
struct DeviceInfo
{
    juce::String name;
    int inputs = 0, outputs = 0;
};

juce::StringArray channelNames (int count)
{
    juce::StringArray names;
    for (int i = 0; i < count; ++i)
        names.add ("Channel " + juce::String (i + 1));
    return names;
}

/** A device that plays nothing. It takes the settings it lists, and refuses others. */
class TestDevice final : public juce::AudioIODevice
{
public:
    TestDevice (const juce::String& deviceName, int inputs, int outputs)
        : AudioIODevice (deviceName, "Test"), numInputs (inputs), numOutputs (outputs) {}
    ~TestDevice() override { close(); }

    juce::StringArray getOutputChannelNames() override    { return channelNames (numOutputs); }
    juce::StringArray getInputChannelNames() override     { return channelNames (numInputs); }
    juce::Array<double> getAvailableSampleRates() override { return { 44100.0, 48000.0, 96000.0 }; }
    juce::Array<int> getAvailableBufferSizes() override   { return { 64, 128, 256, 512, 1024 }; }
    int getDefaultBufferSize() override                   { return 512; }

    juce::String open (const juce::BigInteger& inputs, const juce::BigInteger& outputs, double newRate, int newBuffer) override
    {
        close();
        if (newBuffer <= 0)
            newBuffer = getDefaultBufferSize();
        if (! getAvailableSampleRates().contains (newRate) || ! getAvailableBufferSizes().contains (newBuffer))
            return error = "unsupported settings";
        activeInputs = inputs;
        activeInputs.setRange (numInputs, juce::jmax (0, activeInputs.getHighestBit() + 1 - numInputs), false);
        activeOutputs = outputs;
        activeOutputs.setRange (numOutputs, juce::jmax (0, activeOutputs.getHighestBit() + 1 - numOutputs), false);
        rate = newRate;
        buffer = newBuffer;
        opened = true;
        return error = {};
    }

    void close() override
    {
        stop();
        opened = false;
    }

    void start (juce::AudioIODeviceCallback* newCallback) override
    {
        if (! opened || newCallback == callback)
            return;
        stop();
        if (newCallback != nullptr)
            newCallback->audioDeviceAboutToStart (this);
        callback = newCallback;
    }

    void stop() override
    {
        if (auto* old = std::exchange (callback, nullptr))
            old->audioDeviceStopped();
    }

    bool isOpen() override                                { return opened; }
    bool isPlaying() override                             { return callback != nullptr; }
    juce::String getLastError() override                  { return error; }
    int getCurrentBufferSizeSamples() override            { return buffer; }
    double getCurrentSampleRate() override                { return rate; }
    int getCurrentBitDepth() override                     { return 32; }
    juce::BigInteger getActiveOutputChannels() const override { return activeOutputs; }
    juce::BigInteger getActiveInputChannels() const override  { return activeInputs; }
    int getOutputLatencyInSamples() override              { return 0; }
    int getInputLatencyInSamples() override               { return 0; }

private:
    int numInputs, numOutputs, buffer = 0;
    double rate = 0;
    bool opened = false;
    juce::BigInteger activeInputs, activeOutputs;
    juce::String error;
    juce::AudioIODeviceCallback* callback = nullptr;
};

class TestDeviceType final : public juce::AudioIODeviceType
{
public:
    explicit TestDeviceType (const std::vector<DeviceInfo>& list) : AudioIODeviceType ("Test"), devices (list) {}

    void announceNewList() { callDeviceChangeListeners(); }
    void scanForDevices() override {}
    int getDefaultDeviceIndex (bool) const override      { return devices.empty() ? -1 : 0; }
    bool hasSeparateInputsAndOutputs() const override    { return true; }

    juce::StringArray getDeviceNames (bool) const override
    {
        juce::StringArray names;
        for (const auto& d : devices)
            names.add (d.name);
        return names;
    }

    int getIndexOfDevice (juce::AudioIODevice* device, bool) const override
    {
        return device != nullptr ? getDeviceNames (false).indexOf (device->getName()) : -1;
    }

    juce::AudioIODevice* createDevice (const juce::String& outputName, const juce::String& inputName) override
    {
        const auto* output = find (outputName);
        const auto* input = find (inputName);
        if (output == nullptr && input == nullptr)
            return nullptr;
        return new TestDevice (output != nullptr ? output->name : input->name,
                               input != nullptr ? input->inputs : 0, output != nullptr ? output->outputs : 0);
    }

private:
    const std::vector<DeviceInfo>& devices;

    const DeviceInfo* find (const juce::String& name) const
    {
        for (const auto& d : devices)
            if (d.name == name)
                return &d;
        return nullptr;
    }
};

/** Has the made-up type only, and none of the platform's. */
class TestDeviceManager final : public juce::AudioDeviceManager
{
public:
    explicit TestDeviceManager (const std::vector<DeviceInfo>& list) : devices (list) {}

    void createAudioDeviceTypes (juce::OwnedArray<juce::AudioIODeviceType>& types) override
    {
        testType = new TestDeviceType (devices);
        types.add (testType);
    }

    void announceNewList()
    {
        if (testType != nullptr)
            testType->announceNewList();
    }

private:
    const std::vector<DeviceInfo>& devices;
    TestDeviceType* testType = nullptr; // the manager owns it
};

juce::String channelBits (const juce::BigInteger& channels, int count)
{
    juce::String bits;
    for (int i = 0; i < count; ++i)
        bits << (channels[i] ? "1" : "0");
    return bits;
}

juce::BigInteger asChannels (const juce::var& v, const juce::String& what)
{
    const auto bits = fields::asString (v, what);
    if (! bits.containsOnly ("01"))
        throw ScenarioError (what + " must be 0s and 1s");
    juce::BigInteger channels;
    for (int i = 0; i < bits.length(); ++i)
        channels.setBit (i, bits[i] == '1');
    return channels;
}

/** A device manager, and the XML it last gave. */
class ManagerSession
{
public:
    void run (const juce::var& step, juce::var& record)
    {
        const auto op = fields::asString (step["op"], "op");
        juce::String error;

        if (op == "devices")
        {
            devices.clear();
            for (const auto& d : fields::asArray (step["list"], "list"))
                devices.push_back ({ fields::asString (d["name"], "name"), fields::asInt (d["inputs"], "inputs", 0),
                                     fields::asInt (d["outputs"], "outputs", 0) });
            // Scenarios from before the field do not announce.
            if (has (step, "announced") && fields::asBool (step["announced"], "announced"))
            {
                manager.announceNewList();
                manager.dispatchPendingMessages();
            }
        }
        else if (op == "initialise")
        {
            const auto saved = fields::asBool (step["saved"], "saved") ? juce::parseXML (lastXml) : nullptr;
            error = manager.initialise (fields::asInt (step["inputs"], "inputs", 0), fields::asInt (step["outputs"], "outputs", 0),
                                        saved.get(), fields::asBool (step["select_default"], "select_default"));
        }
        else if (op == "setup")
        {
            juce::AudioDeviceManager::AudioDeviceSetup setup;
            setup.inputDeviceName = setup.outputDeviceName = fields::asString (step["device"], "device");
            setup.sampleRate = asRate (step["rate"], "rate");
            setup.bufferSize = fields::asInt (step["buffer"], "buffer", 1);
            setup.inputChannels = asChannels (step["inputs"], "inputs");
            setup.outputChannels = asChannels (step["outputs"], "outputs");
            setup.useDefaultInputChannels = setup.useDefaultOutputChannels = false;
            error = manager.setAudioDeviceSetup (setup, fields::asBool (step["chosen"], "chosen"));
        }
        else
            throw ScenarioError ("unknown op '" + op + "'");

        set (record, "error", error);
        set (record, "device", describeDevice());
        const auto xml = manager.createStateXml();
        if (xml != nullptr)
            lastXml = xml->toString();
        set (record, "state_xml", xml != nullptr ? juce::var (lastXml) : juce::var());
    }

private:
    juce::ScopedJuceInitialiser_GUI messageManager;
    std::vector<DeviceInfo> devices;
    TestDeviceManager manager { devices };
    juce::String lastXml;

    juce::var describeDevice()
    {
        auto* device = manager.getCurrentAudioDevice();
        if (device == nullptr)
            return {};
        auto o = makeObject();
        set (o, "name", device->getName());
        set (o, "sample_rate", device->getCurrentSampleRate());
        set (o, "buffer_size", device->getCurrentBufferSizeSamples());
        set (o, "active_inputs", channelBits (device->getActiveInputChannels(), device->getInputChannelNames().size()));
        set (o, "active_outputs", channelBits (device->getActiveOutputChannels(), device->getOutputChannelNames().size()));
        return o;
    }
};

class DeviceStateKind final : public ScenarioKind
{
public:
    juce::String getPrefix() const override      { return "devices/state_xml"; }
    juce::String getDescription() const override { return "AudioDeviceManager with made-up devices: its state XML, and what it restores"; }
    juce::StringArray getOutputs() const override { return { "result.json" }; }

    Outcome run (const juce::var& scenario, const juce::File&, OutputSink& sink) override
    {
        return runSession<ManagerSession> (scenario, getPrefix(), sink);
    }
};
} // namespace

std::unique_ptr<ScenarioKind> makeMidiCollectorKind() { return std::make_unique<MidiCollectorKind>(); }
std::unique_ptr<ScenarioKind> makePlaybackKind()      { return std::make_unique<PlaybackKind>(); }
std::unique_ptr<ScenarioKind> makeDeviceStateKind()   { return std::make_unique<DeviceStateKind>(); }
} // namespace oracle
