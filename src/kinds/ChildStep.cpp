// SPDX-License-Identifier: AGPL-3.0-only
#include "ChildStep.h"

#include "Fields.h"

namespace oracle
{
namespace
{
juce::uint32 withTestLimit (juce::uint32 limit)
{
    // The variable is for the harness's own tests, which should not wait for the real limit.
    const auto shortened = juce::SystemStats::getEnvironmentVariable ("JUCE_ORACLE_TEST_STEP_LIMIT_MS", {}).getIntValue();
    return shortened > 0 ? (juce::uint32) shortened : limit;
}

juce::var flag (const juce::String& name)
{
    auto o = makeObject();
    set (o, name, true);
    return o;
}
} // namespace

ChildStep::ChildStep (juce::StringArray arguments, juce::uint32 timeLimitMs)
    : limit (withTestLimit (timeLimitMs))
{
    arguments.insert (0, juce::File::getSpecialLocation (juce::File::currentExecutableFile).getFullPathName());
    if (! process.start (arguments, juce::ChildProcess::wantStdOut))
        throw ScenarioError ("cannot start a child process");
}

ChildStep::~ChildStep()
{
    if (process.isRunning())
        process.kill();
}

juce::var ChildStep::finish()
{
    const auto elapsed = juce::Time::getMillisecondCounter() - started;
    if (! process.waitForProcessToFinish (elapsed < limit ? (int) (limit - elapsed) : 0))
    {
        process.kill();
        return flag ("timed_out");
    }

    juce::var answer;
    if (juce::JSON::parse (process.readAllProcessOutput(), answer).failed() || answer.getDynamicObject() == nullptr)
    {
        auto crashed = flag ("crashed");
        set (crashed, "exit_code", (int) process.getExitCode());
        return crashed;
    }
    return answer;
}
} // namespace oracle
