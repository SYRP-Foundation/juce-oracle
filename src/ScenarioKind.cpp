// SPDX-License-Identifier: AGPL-3.0-only
#include "ScenarioKind.h"

#include "Json.h"

namespace oracle
{
juce::String toString (Outcome::Status s)
{
    switch (s)
    {
        case Outcome::Status::pass:        return "pass";
        case Outcome::Status::fail:        return "fail";
        case Outcome::Status::error:       return "error";
        case Outcome::Status::unsupported: return "unsupported";
    }
    return "error";
}

std::vector<std::unique_ptr<ScenarioKind>> makeAllKinds()
{
    std::vector<std::unique_ptr<ScenarioKind>> kinds;
    kinds.push_back (makeValueTreeListenerKind());
    kinds.push_back (makeBigIntegerKind());
    kinds.push_back (makeWavFormatKind());
    kinds.push_back (makeAiffFormatKind());
    kinds.push_back (makeFlacFormatKind());
    kinds.push_back (makeMp3FormatKind());
    kinds.push_back (makeOpusFormatKind());
    kinds.push_back (makeOggFormatKind());
    kinds.push_back (makeFormatManagerKind());
    kinds.push_back (makeSamplerKind());
    kinds.push_back (makeMidiFileKind());
    kinds.push_back (makeUmpKind());
    kinds.push_back (makeBlowFishKind());
    kinds.push_back (makeRsaKeyKind());
    kinds.push_back (makeKeyFileKind());
    kinds.push_back (makeColoursKind());
    kinds.push_back (makeImagesKind());
    kinds.push_back (makePathsKind());
    kinds.push_back (makeRenderKind());
    kinds.push_back (makePluginListKind());
    kinds.push_back (makeMidiCollectorKind());
    kinds.push_back (makePlaybackKind());
    kinds.push_back (makeDeviceStateKind());
    kinds.push_back (makeStateFormatsKind());
    kinds.push_back (makeSelfTestKind());
    // New kinds: add one line here and the source file to CMakeLists.txt.
    return kinds;
}

Outcome writeObservations (const juce::var& scenario, const juce::String& kind,
                           const juce::Array<juce::var>& observed, OutputSink& sink, OutputStability stability)
{
    auto result = makeObject();
    set (result, "id", scenario["id"]);
    set (result, "kind", kind);
    set (result, "juce_tag", JUCE_ORACLE_JUCE_TAG);
    set (result, "observed", observed);

    if (! sink.writeJson ("result.json", result, JsonLayout::numbersOnOneLine, stability))
        return Outcome::error (sink.getLastError());
    return Outcome::pass();
}

ScenarioKind* findKind (const std::vector<std::unique_ptr<ScenarioKind>>& kinds,
                        const juce::String& scenarioId,
                        const juce::String& explicitKind)
{
    if (explicitKind.isNotEmpty())
    {
        for (const auto& k : kinds)
            if (k->getPrefix() == explicitKind)
                return k.get();

        return nullptr;
    }

    ScenarioKind* best = nullptr;
    for (const auto& k : kinds)
    {
        const auto prefix = k->getPrefix();
        if (scenarioId.startsWith (prefix + "/")
            && (best == nullptr || prefix.length() > best->getPrefix().length()))
            best = k.get();
    }
    return best;
}
} // namespace oracle
