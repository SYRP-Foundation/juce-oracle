// SPDX-License-Identifier: AGPL-3.0-only
// Scenario kind "state/formats": the bytes and text ValueTree and PropertiesFile write, and what they read back.
// Written against the public API and its documentation only.
#include "ChildStep.h"
#include "Fields.h"
#include "MemoryFill.h"
#include "Runner.h"
#include "ScenarioKind.h"

#include <juce_data_structures/juce_data_structures.h>

#include <cstring>
#include <functional>
#include <iostream>
#include <map>
#include <new>

#if ! JUCE_WINDOWS
 #include <sys/resource.h>
#endif

namespace oracle
{
namespace
{
//==============================================================================
// Values, in the notation of the scenarios' schema.

juce::var pair (const juce::var& first, const juce::var& second)
{
    return juce::Array<juce::var> { first, second };
}

juce::var tagged (const char* tag, const juce::var& content)
{
    auto o = makeObject();
    set (o, tag, content);
    return o;
}

/** The [length, unit] of a "string_fill" or "binary_fill". */
std::pair<int, juce::var> readFill (const juce::var& v, const juce::String& what)
{
    const auto parts = fields::asArray (v, what);
    if (parts.size() != 2)
        throw ScenarioError (what + " must be [length, unit]");
    return { fields::asInt (parts[0], what + " length", 0), parts[1] };
}

juce::var makeValue (const juce::var& notation)
{
    const auto properties = fields::asObject (notation, "value");
    if (properties.size() != 1)
        throw ScenarioError ("a value must have one field");
    const auto tag = properties.getName (0).toString();
    const auto content = properties.getValueAt (0);

    if (tag == "void")      return {};
    if (tag == "undefined") return juce::var::undefined();
    if (tag == "int")       return fields::asInt (content, tag);
    if (tag == "bool")      return fields::asBool (content, tag);
    if (tag == "string")    return fields::asString (content, tag);
    if (tag == "binary")    return fields::asHexBytes (content, tag);

    if (tag == "int64")
    {
        const auto text = fields::asString (content, tag);
        const auto n = text.getLargeIntValue();
        if (juce::String (n) != text)
            throw ScenarioError ("'" + text + "' is not an int64");
        return n;
    }
    if (tag == "double")
    {
        const auto text = fields::asString (content, tag);
        if (text.length() != 16 || ! text.containsOnly ("0123456789abcdef"))
            throw ScenarioError ("a double must be 16 hex digits");
        const auto bits = text.getHexValue64();
        double d = 0;
        static_assert (sizeof (d) == sizeof (bits));
        std::memcpy (&d, &bits, sizeof (d));
        return d;
    }
    if (tag == "array")
    {
        juce::Array<juce::var> items;
        for (const auto& item : fields::asArray (content, tag))
            items.add (makeValue (item));
        return items;
    }
    if (tag == "object")
    {
        auto object = makeObject();
        for (const auto& item : fields::asArray (content, tag))
            set (object, fields::asString (item[0], "object name"), makeValue (item[1]));
        return object;
    }
    if (tag == "string_fill")
    {
        const auto [length, unit] = readFill (content, tag);
        const auto text = fields::asString (unit, tag);
        if (text.isEmpty())
            throw ScenarioError ("string_fill needs a unit");
        return juce::String::repeatedString (text, length / text.length() + 1).substring (0, length);
    }
    if (tag == "binary_fill")
    {
        const auto [length, unit] = readFill (content, tag);
        const auto bytes = fields::asHexBytes (unit, tag);
        if (bytes.isEmpty())
            throw ScenarioError ("binary_fill needs a unit");
        juce::MemoryBlock block ((size_t) length);
        for (size_t i = 0; i < block.getSize(); ++i)
            block[i] = bytes[i % bytes.getSize()];
        return block;
    }
    throw ScenarioError ("unknown value '" + tag + "'");
}

/** JUCE writes an object in text as "Object 0x" and its address, which differs in every run, so the digits are
    recorded as "(address)". */
juce::String withoutAddresses (const juce::String& text)
{
    const juce::String start ("Object 0x");
    juce::String result, rest (text);
    while (rest.contains (start))
    {
        const auto after = rest.fromFirstOccurrenceOf (start, false, false);
        const auto digits = after.initialSectionContainingOnly ("0123456789abcdef");
        result << rest.upToFirstOccurrenceOf (start, true, false) << (digits.isEmpty() ? "" : "(address)");
        rest = after.substring (digits.length());
    }
    return result + rest;
}

/** The text, or { "utf8": hex } when JUCE holds bytes that are not UTF-8, which JSON could not carry. */
juce::var describeText (const juce::String& text)
{
    const auto* bytes = text.toRawUTF8();
    if (juce::CharPointer_UTF8::isValidString (bytes, (int) std::strlen (bytes)))
        return withoutAddresses (text);
    return tagged ("utf8", toHex ({ bytes, std::strlen (bytes) }));
}

/** The bytes as hex, or for a block too large to list its size, first bytes and whether the others are all 0. */
juce::var describeBlock (const juce::MemoryBlock& block)
{
    constexpr size_t most = 1 << 20, listed = 64;
    if (block.getSize() <= most)
        return tagged ("binary", toHex (block));
    auto summary = makeObject();
    set (summary, "size", (juce::int64) block.getSize());
    set (summary, "first_bytes", toHex ({ block.getData(), listed }));
    set (summary, "others_are_zero", std::all_of (block.begin() + listed, block.end(), [] (char c) { return c == 0; }));
    return tagged ("large_binary", summary);
}

juce::var describeValue (const juce::var& v)
{
    if (v.isUndefined()) return tagged ("undefined", true);
    if (v.isVoid())      return tagged ("void", true);
    if (v.isInt())       return tagged ("int", v);
    if (v.isInt64())     return tagged ("int64", juce::String (static_cast<juce::int64> (v)));
    if (v.isBool())      return tagged ("bool", v);
    if (v.isString())    return tagged ("string", describeText (v.toString()));
    if (v.isDouble())
    {
        const auto d = static_cast<double> (v);
        juce::int64 bits = 0;
        std::memcpy (&bits, &d, sizeof (d));
        return tagged ("double", juce::String::toHexString (bits).paddedLeft ('0', 16));
    }
    if (const auto* block = v.getBinaryData())
        return describeBlock (*block);
    if (const auto* array = v.getArray())
    {
        // Damaged data can give an array millions of items: then the first ones, and whether the others are void.
        constexpr int most = 1 << 16, listed = 64;
        const auto isLarge = array->size() > most;
        juce::Array<juce::var> items;
        for (int i = 0; i < (isLarge ? listed : array->size()); ++i)
            items.add (describeValue (array->getReference (i)));
        if (! isLarge)
            return tagged ("array", items);

        auto summary = makeObject();
        set (summary, "size", array->size());
        set (summary, "first_items", items);
        set (summary, "others_are_void", std::all_of (array->begin() + listed, array->end(), [] (const auto& item) { return item.isVoid(); }));
        return tagged ("large_array", summary);
    }
    if (const auto* object = v.getDynamicObject())
    {
        juce::Array<juce::var> items;
        for (const auto& property : object->getProperties())
            items.add (pair (describeText (property.name.toString()), describeValue (property.value)));
        return tagged ("object", items);
    }
    return tagged ("other", v.toString());
}

//==============================================================================
// Trees.

juce::ValueTree makeTree (const juce::var& nodes, bool undoLast = false)
{
    juce::UndoManager undoManager;
    std::vector<juce::ValueTree> trees;
    for (const auto& node : fields::asArray (nodes, "nodes"))
    {
        juce::ValueTree tree { juce::Identifier (fields::asString (node["type"], "type")) };
        if (has (node, "sets"))
        {
            const auto sets = fields::asArray (node["sets"], "sets");
            for (int i = 0; i < sets.size(); ++i)
            {
                const auto& item = sets.getReference (i);
                auto* undo = undoLast && i == sets.size() - 1 ? &undoManager : nullptr;
                if (undo != nullptr)
                    undo->beginNewTransaction();
                const juce::Identifier name (fields::asString (item[0], "sets name"));
                if (item.size() == 1)
                    tree.removeProperty (name, undo);
                else
                    tree.setProperty (name, makeValue (item[1]), undo);
            }
        }

        if (trees.empty() == has (node, "parent"))
            throw ScenarioError ("the first node, and no other, has no parent");
        if (! trees.empty())
        {
            const auto parent = fields::asInteger (node["parent"], "parent", 0, (juce::int64) trees.size() - 1);
            trees[(size_t) parent].appendChild (tree, nullptr);
        }
        trees.push_back (tree);
    }
    if (undoLast && (trees.size() != 1 || ! undoManager.undo()))
        throw ScenarioError ("undo_last needs one node, and a last set that changes it");
    return trees.empty() ? juce::ValueTree() : trees.front();
}

void describeNode (const juce::ValueTree& tree, const juce::var& parent, juce::Array<juce::var>& nodes)
{
    auto node = makeObject();
    set (node, "type", describeText (tree.getType().toString()));
    if (! parent.isVoid())
        set (node, "parent", parent);
    juce::Array<juce::var> properties;
    for (int i = 0; i < tree.getNumProperties(); ++i)
    {
        const auto name = tree.getPropertyName (i);
        properties.add (pair (describeText (name.toString()), describeValue (tree[name])));
    }
    set (node, "properties", properties);

    const auto index = nodes.size();
    nodes.add (node);
    for (int i = 0; i < tree.getNumChildren(); ++i)
        describeNode (tree.getChild (i), index, nodes);
}

juce::var dump (const juce::ValueTree& tree)
{
    juce::Array<juce::var> nodes;
    if (tree.isValid())
        describeNode (tree, {}, nodes);
    return nodes;
}

juce::MemoryBlock toBinary (const juce::ValueTree& tree)
{
    juce::MemoryOutputStream stream;
    tree.writeToStream (stream);
    return stream.getMemoryBlock();
}

juce::MemoryBlock toGzip (const juce::ValueTree& tree)
{
    const auto binary = toBinary (tree);
    juce::MemoryOutputStream stream;
    {
        juce::GZIPCompressorOutputStream compressor (stream);
        compressor.write (binary.getData(), binary.getSize());
        compressor.flush();
    }
    return stream.getMemoryBlock();
}

juce::var readTree (const juce::MemoryBlock& bytes, const juce::String& form)
{
    if (form == "binary")
        return dump (juce::ValueTree::readFromData (bytes.getData(), bytes.getSize()));
    if (form == "gzip")
        return dump (juce::ValueTree::readFromGZIPData (bytes.getData(), bytes.getSize()));
    throw ScenarioError ("unknown form '" + form + "'");
}

//==============================================================================
// Properties files.

const std::pair<const char*, juce::PropertiesFile::StorageFormat> storageFormats[] {
    { "xml", juce::PropertiesFile::storeAsXML },
    { "binary", juce::PropertiesFile::storeAsBinary },
    { "compressed_binary", juce::PropertiesFile::storeAsCompressedBinary },
};

juce::PropertiesFile::Options makeOptions (const juce::var& step, juce::PropertiesFile::StorageFormat format)
{
    juce::PropertiesFile::Options options;
    options.millisecondsBeforeSaving = -1;
    options.storageFormat = format;
    options.processLock = nullptr;
    options.ignoreCaseOfKeyNames = has (step, "ignore_case") && fields::asBool (step["ignore_case"], "ignore_case");
    return options;
}

juce::var openProperties (const juce::File& file, const juce::PropertiesFile::Options& options)
{
    juce::PropertiesFile properties (file, options);
    auto answer = makeObject();
    set (answer, "is_valid_file", properties.isValidFile());
    juce::Array<juce::var> list;
    const auto& all = properties.getAllProperties();
    for (int i = 0; i < all.size(); ++i)
        list.add (pair (describeText (all.getAllKeys()[i]), describeText (all.getAllValues()[i])));
    set (answer, "properties", list);
    return answer;
}

/** Sets the step's properties and saves them in the file; gives what save() returned. */
bool saveProperties (const juce::var& step, const juce::File& file, juce::PropertiesFile::StorageFormat format)
{
    juce::PropertiesFile properties (file, makeOptions (step, format));
    for (const auto& item : fields::asArray (step["sets"], "sets"))
    {
        const auto key = fields::asString (item[0], "sets name");
        if (item.size() == 1)
            properties.removeValue (key);
        else if (has (item[1], "xml"))
        {
            const auto xml = juce::parseXML (fields::asString (item[1]["xml"], "xml"));
            if (xml == nullptr)
                throw ScenarioError ("the xml value does not parse");
            properties.setValue (key, xml.get());
        }
        else
            properties.setValue (key, makeValue (item[1]));
    }
    return properties.save();
}

juce::MemoryBlock contentOf (const juce::File& file)
{
    juce::MemoryBlock bytes;
    if (! file.loadFileAsData (bytes))
        throw ScenarioError ("cannot read the properties file");
    return bytes;
}

juce::var writeAndOpen (const juce::var& step, juce::PropertiesFile::StorageFormat format)
{
    const juce::TemporaryFile temporary (".settings");
    const auto file = temporary.getFile();
    auto answer = makeObject();
    set (answer, "save_returned", saveProperties (step, file, format));
    set (answer, "file_exists", file.existsAsFile());
    if (file.existsAsFile())
        set (answer, "bytes", toHex (contentOf (file)));
    auto opened = makeObject();
    for (const auto& [name, option] : storageFormats)
        set (opened, name, openProperties (file, makeOptions (step, option)));
    set (answer, "opened_as", opened);
    return answer;
}

juce::var openBytes (const juce::var& step, const juce::MemoryBlock& bytes)
{
    const juce::TemporaryFile temporary (".settings");
    if (! temporary.getFile().replaceWithData (bytes.getData(), bytes.getSize()))
        throw ScenarioError ("cannot write a temporary file");
    return openProperties (temporary.getFile(), makeOptions (step, juce::PropertiesFile::storeAsXML));
}

//==============================================================================
// Steps, as a list of parts that are observed one by one.

struct Part
{
    juce::String name;
    std::function<juce::var()> observe;
};

/** The bytes a read step is given, before any cutting into prefixes. */
juce::MemoryBlock inputBytes (const juce::var& step, const juce::var& source)
{
    juce::MemoryBlock bytes;
    if (has (step, "bytes"))
        bytes = fields::asHexBytes (step["bytes"], "bytes");
    else if (has (step, "text"))
    {
        const auto text = fields::asString (step["text"], "text");
        bytes.append (text.toRawUTF8(), text.getNumBytesAsUTF8());
    }
    else
    {
        const auto form = fields::asString (step["form"], "form");
        if (has (step, "tree"))
        {
            if (form != "binary" && form != "gzip")
                throw ScenarioError ("unknown form '" + form + "'");
            const auto tree = makeTree (source["nodes"]);
            bytes = form == "binary" ? toBinary (tree) : toGzip (tree);
        }
        else
        {
            const auto* format = std::find_if (std::begin (storageFormats), std::end (storageFormats),
                                               [&] (const auto& f) { return form == f.first; });
            if (format == std::end (storageFormats))
                throw ScenarioError ("unknown form '" + form + "'");
            const juce::TemporaryFile temporary (".settings");
            saveProperties (source, temporary.getFile(), format->second);
            bytes = contentOf (temporary.getFile());
        }
    }

    if (has (step, "keep_half") && fields::asBool (step["keep_half"], "keep_half"))
        bytes.setSize (bytes.getSize() / 2);
    if (has (step, "append"))
        bytes.append (fields::asHexBytes (step["append"], "append").getData(), fields::asHexBytes (step["append"], "append").getSize());
    return bytes;
}

std::vector<Part> readParts (const juce::MemoryBlock& bytes, bool everyPrefix, const std::function<juce::var (const juce::MemoryBlock&)>& read)
{
    std::vector<Part> parts;
    if (! everyPrefix)
        parts.push_back ({ "read", [=] { return read (bytes); } });
    else
        for (size_t length = 0; length < bytes.getSize(); ++length)
            parts.push_back ({ juce::String (length), [=] { return read ({ bytes.getData(), length }); } });
    return parts;
}

std::vector<Part> partsOf (const juce::var& step, const juce::var& source)
{
    const auto op = fields::asString (step["op"], "op");
    const auto everyPrefix = has (step, "every_prefix") && fields::asBool (step["every_prefix"], "every_prefix");

    if (op == "write_tree")
    {
        const auto undoLast = has (step, "undo_last") && fields::asBool (step["undo_last"], "undo_last");
        const auto tree = makeTree (step["nodes"], undoLast);
        return {
            { "build", [=] { makeTree (step["nodes"], undoLast); return juce::var(); } }, // for its assertions
            { "binary", [=] { return toHex (toBinary (tree)); } },
            { "gzip", [=] { return toHex (toGzip (tree)); } },
            { "xml", [=] { return withoutAddresses (tree.toXmlString()); } },
            { "xml_line", [=] { return withoutAddresses (tree.toXmlString (juce::XmlElement::TextFormat().singleLine().withoutHeader())); } },
            { "from_binary", [=] { return readTree (toBinary (tree), "binary"); } },
            { "from_gzip", [=] { return readTree (toGzip (tree), "gzip"); } },
            { "from_xml", [=] { return dump (juce::ValueTree::fromXml (tree.toXmlString())); } },
        };
    }
    if (op == "read_tree")
    {
        if (has (step, "xml"))
            return { { "read", [=] { return dump (juce::ValueTree::fromXml (fields::asString (step["xml"], "xml"))); } } };
        const auto form = fields::asString (step[has (step, "read_as") ? "read_as" : "form"], "form");
        return readParts (inputBytes (step, source), everyPrefix, [=] (const auto& bytes) { return readTree (bytes, form); });
    }
    if (op == "write_properties")
    {
        std::vector<Part> parts;
        for (const auto& [name, format] : storageFormats)
            parts.push_back ({ name, [step, f = format] { return writeAndOpen (step, f); } });
        return parts;
    }
    if (op == "load_properties")
        return readParts (inputBytes (step, source), everyPrefix, [=] (const auto& bytes) { return openBytes (step, bytes); });

    throw ScenarioError ("unknown op '" + op + "'");
}

//==============================================================================
/** Counts JUCE's assertions. JUCE_LOG_ASSERTIONS sends them to the logger in every build. */
struct AssertionCounter final : public juce::Logger
{
    AssertionCounter() { setCurrentLogger (this); }
    ~AssertionCounter() override { setCurrentLogger (nullptr); }
    void logMessage (const juce::String&) override { ++count; }
    int count = 0;
};

/** Some data makes JUCE ask for as much memory as it can get. This makes that fail in the child process, and not
    trouble the machine. Sanitizers need the address space themselves, and Windows has no such limit. */
void limitMemory()
{
   #if ! JUCE_WINDOWS && ! defined (__SANITIZE_ADDRESS__)
    const rlimit limit { (rlim_t) 4 << 30, (rlim_t) 4 << 30 };
    setrlimit (RLIMIT_AS, &limit);
   #endif
}

juce::var observe (const Part& part)
{
    try
    {
        return part.observe();
    }
    catch (const std::bad_alloc&)
    {
        return tagged ("out_of_memory", true);
    }
}

void writeAnswer (const juce::File& file, const juce::var& answer)
{
    const auto json = toCanonicalJson (answer);
    if (! file.replaceWithData (json.data(), json.size()))
        throw ScenarioError ("cannot write " + file.getFullPathName());
}

/** Everything observed in a step, one { "name", "value", "asserted" } for each part. A child process observes the
    parts in turn; when one ends the child, another child goes on after it. */
juce::Array<juce::var> observeParts (const juce::var& step, const juce::var& source, int fill)
{
    juce::Array<juce::var> seen;
    for (;;)
    {
        auto request = makeObject();
        set (request, "step", step);
        set (request, "source", source);
        set (request, "fill", fill);
        set (request, "first", seen.size());

        // The answer goes through a file because it can be larger than a pipe holds, and survives a crash.
        const juce::TemporaryFile requestFile (".json"), answerFile (".json");
        writeAnswer (requestFile.getFile(), request);
        ChildStep child ({ "state-format-step", requestFile.getFile().getFullPathName(), answerFile.getFile().getFullPathName() }, 30000);
        const auto ended = child.finish();

        juce::var answer;
        if (readJsonFile (answerFile.getFile(), answer).failed())
            throw ScenarioError ("a child process ended before its first part");
        if (has (answer, "scenario_error"))
            throw ScenarioError (answer["scenario_error"].toString());
        for (const auto& part : fields::asArray (answer["parts"], "parts"))
            seen.add (part);
        if (has (ended, "finished"))
            return seen;

        auto lost = makeObject();
        set (lost, "name", answer["next"]);
        set (lost, "value", ended);
        seen.add (lost);
    }
}

class StateFormatsKind final : public ScenarioKind
{
public:
    juce::String getPrefix() const override      { return "state/formats"; }
    juce::String getDescription() const override { return "What ValueTree and PropertiesFile write, and what they read back"; }
    juce::StringArray getOutputs() const override { return { "result.json" }; }

    Outcome run (const juce::var& scenario, const juce::File& scenarioFile, OutputSink& sink) override
    {
        juce::Array<juce::var> observed;
        juce::String where = "steps";

        try
        {
            std::map<juce::String, juce::var> written;
            const auto steps = fields::asArray (scenario["steps"], "steps");
            for (const auto& step : steps)
                if (step["op"].toString().startsWith ("write_"))
                    written[step["name"].toString()] = step;

            for (int i = 0; i < steps.size(); ++i)
            {
                where = "steps[" + juce::String (i) + "]";
                const auto& step = steps.getReference (i);
                auto record = makeObject();
                set (record, "op", fields::asString (step["op"], "op"));
                set (record, "name", fields::asString (step["name"], "name"));

                juce::var source;
                if (has (step, "tree") || has (step, "from"))
                {
                    const auto name = fields::asString (step[has (step, "tree") ? "tree" : "from"], "source step");
                    if (has (step, "tree") && written.empty())
                        written = readTreesBeside (scenarioFile);
                    if (written.count (name) == 0)
                        throw ScenarioError ("no step writes '" + name + "'");
                    source = written[name];
                }

                observe (step, source, record);
                observed.add (record);
            }
        }
        catch (const ScenarioError& e)
        {
            return Outcome::error (where + ": " + e.message());
        }

        return writeObservations (scenario, getPrefix(), observed, sink);
    }

private:
    /** The write steps of write_trees.json, for scenarios that only read. */
    static std::map<juce::String, juce::var> readTreesBeside (const juce::File& scenarioFile)
    {
        juce::var other;
        if (const auto parsed = readJsonFile (scenarioFile.getSiblingFile ("write_trees.json"), other); parsed.failed())
            throw ScenarioError (parsed.getErrorMessage());
        std::map<juce::String, juce::var> steps;
        for (const auto& step : fields::asArray (other["steps"], "write_trees steps"))
            steps[step["name"].toString()] = step;
        return steps;
    }

    static void observe (const juce::var& step, const juce::var& source, juce::var& record)
    {
        // Twice with different patterns in fresh memory: what differs came from uninitialised memory.
        const auto seen = observeParts (step, source, 0x35), again = observeParts (step, source, 0xca);
        const auto everyPrefix = has (step, "every_prefix");
        juce::Array<juce::var> prefixes, asserted;

        for (int i = 0; i < seen.size(); ++i)
        {
            const auto name = seen[i]["name"];
            const auto value = toCanonicalJson (seen[i]) == toCanonicalJson (again[i]) ? seen[i]["value"]
                                                                                     : tagged ("undetermined", true);
            if (has (seen[i], "asserted"))
                asserted.add (everyPrefix ? juce::var (name.toString().getIntValue()) : name);
            if (everyPrefix)
                prefixes.add (value);
            else if (! value.isVoid())
                set (record, name.toString(), value);
        }

        if (everyPrefix)
            set (record, "prefixes", prefixes);
        if (! asserted.isEmpty())
            set (record, "asserted", asserted);
    }
};
} // namespace

std::unique_ptr<ScenarioKind> makeStateFormatsKind() { return std::make_unique<StateFormatsKind>(); }

int runStateFormatStep (const juce::File& requestFile, const juce::File& answerFile)
{
    auto answer = makeObject();
    try
    {
        juce::var request;
        if (const auto parsed = readJsonFile (requestFile, request); parsed.failed())
            throw ScenarioError (parsed.getErrorMessage());

        limitMemory();
        AssertionCounter assertions;
        const MemoryFill fill ((unsigned char) fields::asInt (request["fill"], "fill"));
        const auto parts = partsOf (request["step"], request["source"]);
        juce::Array<juce::var> seen;
        for (auto i = (size_t) fields::asInt (request["first"], "first", 0); i < parts.size(); ++i)
        {
            set (answer, "parts", seen);
            set (answer, "next", parts[i].name);
            writeAnswer (answerFile, answer);

            assertions.count = 0;
            fill.dirtyStack();
            auto part = makeObject();
            set (part, "name", parts[i].name);
            set (part, "value", observe (parts[i]));
            if (assertions.count > 0)
                set (part, "asserted", true);
            seen.add (part);
        }
        set (answer, "parts", seen);
    }
    catch (const ScenarioError& e)
    {
        answer = makeObject();
        set (answer, "scenario_error", e.message());
    }
    writeAnswer (answerFile, answer);
    std::cout << toCanonicalJson (tagged ("finished", true)) << std::flush;
    return exitOk;
}
} // namespace oracle
