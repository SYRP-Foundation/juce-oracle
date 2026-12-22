// SPDX-License-Identifier: AGPL-3.0-only
// Scenario kind "unlock/key_file": the text KeyGeneration returns, and what OnlineUnlockStatus does with
// key-file texts. Written against the public API and its documentation only.
#include "ChildStep.h"
#include "Fields.h"
#include "Runner.h"
#include "ScenarioKind.h"

#include <juce_product_unlocking/juce_product_unlocking.h>

#include <iostream>
#include <map>

namespace oracle
{
namespace
{
/** An unlock status with a fixed product, key and machine, which notes the product ids it is asked about. */
class RecordingStatus final : public juce::OnlineUnlockStatus
{
public:
    explicit RecordingStatus (const juce::var& step)
        : productId (fields::asString (step["product_id"], "product_id")),
          publicKey (fields::asString (step["public_key"], "public_key"))
    {
        for (const auto& id : fields::asArray (step["machine_ids"], "machine_ids"))
            machineIds.add (fields::asString (id, "machine_ids"));
    }

    juce::String getProductID() override                 { return productId; }
    juce::RSAKey getPublicKey() override                 { return publicKey; }
    juce::StringArray getLocalMachineIDs() override      { return machineIds; }
    juce::String getState() override                     { return {}; }
    void saveState (const juce::String&) override        {}
    juce::String getWebsiteName() override               { return {}; }
    juce::URL getServerAuthenticationURL() override      { return {}; }
    juce::String readReplyFromWebserver (const juce::String&, const juce::String&) override { return {}; }

    bool doesProductIDMatch (const juce::String& returnedId) override
    {
        idsAskedAbout.add (returnedId);
        return returnedId == productId;
    }

    juce::Array<juce::var> idsAskedAbout;

private:
    juce::String productId;
    juce::RSAKey publicKey;
    juce::StringArray machineIds;
};

juce::var generate (const juce::var& step)
{
    const auto text = [&] (const char* name) { return fields::asString (step[name], name); };
    const auto appName = text ("app_name"), email = text ("user_email"), user = text ("user_name"),
               machines = text ("machine_numbers");
    const juce::RSAKey key (text ("private_key"));
    const auto expiry = has (step, "expiry_ms")
                          ? fields::asInteger (step["expiry_ms"], "expiry_ms", std::numeric_limits<juce::int64>::min(),
                                               std::numeric_limits<juce::int64>::max())
                          : 0;

    const auto before = juce::Time::currentTimeMillis();
    const auto generated = has (step, "expiry_ms")
        ? juce::KeyGeneration::generateExpiringKeyFile (appName, email, user, machines, juce::Time (expiry), key)
        : juce::KeyGeneration::generateKeyFile (appName, email, user, machines, key);
    const auto after = juce::Time::currentTimeMillis();

    auto answer = makeObject();
    set (answer, "text", generated);
    set (answer, "clock_before_ms", before);
    set (answer, "clock_after_ms", after);
    return answer;
}

juce::var apply (const juce::var& step, const juce::String& text)
{
    RecordingStatus status (step);
    const auto result = status.applyKeyFile (text);

    auto answer = makeObject();
    set (answer, "ok", result.wasOk());
    set (answer, "error", result.getErrorMessage());
    set (answer, "is_unlocked", static_cast<bool> (status.isUnlocked()));
    set (answer, "expiry_time_ms", status.getExpiryTime().toMilliseconds());
    set (answer, "user_email", status.getUserEmail());
    set (answer, "product_ids_checked", status.idsAskedAbout);
    return answer;
}

juce::String edited (juce::String text, const juce::var& step)
{
    if (! has (step, "edits"))
        return text;

    for (const auto& edit : fields::asArray (step["edits"], "edits"))
    {
        const auto properties = fields::asObject (edit, "edits");
        const auto name = properties.size() == 1 ? properties.getName (0).toString() : juce::String();
        if (name != "replace" && name != "wrap")
            throw ScenarioError ("an edit must be one 'replace' or one 'wrap'");
        const auto pair = fields::asArray (edit[name.toRawUTF8()], name);
        if (pair.size() != 2)
            throw ScenarioError (name + " must be a pair");
        const auto first = fields::asString (pair[0], name), second = fields::asString (pair[1], name);
        text = name == "replace" ? text.replace (first, second) : first + text + second;
    }
    return text;
}

/** Runs the step in a child process, because it is given keys and texts that are not valid. */
juce::var runInChild (const juce::var& step, const juce::String& text)
{
    auto request = makeObject();
    set (request, "step", step);
    set (request, "text", text);

    const juce::TemporaryFile file (".json");
    const auto json = toCanonicalJson (request);
    if (! file.getFile().replaceWithData (json.data(), json.size()))
        throw ScenarioError ("cannot write " + file.getFile().getFullPathName());

    ChildStep child ({ "key-file-step", file.getFile().getFullPathName() });
    const auto answer = child.finish();
    if (has (answer, "scenario_error"))
        throw ScenarioError (answer["scenario_error"].toString());
    return answer;
}

class KeyFileKind final : public ScenarioKind
{
public:
    juce::String getPrefix() const override      { return "unlock/key_file"; }
    juce::String getDescription() const override { return "KeyGeneration texts, and what applyKeyFile does with them"; }
    juce::StringArray getOutputs() const override { return { "result.json", "generated.json" }; }

    Outcome run (const juce::var& scenario, const juce::File&, OutputSink& sink) override
    {
        // The generated texts hold the time they were made, so they go to a file of their own.
        juce::Array<juce::var> observed, generated;
        std::map<juce::String, juce::String> texts;
        juce::String where = "steps";

        try
        {
            const auto steps = fields::asArray (scenario["steps"], "steps");
            for (int i = 0; i < steps.size(); ++i)
            {
                where = "steps[" + juce::String (i) + "]";
                const auto& step = steps.getReference (i);
                const auto op = fields::asString (step["op"], "op");
                const auto name = fields::asString (step["name"], "name");

                auto record = makeObject();
                set (record, "op", op);
                set (record, "name", name);

                if (op == "generate")
                {
                    const auto answer = runInChild (step, {});
                    if (has (answer, "text"))
                    {
                        texts[name] = answer["text"].toString();
                        auto entry = makeObject();
                        set (entry, "name", name);
                        copyFields (answer, entry);
                        generated.add (entry);
                    }
                    else
                        copyFields (answer, record);
                }
                else if (op == "apply")
                {
                    if (has (step, "from") == has (step, "text"))
                        throw ScenarioError ("an apply step needs either 'from' or 'text'");

                    if (has (step, "text"))
                        copyFields (runInChild (step, edited (fields::asString (step["text"], "text"), step)), record);
                    else if (const auto found = texts.find (fields::asString (step["from"], "from")); found != texts.end())
                        copyFields (runInChild (step, edited (found->second, step)), record);
                    else
                        throw ScenarioError ("no earlier generated text '" + step["from"].toString() + "'");
                }
                else
                    throw ScenarioError ("unknown op '" + op + "'");

                observed.add (record);
            }
        }
        catch (const ScenarioError& e)
        {
            return Outcome::error (where + ": " + e.message());
        }

        const auto outcome = writeObservations (scenario, getPrefix(), observed, sink);
        if (outcome.status != Outcome::Status::pass || generated.isEmpty())
            return outcome;

        auto texts_ = makeObject();
        set (texts_, "id", scenario["id"]);
        set (texts_, "generated", generated);
        return sink.writeJson ("generated.json", texts_, JsonLayout::onePerLine, OutputStability::variesByRun)
                 ? outcome
                 : Outcome::error (sink.getLastError());
    }

private:
    static void copyFields (const juce::var& from, juce::var& to)
    {
        for (const auto& field : fields::asObject (from, "answer"))
            set (to, field.name.toString(), field.value);
    }
};
} // namespace

std::unique_ptr<ScenarioKind> makeKeyFileKind() { return std::make_unique<KeyFileKind>(); }

int runKeyFileStep (const juce::File& requestFile)
{
    juce::var answer;
    try
    {
        juce::var request;
        if (const auto parsed = readJsonFile (requestFile, request); parsed.failed())
            throw ScenarioError (parsed.getErrorMessage());

        const auto step = request["step"];
        answer = step["op"] == "generate" ? generate (step) : apply (step, request["text"].toString());
    }
    catch (const ScenarioError& e)
    {
        answer = makeObject();
        set (answer, "scenario_error", e.message());
    }
    std::cout << toCanonicalJson (answer) << std::flush;
    return exitOk;
}
} // namespace oracle
