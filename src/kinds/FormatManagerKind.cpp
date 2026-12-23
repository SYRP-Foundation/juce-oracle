// SPDX-License-Identifier: AGPL-3.0-only
// Scenario kind "formats/manager": which format AudioFormatManager picks for a file or stream, and what an
// AudioSubsectionReader reads.
#include "AudioFiles.h"
#include "Hashing.h"
#include "InputFiles.h"
#include "ScenarioKind.h"
#include "Steps.h"

namespace oracle
{
namespace
{
using ReaderPointer = std::unique_ptr<juce::AudioFormatReader>;

class FormatManagerKind final : public ScenarioKind
{
public:
    juce::String getPrefix() const override      { return "formats/manager"; }
    juce::String getDescription() const override { return "AudioFormatManager::createReaderFor by path or stream, and AudioSubsectionReader"; }
    juce::StringArray getOutputs() const override { return { "result.json" }; }

    Outcome run (const juce::var& scenario, const juce::File& scenarioFile, OutputSink& sink) override
    {
        juce::AudioFormatManager manager;
        manager.registerBasicFormats();

        return runSteps (scenario, getPrefix(), sink, [&] (const juce::String& op, const juce::var& step, juce::var& record)
        {
            const auto input = findInput (step, scenarioFile.getParentDirectory());
            set (record, "file_sha256", sha256Hex (loadInput (input)));

            if (op == "open")
            {
                const auto via = fields::asString (step["via"], "via");
                if (via != "path" && via != "stream")
                    throw ScenarioError ("via must be path or stream");

                const OpenedFile file ([&]
                {
                    return ReaderPointer (via == "path" ? manager.createReaderFor (input)
                                                        : manager.createReaderFor (input.createInputStream()));
                });
                if (file.isOpen())
                    set (record, "format_name", file.readers[0]->getFormatName());
                set (record, "read", describeReader (file));
            }
            else if (op == "subsection")
            {
                const auto start = fields::asInt (step["start"], "start", 0);
                const auto length = fields::asInt (step["length"], "length", 0);

                const OpenedFile section ([&]() -> ReaderPointer
                {
                    if (auto* source = manager.createReaderFor (input))
                        return std::make_unique<juce::AudioSubsectionReader> (source, start, length, true);
                    return {};
                });
                if (! section.isOpen())
                    throw ScenarioError ("JUCE cannot open " + step["file"].toString());

                auto read = describeReader (section);
                set (read, "ranges", readRanges (section, step["ranges"]));
                set (record, "read", read);
            }
            else
                throw ScenarioError ("unknown op '" + op + "'");
        });
    }
};
} // namespace

std::unique_ptr<ScenarioKind> makeFormatManagerKind() { return std::make_unique<FormatManagerKind>(); }
} // namespace oracle
