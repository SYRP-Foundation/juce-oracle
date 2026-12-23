// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "OutputSink.h"

#include <memory>
#include <vector>

namespace oracle
{
/** What happened when a scenario ran. */
struct Outcome
{
    enum class Status
    {
        pass,        // ran, and JUCE agreed with the scenario's expect block (or it has none)
        fail,        // ran, and JUCE disagreed with the expect block: an observation, not a harness bug
        error,       // the scenario could not be run (malformed, unknown op, output not writable...)
        unsupported  // no registered kind handles this scenario
    };

    Status status = Status::error;
    juce::String message;

    static Outcome pass (juce::String m = {}) { return { Status::pass, std::move (m) }; }
    static Outcome fail (juce::String m)      { return { Status::fail, std::move (m) }; }
    static Outcome error (juce::String m)     { return { Status::error, std::move (m) }; }
};

juce::String toString (Outcome::Status);

/** A family of scenarios, identified by a scenario-id prefix such as "state/value_tree/listener".
    A kind reads the scenario JSON, drives JUCE through its public API, and writes its observations
    with the OutputSink. To add one, see README.md ("Adding a scenario kind"). */
class ScenarioKind
{
public:
    virtual ~ScenarioKind() = default;

    /** The scenario-id prefix this kind handles, without a trailing slash. */
    virtual juce::String getPrefix() const = 0;

    /** One line for `juce-oracle kinds`. */
    virtual juce::String getDescription() const = 0;

    /** The output files this kind writes for each scenario, for `juce-oracle kinds`. */
    virtual juce::StringArray getOutputs() const = 0;

    /** scenarioFile is where the scenario was read from, for kinds that need files beside it. */
    virtual Outcome run (const juce::var& scenario, const juce::File& scenarioFile, OutputSink& sink) = 0;
};

/** Every kind the oracle knows. Registration is one line in ScenarioKind.cpp. */
std::vector<std::unique_ptr<ScenarioKind>> makeAllKinds();

/** Finds the kind for a scenario: the one named by an explicit "kind" field if present, otherwise
    the kind with the longest prefix that matches the id at a '/' boundary. Null if none. */
ScenarioKind* findKind (const std::vector<std::unique_ptr<ScenarioKind>>& kinds,
                        const juce::String& scenarioId,
                        const juce::String& explicitKind);

/** For kinds that only observe: writes result.json with the scenario id, kind, JUCE tag and the records
    in "observed", then compares nothing and passes. */
Outcome writeObservations (const juce::var& scenario, const juce::String& kind,
                           const juce::Array<juce::var>& observed, OutputSink& sink,
                           OutputStability stability = OutputStability::fixed);

// Factories, one per kind (each defined next to its kind).
std::unique_ptr<ScenarioKind> makeValueTreeListenerKind();
std::unique_ptr<ScenarioKind> makeSelfTestKind();
std::unique_ptr<ScenarioKind> makeBigIntegerKind();

/** Runs one step of a "maths/big_integer" scenario and prints { "result": ... }. The kind runs steps that
    may never return through this, in a child process it can kill. Returns an exit code. */
int runBigIntegerStep (const juce::File& scenarioFile, int stepIndex);

std::unique_ptr<ScenarioKind> makeWavFormatKind();
std::unique_ptr<ScenarioKind> makeAiffFormatKind();
std::unique_ptr<ScenarioKind> makeFlacFormatKind();
std::unique_ptr<ScenarioKind> makeMp3FormatKind();
std::unique_ptr<ScenarioKind> makeOpusFormatKind();
std::unique_ptr<ScenarioKind> makeOggFormatKind();
std::unique_ptr<ScenarioKind> makeFormatManagerKind();
std::unique_ptr<ScenarioKind> makeSamplerKind();
std::unique_ptr<ScenarioKind> makeMidiFileKind();
std::unique_ptr<ScenarioKind> makeUmpKind();
std::unique_ptr<ScenarioKind> makeBlowFishKind();
std::unique_ptr<ScenarioKind> makeRsaKeyKind();
std::unique_ptr<ScenarioKind> makeKeyFileKind();
std::unique_ptr<ScenarioKind> makeColoursKind();
std::unique_ptr<ScenarioKind> makeImagesKind();
std::unique_ptr<ScenarioKind> makePathsKind();
std::unique_ptr<ScenarioKind> makeRenderKind();
std::unique_ptr<ScenarioKind> makePluginListKind();
std::unique_ptr<ScenarioKind> makeMidiCollectorKind();
std::unique_ptr<ScenarioKind> makePlaybackKind();
std::unique_ptr<ScenarioKind> makeDeviceStateKind();
std::unique_ptr<ScenarioKind> makeStateFormatsKind();

/** Observes one "state/formats" step, read from a file holding { "step", "source", "fill", "first" }, and keeps
    the answer file up to date after each part. The kind runs every step through this, in a child process. */
int runStateFormatStep (const juce::File& requestFile, const juce::File& answerFile);

/** Makes one "gfx/paths" stroke, read from a file holding { "calls", "stroke", "scale" }, and prints its lines. The
    kind makes strokes that may never return through this, in a child process. Returns an exit code. */
int runPathStrokeStep (const juce::File& requestFile);

/** Runs one "unlock/key_file" step, read from a file holding { "step", "text" }, and prints what it gave.
    The kind runs every step through this, in a child process. Returns an exit code. */
int runKeyFileStep (const juce::File& requestFile);
} // namespace oracle
