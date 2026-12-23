// SPDX-License-Identifier: AGPL-3.0-only
// Going through a scenario's "steps", and finding answers that came from uninitialised memory.
#pragma once

#include "Fields.h"
#include "MemoryFill.h"
#include "ScenarioKind.h"

namespace oracle
{
/** Runs each step with runStep (op, step, record), which adds to a record that starts as a copy of the step, and
    writes the records as the result. */
template <typename RunStep>
Outcome runSteps (const juce::var& scenario, const juce::String& kind, OutputSink& sink, RunStep&& runStep)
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
            auto record = makeObject();
            for (const auto& field : fields::asObject (steps[i], "step"))
                set (record, field.name.toString(), field.value);
            runStep (op, steps[i], record);
            observed.add (record);
        }
    }
    catch (const ScenarioError& e)
    {
        return Outcome::error (where + ": " + e.message());
    }

    return writeObservations (scenario, kind, observed, sink);
}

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
} // namespace oracle
