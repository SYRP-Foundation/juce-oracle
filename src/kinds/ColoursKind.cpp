// SPDX-License-Identifier: AGPL-3.0-only
// Scenario kind "gfx/colours": looks colour names up with Colours::findColourForName.
#include "Fields.h"
#include "ScenarioKind.h"

#include <juce_graphics/juce_graphics.h>

namespace oracle
{
namespace
{
juce::var lookUp (const juce::String& name)
{
    // An unknown name gives the default back, so two defaults tell it apart from a colour equal to one of them.
    const auto colour = juce::Colours::findColourForName (name, juce::Colour (0x00000000));
    const auto withOtherDefault = juce::Colours::findColourForName (name, juce::Colour (0xffffffff));

    auto record = makeObject();
    set (record, "name", name);
    set (record, "argb", juce::String::toHexString ((int) colour.getARGB()).paddedLeft ('0', 8));
    set (record, "found", colour == withOtherDefault);
    return record;
}

class ColoursKind final : public ScenarioKind
{
public:
    juce::String getPrefix() const override      { return "gfx/colours"; }
    juce::String getDescription() const override { return "Colours::findColourForName: the colour of each name"; }
    juce::StringArray getOutputs() const override { return { "result.json" }; }

    Outcome run (const juce::var& scenario, const juce::File&, OutputSink& sink) override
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
                if (op != "colour_for_name")
                    throw ScenarioError ("unknown op '" + op + "'");

                for (const auto& name : namesFor (scenario, steps[i]))
                    observed.add (lookUp (name));
            }
        }
        catch (const ScenarioError& e)
        {
            return Outcome::error (where + ": " + e.message());
        }

        return writeObservations (scenario, getPrefix(), observed, sink);
    }

private:
    /** A step names one colour in "args", or with "each" the scenario's list to go through. */
    static juce::StringArray namesFor (const juce::var& scenario, const juce::var& step)
    {
        juce::StringArray names;
        if (step.hasProperty ("each"))
        {
            const auto list = fields::asString (step["each"], "each");
            for (const auto& name : fields::asArray (scenario[juce::Identifier (list)], list))
                names.add (fields::asString (name, list + " entry"));
            return names;
        }

        const auto args = fields::asArray (step["args"], "args");
        if (args.size() != 1)
            throw ScenarioError ("args must hold one name");
        names.add (fields::asString (args[0], "args[0]"));
        return names;
    }
};
} // namespace

std::unique_ptr<ScenarioKind> makeColoursKind() { return std::make_unique<ColoursKind>(); }
} // namespace oracle
