// SPDX-License-Identifier: AGPL-3.0-only
// Scenario kind "formats/mp3": decodes MP3 files that sit beside the scenario. JUCE's class only reads.
#include "AudioFiles.h"
#include "ScenarioKind.h"

namespace oracle
{
namespace
{
class Mp3FormatKind final : public ScenarioKind
{
public:
    juce::String getPrefix() const override      { return "formats/mp3"; }
    juce::String getDescription() const override { return "MP3AudioFormat: decoded samples and properties of given files"; }
    juce::StringArray getOutputs() const override { return { "result.json" }; }

    Outcome run (const juce::var& scenario, const juce::File& scenarioFile, OutputSink& sink) override
    {
        juce::Array<juce::var> observed;
        juce::String where = "steps";

        try
        {
            juce::MP3AudioFormat format;
            const auto steps = fields::asArray (scenario["steps"], "steps");
            for (int i = 0; i < steps.size(); ++i)
            {
                where = "steps[" + juce::String (i) + "]";
                if (const auto op = fields::asString (steps[i]["op"], "op"); op != "read")
                    throw ScenarioError ("unknown op '" + op + "'");
                observed.add (readFileBeside (format, ".mp3", steps[i], scenarioFile.getParentDirectory()));
            }
        }
        catch (const ScenarioError& e)
        {
            return Outcome::error (where + ": " + e.message());
        }

        return writeObservations (scenario, getPrefix(), observed, sink);
    }
};
} // namespace

std::unique_ptr<ScenarioKind> makeMp3FormatKind()
{
    return std::make_unique<Mp3FormatKind>();
}
} // namespace oracle
