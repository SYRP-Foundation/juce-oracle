// SPDX-License-Identifier: AGPL-3.0-only
// Scenario kind "formats/opus": decodes Opus files that sit beside the scenario, and writes the schema's tone
// with OpusAudioFormat and decodes it again.
#include "AudioFiles.h"
#include "ScenarioKind.h"

#include <cmath>

namespace oracle
{
namespace
{
/** The tone every Opus scenario uses; the formula is in SYRP's scenario schema. */
Channels makeTone (int numChannels, int sampleRate, int frames)
{
    Channels channels ((size_t) numChannels);
    for (int c = 0; c < numChannels; ++c)
        for (juce::int64 j = 0; j < frames; ++j)
        {
            const auto i = j * 48000 / sampleRate;
            channels[(size_t) c].push_back ((float) (0.5 * std::sin (juce::MathConstants<double>::twoPi * (300 + 100 * c) * (double) i / 48000.0)));
        }
    return channels;
}

class OpusFormatKind final : public ScenarioKind
{
public:
    juce::String getPrefix() const override      { return "formats/opus"; }
    juce::String getDescription() const override { return "OpusAudioFormat: decoded samples and properties of given and written files"; }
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
                    observed.add (readFileBeside (format, ".opus", steps[i], scenarioFile.getParentDirectory()));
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
    juce::OpusAudioFormat format;

    juce::var write (const juce::var& step)
    {
        const auto sampleRate = fields::asInt (step["sample_rate"], "sample_rate", 1);
        const auto numChannels = (int) fields::asInteger (step["channels"], "channels", 1, 8);
        const auto frames = (int) fields::asInteger (step["frames"], "frames", 1, 1 << 17);
        const auto quality = fields::asInt (step["quality"], "quality", 0);

        auto record = makeObject();
        set (record, "op", "write");
        for (const auto* key : { "sample_rate", "channels", "frames", "quality" })
            set (record, key, step[key]);

        set (record, "sample_rate_listed", format.getPossibleSampleRates().contains (sampleRate));
        const auto qualities = format.getQualityOptions();
        const bool listed = quality < qualities.size();
        set (record, "quality_supported", listed);
        if (! listed)
            return record;
        set (record, "quality_name", qualities[quality]);

        // The scenario names no bit depth: the first one JUCE lists is used, and recorded.
        const auto depths = format.getPossibleBitDepths();
        if (depths.isEmpty())
            throw ScenarioError ("JUCE lists no bit depth for Opus");
        set (record, "bits_per_sample", depths[0]);

        const auto written = writeChannels (format,
                                            juce::AudioFormatWriterOptions().withSampleRate (sampleRate)
                                                                            .withNumChannels (numChannels)
                                                                            .withBitsPerSample (depths[0])
                                                                            .withQualityOptionIndex (quality),
                                            makeTone (numChannels, sampleRate, frames));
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

std::unique_ptr<ScenarioKind> makeOpusFormatKind()
{
    return std::make_unique<OpusFormatKind>();
}
} // namespace oracle
