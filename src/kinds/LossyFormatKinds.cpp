// SPDX-License-Identifier: AGPL-3.0-only
// Scenario kinds "formats/opus" and "formats/ogg": decode files that sit beside the scenario, and write the
// schema's tone with JUCE's writer and decode it again.
#include "AudioFiles.h"
#include "ScenarioKind.h"

#include <cmath>

namespace oracle
{
namespace
{
/** What differs between the two formats' scenarios. */
struct LossyFormat
{
    juce::String name;      // of the scenario prefix and the file extension
    juce::String className; // for the description
    std::unique_ptr<juce::AudioFormat> format;
    double (*phase) (int channel, juce::int64 frame, int sampleRate); // of the tone, in turns
    bool keepsWrittenFiles; // the scenario has SYRP decode the files that JUCE wrote
};

double opusPhase (int channel, juce::int64 frame, int sampleRate)
{
    return (300 + 100 * channel) * (double) (frame * 48000 / sampleRate) / 48000.0;
}

double oggPhase (int channel, juce::int64 frame, int sampleRate)
{
    return 1000.0 * (channel + 1) * (double) frame / sampleRate;
}

class LossyFormatKind final : public ScenarioKind
{
public:
    explicit LossyFormatKind (LossyFormat f) : lossy (std::move (f)) {}

    juce::String getPrefix() const override      { return "formats/" + lossy.name; }
    juce::String getDescription() const override { return lossy.className + ": decoded samples and properties of given and written files"; }

    juce::StringArray getOutputs() const override
    {
        juce::StringArray outputs { "result.json" };
        if (lossy.keepsWrittenFiles)
            outputs.add ("written_<step>." + lossy.name);
        return outputs;
    }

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
                    observed.add (readFileBeside (*lossy.format, "." + lossy.name, steps[i], scenarioFile.getParentDirectory()));
                else if (op == "write")
                    observed.add (write (steps[i], i, sink));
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
    LossyFormat lossy;

    Channels makeTone (int numChannels, int sampleRate, int frames) const
    {
        Channels channels ((size_t) numChannels);
        for (int c = 0; c < numChannels; ++c)
            for (juce::int64 i = 0; i < frames; ++i)
                channels[(size_t) c].push_back ((float) (0.5 * std::sin (juce::MathConstants<double>::twoPi * lossy.phase (c, i, sampleRate))));
        return channels;
    }

    juce::var write (const juce::var& step, int index, OutputSink& sink)
    {
        const auto sampleRate = fields::asInt (step["sample_rate"], "sample_rate", 1);
        const auto numChannels = (int) fields::asInteger (step["channels"], "channels", 1, 8);
        const auto frames = (int) fields::asInteger (step["frames"], "frames", 1, 1 << 17);
        const auto quality = fields::asInt (step["quality"], "quality", 0);
        auto& format = *lossy.format;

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
            throw ScenarioError ("JUCE lists no bit depth");
        set (record, "bits_per_sample", depths[0]);

        const auto written = writeChannels (format,
                                            juce::AudioFormatWriterOptions().withSampleRate (sampleRate)
                                                                            .withNumChannels (numChannels)
                                                                            .withBitsPerSample (depths[0])
                                                                            .withQualityOptionIndex (quality),
                                            makeTone (numChannels, sampleRate, frames));
        set (record, "writer_created", written.writerCreated);
        if (! written.writerCreated)
            return record;

        set (record, "write_ok", written.writeOk);
        if (lossy.keepsWrittenFiles)
        {
            // JUCE puts a random stream number in each file, so its bytes differ from run to run.
            const auto name = "written_" + juce::String (index) + "." + lossy.name;
            if (! sink.writeBytes (name, written.bytes, OutputStability::variesByRun))
                throw ScenarioError (sink.getLastError());
            set (record, "written_file", name);
        }
        set (record, "read", describeWholeFile (OpenedFile (format, written.bytes)));
        return record;
    }
};
} // namespace

std::unique_ptr<ScenarioKind> makeOpusFormatKind()
{
    return std::make_unique<LossyFormatKind> (LossyFormat { "opus", "OpusAudioFormat", std::make_unique<juce::OpusAudioFormat>(), opusPhase, false });
}

std::unique_ptr<ScenarioKind> makeOggFormatKind()
{
    return std::make_unique<LossyFormatKind> (LossyFormat { "ogg", "OggVorbisAudioFormat", std::make_unique<juce::OggVorbisAudioFormat>(), oggPhase, true });
}
} // namespace oracle
