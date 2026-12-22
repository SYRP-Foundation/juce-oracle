// SPDX-License-Identifier: AGPL-3.0-only
// Scenario kind "formats/flac": decodes FLAC files that sit beside the scenario, and writes the schema's
// ramp signal with FlacAudioFormat and decodes it again.
#include "AudioFiles.h"
#include "ScenarioKind.h"

namespace oracle
{
namespace
{
/** The ramp every FLAC scenario uses; the formula is in SYRP's scenario schema. */
Channels makeRamp (int numChannels, int bits, int frames)
{
    const juce::int64 range = (juce::int64) 1 << bits;
    const auto half = range / 2;
    Channels channels ((size_t) numChannels);
    for (int c = 0; c < numChannels; ++c)
        for (juce::int64 i = 0; i < frames; ++i)
            channels[(size_t) c].push_back ((float) ((i * (37 + 6 * c) + 1000 * c) % range - half) / (float) half);
    return channels;
}

class FlacFormatKind final : public ScenarioKind
{
public:
    juce::String getPrefix() const override      { return "formats/flac"; }
    juce::String getDescription() const override { return "FlacAudioFormat: decoded samples and properties of given and written files"; }
    juce::StringArray getOutputs() const override { return { "result.json" }; }

    Outcome run (const juce::var& scenario, const juce::File& scenarioFile, OutputSink& sink) override
    {
        juce::Array<juce::var> observed;
        juce::String where = "steps";

        try
        {
            const auto steps = fields::asArray (scenario["steps"], "steps");
            for (int i = 0; i < steps.size(); ++i)
            {
                where = "steps[" + juce::String (i) + "]";
                const auto op = fields::asString (steps[i]["op"], "op");
                if (op == "read")
                    observed.add (readFileBeside (format, ".flac", steps[i], scenarioFile.getParentDirectory()));
                else if (op == "write")
                    observed.add (write (steps[i]));
                else
                    throw ScenarioError ("unknown op '" + op + "'");
            }
        }
        catch (const ScenarioError& e)
        {
            return Outcome::error (where + ": " + e.message());
        }

        return writeObservations (scenario, getPrefix(), observed, sink);
    }

private:
    juce::FlacAudioFormat format;

    juce::var write (const juce::var& step)
    {
        const auto sampleRate = fields::asInt (step["sample_rate"], "sample_rate", 1);
        const auto numChannels = (int) fields::asInteger (step["channels"], "channels", 1, 8);
        const auto bits = (int) fields::asInteger (step["bits"], "bits", 1, 24);
        const auto frames = (int) fields::asInteger (step["frames"], "frames", 1, 1 << 17);
        const auto quality = fields::asInt (step["quality"], "quality", 0);

        auto record = makeObject();
        set (record, "op", "write");
        for (const auto* key : { "sample_rate", "channels", "bits", "frames", "quality" })
            set (record, key, step[key]);

        const bool listed = quality < format.getQualityOptions().size();
        set (record, "quality_supported", listed);
        if (! listed)
            return record;

        const auto written = writeChannels (format,
                                            juce::AudioFormatWriterOptions().withSampleRate (sampleRate)
                                                                            .withNumChannels (numChannels)
                                                                            .withBitsPerSample (bits)
                                                                            .withQualityOptionIndex (quality),
                                            makeRamp (numChannels, bits, frames));
        set (record, "writer_created", written.writerCreated);
        if (written.writerCreated)
        {
            set (record, "write_ok", written.writeOk);
            set (record, "read", describeWholeFile (OpenedFile (format, written.bytes)));
        }
        return record;
    }
};
} // namespace

std::unique_ptr<ScenarioKind> makeFlacFormatKind()
{
    return std::make_unique<FlacFormatKind>();
}
} // namespace oracle
