// SPDX-License-Identifier: AGPL-3.0-only
// Runs one step of a scenario in a child process, for JUCE calls that may never return or may crash.
#pragma once

#include <juce_core/juce_core.h>

namespace oracle
{
/** Starts this program again with an internal command (see Main.cpp) that prints one JSON object. */
class ChildStep
{
public:
    /** Throws ScenarioError when the process cannot be started. */
    explicit ChildStep (juce::StringArray arguments, juce::uint32 timeLimitMs = 90000);
    ~ChildStep();

    /** Waits for the object the child printed. Gives { "timed_out": true } when the time limit passed first
        (the child is killed), and { "crashed": true, "exit_code" } when the child ended without printing one. */
    juce::var finish();

private:
    juce::ChildProcess process;
    juce::uint32 limit;
    juce::uint32 started = juce::Time::getMillisecondCounter();
};
} // namespace oracle
