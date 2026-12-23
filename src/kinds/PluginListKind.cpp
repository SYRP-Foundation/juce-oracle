// SPDX-License-Identifier: AGPL-3.0-only
// Scenario kind "processors/plugin-list": the XML of a PluginDescription, and what is read back from it.
#include "ScenarioKind.h"
#include "Steps.h"

#include <juce_audio_processors_headless/juce_audio_processors_headless.h>

namespace oracle
{
namespace
{
juce::PluginDescription makeDescription (const juce::var& step)
{
    const auto text = [&] (const char* name) { return fields::asString (step[name], name); };
    const auto whole = [&] (const char* name) { return fields::asInt (step[name], name); };
    const auto flag = [&] (const char* name) { return fields::asBool (step[name], name); };
    const auto time = [&] (const char* name)
    {
        return juce::Time (fields::asInteger (step[name], name, std::numeric_limits<juce::int64>::min(),
                                              std::numeric_limits<juce::int64>::max()));
    };

    juce::PluginDescription d;
    d.name = text ("plugin_name");
    d.descriptiveName = text ("descriptive_name");
    d.pluginFormatName = text ("format_name");
    d.category = text ("category");
    d.manufacturerName = text ("manufacturer");
    d.version = text ("version");
    d.fileOrIdentifier = text ("file_or_identifier");
    d.lastFileModTime = time ("file_mod_time_ms");
    d.lastInfoUpdateTime = time ("info_update_time_ms");
    d.deprecatedUid = whole ("deprecated_uid");
    d.uniqueId = whole ("uid");
    d.isInstrument = flag ("is_instrument");
    d.numInputChannels = whole ("num_input_channels");
    d.numOutputChannels = whole ("num_output_channels");
    d.hasSharedContainer = flag ("has_shared_container");
    d.hasARAExtension = flag ("has_ara_extension");
    return d;
}

/** The fields under the names that the scenario gives them. */
juce::var describe (const juce::PluginDescription& d)
{
    auto o = makeObject();
    set (o, "plugin_name", d.name);
    set (o, "descriptive_name", d.descriptiveName);
    set (o, "format_name", d.pluginFormatName);
    set (o, "category", d.category);
    set (o, "manufacturer", d.manufacturerName);
    set (o, "version", d.version);
    set (o, "file_or_identifier", d.fileOrIdentifier);
    set (o, "file_mod_time_ms", d.lastFileModTime.toMilliseconds());
    set (o, "info_update_time_ms", d.lastInfoUpdateTime.toMilliseconds());
    set (o, "deprecated_uid", d.deprecatedUid);
    set (o, "uid", d.uniqueId);
    set (o, "is_instrument", d.isInstrument);
    set (o, "num_input_channels", d.numInputChannels);
    set (o, "num_output_channels", d.numOutputChannels);
    set (o, "has_shared_container", d.hasSharedContainer);
    set (o, "has_ara_extension", d.hasARAExtension);
    return o;
}

juce::var writeAndLoad (const juce::var& step)
{
    const auto description = makeDescription (step);
    const auto xml = description.createXml();
    auto answer = makeObject();
    if (xml == nullptr)
        return answer;

    juce::Array<juce::var> attributes;
    for (int i = 0; i < xml->getNumAttributes(); ++i)
        attributes.add (juce::Array<juce::var> { xml->getAttributeName (i), xml->getAttributeValue (i) });
    set (answer, "tag", xml->getTagName());
    set (answer, "attributes", attributes);
    set (answer, "num_children", xml->getNumChildElements());
    set (answer, "text", xml->toString());

    juce::PluginDescription loaded;
    set (answer, "load_from_xml", loaded.loadFromXml (*xml));
    const auto before = describe (description), after = describe (loaded);
    juce::Array<juce::var> changed;
    for (const auto& field : fields::asObject (before, "fields"))
        if (field.value != after[field.name])
            changed.add (juce::Array<juce::var> { field.name.toString(), after[field.name] });
    set (answer, "loaded_fields_equal", changed.isEmpty());
    if (! changed.isEmpty())
        set (answer, "changed_fields", changed);
    return answer;
}

class PluginListKind final : public ScenarioKind
{
public:
    juce::String getPrefix() const override      { return "processors/plugin-list"; }
    juce::String getDescription() const override { return "PluginDescription::createXml, and loadFromXml on what it made"; }
    juce::StringArray getOutputs() const override { return { "result.json" }; }

    Outcome run (const juce::var& scenario, const juce::File&, OutputSink& sink) override
    {
        return runSteps (scenario, getPrefix(), sink, [] (const juce::String& op, const juce::var& step, juce::var& record)
        {
            if (op != "describe")
                throw ScenarioError ("unknown op '" + op + "'");
            auto shorter = makeObject();
            set (shorter, "name", fields::asString (step["name"], "name"));
            record = shorter;
            observeStep (record, [&] { return writeAndLoad (step); });
        });
    }
};
} // namespace

std::unique_ptr<ScenarioKind> makePluginListKind() { return std::make_unique<PluginListKind>(); }
} // namespace oracle
