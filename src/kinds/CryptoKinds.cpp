// SPDX-License-Identifier: AGPL-3.0-only
// Scenario kinds "crypto/blow_fish" and "crypto/rsa_key": what BlowFish does to buffers and word pairs, and
// what RSAKey's text form and applyToValue give. Written against the public API and its documentation only.
#include "Fields.h"
#include "ScenarioKind.h"

#include <juce_cryptography/juce_cryptography.h>

namespace oracle
{
namespace
{
/** Runs each step with a function that fills in its record. */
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

class BlowFishKind final : public ScenarioKind
{
public:
    juce::String getPrefix() const override      { return "crypto/blow_fish"; }
    juce::String getDescription() const override { return "BlowFish: word pairs and whole buffers, encrypted and decrypted"; }
    juce::StringArray getOutputs() const override { return { "result.json" }; }

    Outcome run (const juce::var& scenario, const juce::File&, OutputSink& sink) override
    {
        return runSteps (scenario, getPrefix(), sink, [] (const juce::String& op, const juce::var& step, juce::var& record)
        {
            const auto key = fields::asHexBytes (step["key"], "key");
            if (key.isEmpty() || key.getSize() > 72)
                throw ScenarioError ("key must be 1 to 72 bytes");
            const juce::BlowFish cipher (key.getData(), (int) key.getSize());

            if (op == "encrypt_words" || op == "decrypt_words")
            {
                const auto words = fields::asArray (step["words"], "words");
                if (words.size() != 2)
                    throw ScenarioError ("words must be a pair");
                auto a = (juce::uint32) fields::asInteger (words[0], "words[0]", 0, 0xffffffffLL);
                auto b = (juce::uint32) fields::asInteger (words[1], "words[1]", 0, 0xffffffffLL);
                if (op == "encrypt_words")
                    cipher.encrypt (a, b);
                else
                    cipher.decrypt (a, b);
                set (record, "result", juce::Array<juce::var> { (juce::int64) a, (juce::int64) b });
            }
            else if (op == "encrypt")
            {
                auto data = fields::asHexBytes (step["data"], "data");
                cipher.encrypt (data);
                set (record, "result", toHex (data));
            }
            else if (op == "decrypt")
            {
                // The buffer form, because it reports failure; the buffer is recorded either way.
                auto data = fields::asHexBytes (step["data"], "data");
                set (record, "returned", cipher.decrypt (data.getData(), data.getSize()));
                set (record, "buffer", toHex (data));
            }
            else
                throw ScenarioError ("unknown op '" + op + "'");
        });
    }
};

juce::BigInteger fromHex (const juce::String& text)
{
    if (text.isEmpty() || ! text.containsOnly ("0123456789abcdef"))
        throw ScenarioError ("value must be lower-case hex digits");
    juce::BigInteger n;
    n.parseString (text, 16);
    return n;
}

class RsaKeyKind final : public ScenarioKind
{
public:
    juce::String getPrefix() const override      { return "crypto/rsa_key"; }
    juce::String getDescription() const override { return "RSAKey: text form, applyToValue, and the shape of created pairs"; }
    juce::StringArray getOutputs() const override { return { "result.json" }; }

    Outcome run (const juce::var& scenario, const juce::File&, OutputSink& sink) override
    {
        return runSteps (scenario, getPrefix(), sink, [] (const juce::String& op, const juce::var& step, juce::var& record)
        {
            if (op == "default_key")
            {
                const juce::RSAKey key;
                set (record, "text", key.toString());
                set (record, "valid", key.isValid());
            }
            else if (op == "parse")
            {
                const juce::RSAKey key (fields::asString (step["key"], "key"));
                set (record, "text", key.toString());
                set (record, "valid", key.isValid());
            }
            else if (op == "apply")
            {
                const juce::RSAKey key (fields::asString (step["key"], "key"));
                auto value = fromHex (fields::asString (step["value"], "value"));
                set (record, "returned", key.applyToValue (value));
                set (record, "result", value.toString (16));
            }
            else if (op == "create_key_pair")
                describePair ((int) fields::asInteger (step["bits"], "bits", 32, 1024), record);
            else
                throw ScenarioError ("unknown op '" + op + "'");
        });
    }

private:
    /** The keys are random, so only properties that every pair shares are recorded. */
    static void describePair (int bits, juce::var& record)
    {
        juce::RSAKey publicKey, privateKey;
        juce::RSAKey::createKeyPair (publicKey, privateKey, bits);

        const auto publicParts = juce::StringArray::fromTokens (publicKey.toString(), ",", "");
        const auto privateParts = juce::StringArray::fromTokens (privateKey.toString(), ",", "");
        set (record, "public_parts", publicParts.size());
        set (record, "private_parts", privateParts.size());
        set (record, "second_parts_equal", publicParts[1] == privateParts[1]);

        const juce::BigInteger message (0x1234567);
        auto value = message;
        const bool encoded = publicKey.applyToValue (value);
        const bool decoded = privateKey.applyToValue (value);
        set (record, "round_trips", encoded && decoded && value == message);

        // With the parts read as "exponent,modulus", modular exponentiation must agree with applyToValue.
        auto expected = message;
        expected.exponentModulo (fromHex (publicParts[0]), fromHex (publicParts[1]));
        value = message;
        publicKey.applyToValue (value);
        set (record, "first_part_is_exponent", value == expected);
    }
};
} // namespace

std::unique_ptr<ScenarioKind> makeBlowFishKind() { return std::make_unique<BlowFishKind>(); }
std::unique_ptr<ScenarioKind> makeRsaKeyKind()   { return std::make_unique<RsaKeyKind>(); }
} // namespace oracle
