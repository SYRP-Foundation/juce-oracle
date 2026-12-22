// SPDX-License-Identifier: AGPL-3.0-only
// Scenario kind "maths/big_integer": runs each step on juce::BigInteger and records what it returns.
// Written against the public BigInteger API and its documentation only.
#include "Fields.h"
#include "Runner.h"
#include "ScenarioKind.h"

#include <functional>
#include <iostream>
#include <map>

namespace oracle
{
namespace
{
using juce::BigInteger;

juce::var hex (const BigInteger& n)
{
    return n.toString (16).toLowerCase();
}

/** The arguments of one step, read by position. */
class Args
{
public:
    Args (const std::map<juce::String, BigInteger>& valuesIn, juce::Array<juce::var> argsIn)
        : values (valuesIn), args (std::move (argsIn)) {}

    int size() const { return args.size(); }

    BigInteger big (int i) const
    {
        const auto name = fields::asString (args[i], label (i));
        const auto it = values.find (name);
        if (it == values.end())
            throw ScenarioError (label (i) + ": unknown value '" + name + "'");
        return it->second;
    }

    int integer (int i) const   { return fields::asInt (args[i], label (i)); }
    bool boolean (int i) const  { return fields::asBool (args[i], label (i)); }

    juce::uint32 word (int i) const
    {
        return (juce::uint32) fields::asInteger (args[i], label (i), 0, std::numeric_limits<juce::uint32>::max());
    }

    int base (int i) const
    {
        const auto b = integer (i);
        if (b != 2 && b != 8 && b != 10 && b != 16)
            throw ScenarioError (label (i) + ": base must be 2, 8, 10 or 16");
        return b;
    }

    juce::var literal (int i) const { return args[i]["literal"]; }

    static juce::String label (int i) { return "args[" + juce::String (i) + "]"; }

private:
    const std::map<juce::String, BigInteger>& values;
    const juce::Array<juce::var> args;
};

struct Op
{
    int numArgs;
    std::function<juce::var (const Args&)> run;
};

/** An op that changes its target: works on a copy of the first argument and records the copy. */
Op mutating (int numArgs, std::function<void (BigInteger&, const Args&)> change)
{
    return { numArgs, [change = std::move (change)] (const Args& a)
    {
        auto target = a.big (0);
        change (target, a);
        return hex (target);
    } };
}

const std::map<juce::String, Op>& ops()
{
    static const std::map<juce::String, Op> table
    {
        { "add",        { 2, [] (const Args& a) { return hex (a.big (0) + a.big (1)); } } },
        { "subtract",   { 2, [] (const Args& a) { return hex (a.big (0) - a.big (1)); } } },
        { "multiply",   { 2, [] (const Args& a) { return hex (a.big (0) * a.big (1)); } } },
        { "divide",     { 2, [] (const Args& a) { return hex (a.big (0) / a.big (1)); } } },
        { "modulo",     { 2, [] (const Args& a) { return hex (a.big (0) % a.big (1)); } } },
        { "bitwiseAnd", { 2, [] (const Args& a) { return hex (a.big (0) & a.big (1)); } } },
        { "bitwiseOr",  { 2, [] (const Args& a) { return hex (a.big (0) | a.big (1)); } } },
        { "bitwiseXor", { 2, [] (const Args& a) { return hex (a.big (0) ^ a.big (1)); } } },
        { "shiftLeft",  { 2, [] (const Args& a) { return hex (a.big (0) << a.integer (1)); } } },
        { "shiftRight", { 2, [] (const Args& a) { return hex (a.big (0) >> a.integer (1)); } } },
        { "divideBy",   { 2, [] (const Args& a) -> juce::var
            {
                auto quotient = a.big (0);
                BigInteger remainder;
                quotient.divideBy (a.big (1), remainder);
                return juce::Array<juce::var> { hex (quotient), hex (remainder) };
            } } },
        { "compare",    { 2, [] (const Args& a) -> juce::var
            {
                const auto c = a.big (0).compare (a.big (1));
                return c < 0 ? -1 : (c > 0 ? 1 : 0);
            } } },

        { "isZero",     { 1, [] (const Args& a) -> juce::var { return a.big (0).isZero(); } } },
        { "isOne",      { 1, [] (const Args& a) -> juce::var { return a.big (0).isOne(); } } },
        { "isNegative", { 1, [] (const Args& a) -> juce::var { return a.big (0).isNegative(); } } },
        { "toInt64",    { 1, [] (const Args& a) -> juce::var { return a.big (0).toInt64(); } } },
        { "negate",      mutating (1, [] (BigInteger& n, const Args&)   { n.negate(); }) },
        { "setNegative", mutating (2, [] (BigInteger& n, const Args& a) { n.setNegative (a.boolean (1)); }) },

        { "getBit",               { 2, [] (const Args& a) -> juce::var { return a.big (0)[a.integer (1)]; } } },
        { "getHighestBit",        { 1, [] (const Args& a) -> juce::var { return a.big (0).getHighestBit(); } } },
        { "countNumberOfSetBits", { 1, [] (const Args& a) -> juce::var { return a.big (0).countNumberOfSetBits(); } } },
        { "findNextSetBit",       { 2, [] (const Args& a) -> juce::var { return a.big (0).findNextSetBit (a.integer (1)); } } },
        { "findNextClearBit",     { 2, [] (const Args& a) -> juce::var { return a.big (0).findNextClearBit (a.integer (1)); } } },
        { "getBitRange",          { 3, [] (const Args& a) { return hex (a.big (0).getBitRange (a.integer (1), a.integer (2))); } } },
        { "getBitRangeAsInt",     { 3, [] (const Args& a) -> juce::var
            {
                return (juce::int64) a.big (0).getBitRangeAsInt (a.integer (1), a.integer (2));
            } } },
        { "setBit",    mutating (3, [] (BigInteger& n, const Args& a) { n.setBit (a.integer (1), a.boolean (2)); }) },
        { "clearBit",  mutating (2, [] (BigInteger& n, const Args& a) { n.clearBit (a.integer (1)); }) },
        // BigInteger has no flip member: set the bit to the opposite of what it reads as.
        { "flipBit",   mutating (2, [] (BigInteger& n, const Args& a) { n.setBit (a.integer (1), ! n[a.integer (1)]); }) },
        { "setRange",  mutating (4, [] (BigInteger& n, const Args& a) { n.setRange (a.integer (1), a.integer (2), a.boolean (3)); }) },
        { "insertBit", mutating (3, [] (BigInteger& n, const Args& a) { n.insertBit (a.integer (1), a.boolean (2)); }) },
        { "setBitRangeAsInt", mutating (4, [] (BigInteger& n, const Args& a)
            {
                n.setBitRangeAsInt (a.integer (1), a.integer (2), a.word (3));
            }) },

        { "toString",      { 3, [] (const Args& a) -> juce::var { return a.big (0).toString (a.base (1), a.integer (2)); } } },
        { "toMemoryBlock", { 1, [] (const Args& a) -> juce::var { return toHex (a.big (0).toMemoryBlock()); } } },
        { "parseString",   { 2, [] (const Args& a)
            {
                BigInteger n;
                n.parseString (fields::asString (a.literal (0), Args::label (0) + ".literal"), a.base (1));
                return hex (n);
            } } },
        { "loadFromMemoryBlock", { 1, [] (const Args& a)
            {
                BigInteger n;
                n.loadFromMemoryBlock (fields::asHexBytes (a.literal (0), Args::label (0) + ".literal"));
                return hex (n);
            } } },

        { "exponentModulo", mutating (3, [] (BigInteger& n, const Args& a) { n.exponentModulo (a.big (1), a.big (2)); }) },
        { "inverseModulo",  mutating (2, [] (BigInteger& n, const Args& a) { n.inverseModulo (a.big (1)); }) },
        { "findGreatestCommonDivisor", { 2, [] (const Args& a) { return hex (a.big (0).findGreatestCommonDivisor (a.big (1))); } } },
    };
    return table;
}

using Values = std::map<juce::String, BigInteger>;

Values readValues (const juce::var& scenario)
{
    Values values;
    for (const auto& v : fields::asObject (scenario["values"], "values"))
    {
        const auto name = v.name.toString();
        const auto base = fields::asInt (v.value["base"], name + ".base");
        if (base != 2 && base != 8 && base != 10 && base != 16)
            throw ScenarioError (name + ".base must be 2, 8, 10 or 16");
        const auto text = fields::asString (v.value["text"], name + ".text");

        // Set the sign apart from the digits: parseString misreads negative numbers of two or more
        // digits, and the operands must be the numbers the scenario wrote.
        values[name].parseString (text.trimCharactersAtStart ("-"), base);
        values[name].setNegative (text.startsWithChar ('-'));
    }
    return values;
}

struct Step
{
    juce::String name;
    const Op* op;
    Args args;
};

Step readStep (const juce::var& step, const Values& values)
{
    const auto name = fields::asString (step["op"], "op");
    const auto op = ops().find (name);
    if (op == ops().end())
        throw ScenarioError ("unknown op '" + name + "'");

    Args args (values, fields::asArray (step["args"], "args"));
    if (args.size() != op->second.numArgs)
        throw ScenarioError (name + " takes " + juce::String (op->second.numArgs) + " argument(s)");
    return { name, &op->second, args };
}

/** The number-theory members loop until the operands meet, and for some operands JUCE never gets there.
    They run in a child process that is killed at the time limit. */
bool mayNotReturn (const juce::String& op)
{
    return op == "exponentModulo" || op == "inverseModulo" || op == "findGreatestCommonDivisor";
}

/** Far above the slowest step known to finish (about 15 s), so every platform gives the same answer. */
juce::uint32 stepTimeLimitMs()
{
    // The variable is for the harness's own tests, which should not wait for the real limit.
    const auto shortened = juce::SystemStats::getEnvironmentVariable ("JUCE_ORACLE_TEST_STEP_LIMIT_MS", {}).getIntValue();
    return shortened > 0 ? (juce::uint32) shortened : 90000u;
}

class ChildStep
{
public:
    ChildStep (const juce::File& scenarioFile, int index)
    {
        const auto exe = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
        if (! process.start (juce::StringArray { exe.getFullPathName(), "big-integer-step",
                                                 scenarioFile.getFullPathName(), juce::String (index) },
                             juce::ChildProcess::wantStdOut))
            throw ScenarioError ("cannot start a child process");
    }

    ~ChildStep()
    {
        if (process.isRunning())
            process.kill();
    }

    /** Puts "result" in the record, or "timed_out": true. */
    void finish (juce::var& record)
    {
        const auto limit = stepTimeLimitMs();
        const auto elapsed = juce::Time::getMillisecondCounter() - started;
        if (! process.waitForProcessToFinish (elapsed < limit ? (int) (limit - elapsed) : 0))
        {
            process.kill();
            set (record, "timed_out", true);
            return;
        }

        juce::var answer;
        if (juce::JSON::parse (process.readAllProcessOutput(), answer).failed() || ! has (answer, "result"))
            throw ScenarioError ("the child process gave no result");
        set (record, "result", answer["result"]);
    }

private:
    juce::ChildProcess process;
    juce::uint32 started = juce::Time::getMillisecondCounter();
};

class BigIntegerKind final : public ScenarioKind
{
public:
    juce::String getPrefix() const override      { return "maths/big_integer"; }
    juce::String getDescription() const override { return "BigInteger operations: the result of every step, in order"; }
    juce::StringArray getOutputs() const override { return { "result.json" }; }

    Outcome run (const juce::var& scenario, const juce::File& scenarioFile, OutputSink& sink) override
    {
        juce::Array<juce::var> observed;
        juce::String where = "values";

        try
        {
            const auto values = readValues (scenario);
            std::map<int, std::unique_ptr<ChildStep>> children;

            where = "steps";
            const auto steps = fields::asArray (scenario["steps"], "steps");
            for (int i = 0; i < steps.size(); ++i)
            {
                where = "steps[" + juce::String (i) + "]";
                const auto step = readStep (steps[i], values);

                auto record = makeObject();
                set (record, "op", step.name);
                set (record, "args", steps[i]["args"]);
                if (mayNotReturn (step.name))
                    children[i] = std::make_unique<ChildStep> (scenarioFile, i);
                else
                    set (record, "result", step.op->run (step.args));
                observed.add (record);
            }

            for (auto& [i, child] : children)
            {
                where = "steps[" + juce::String (i) + "]";
                child->finish (observed.getReference (i));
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

std::unique_ptr<ScenarioKind> makeBigIntegerKind()
{
    return std::make_unique<BigIntegerKind>();
}

int runBigIntegerStep (const juce::File& scenarioFile, int stepIndex)
{
    try
    {
        juce::var scenario;
        if (const auto parsed = readJsonFile (scenarioFile, scenario); parsed.failed())
            throw ScenarioError (parsed.getErrorMessage());

        const auto values = readValues (scenario);
        const auto step = readStep (scenario["steps"][stepIndex], values);
        auto answer = makeObject();
        set (answer, "result", step.op->run (step.args));
        std::cout << toCanonicalJson (answer) << std::flush;
        return exitOk;
    }
    catch (const ScenarioError& e)
    {
        std::cerr << "juce-oracle: " << e.message() << std::endl;
        return exitScenarioError;
    }
}
} // namespace oracle
