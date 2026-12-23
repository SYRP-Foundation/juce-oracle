// SPDX-License-Identifier: AGPL-3.0-only
// Scenario kind "gfx/paths": shapes that Path can add and strokes that PathStrokeType makes, as straight lines.
#include "ChildStep.h"
#include "Runner.h"
#include "ScenarioKind.h"
#include "Steps.h"

#include <juce_graphics/juce_graphics.h>

#include <algorithm>
#include <iostream>

namespace oracle
{
namespace
{
constexpr float flatteningTolerance = 0.05f;
constexpr int maxLines = 1 << 18;

/** The arguments of one call, checked as they are read. */
class Arguments
{
public:
    explicit Arguments (const juce::var& call)
        : name (fields::asString (call["call"], "call")), values (fields::asArray (call["args"], name + " args")) {}

    int size() const                { return values.size(); }
    float number (int i) const      { return (float) fields::asNumber (values[i], what (i)); }
    int whole (int i) const         { return (int) fields::asInteger (values[i], what (i), 0, 10000); }
    bool flag (int i) const         { return fields::asBool (values[i], what (i)); }
    juce::Point<float> point (int i) const { return { number (i), number (i + 1) }; }

    /** An argument that may be left out, for JUCE's default. */
    float numberOr (int i, float other) const { return i < size() ? number (i) : other; }
    bool flagOr (int i, bool other) const     { return i < size() ? flag (i) : other; }

    void expect (std::initializer_list<int> sizes) const
    {
        if (std::find (sizes.begin(), sizes.end(), size()) == sizes.end())
            throw ScenarioError (name + " cannot take " + juce::String (size()) + " arguments");
    }

    const juce::String name;

private:
    juce::String what (int i) const { return name + " args[" + juce::String (i) + "]"; }
    const juce::Array<juce::var> values;
};

struct PathCall
{
    const char* name;
    std::initializer_list<int> sizes;
    void (*make) (juce::Path&, const Arguments&);
};

const PathCall pathCalls[]
{
    { "startNewSubPath", { 2 }, [] (juce::Path& p, const Arguments& a) { p.startNewSubPath (a.point (0)); } },
    { "lineTo", { 2 }, [] (juce::Path& p, const Arguments& a) { p.lineTo (a.point (0)); } },
    { "quadraticTo", { 4 }, [] (juce::Path& p, const Arguments& a) { p.quadraticTo (a.point (0), a.point (2)); } },
    { "cubicTo", { 6 }, [] (juce::Path& p, const Arguments& a) { p.cubicTo (a.point (0), a.point (2), a.point (4)); } },
    { "closeSubPath", { 0 }, [] (juce::Path& p, const Arguments&) { p.closeSubPath(); } },
    { "addRectangle", { 4 }, [] (juce::Path& p, const Arguments& a) { p.addRectangle (a.number (0), a.number (1), a.number (2), a.number (3)); } },
    { "addRoundedRectangle", { 5, 6, 10 }, [] (juce::Path& p, const Arguments& a)
        {
            const auto x = a.number (0), y = a.number (1), w = a.number (2), h = a.number (3), corner = a.number (4);
            if (a.size() == 5)
                p.addRoundedRectangle (x, y, w, h, corner);
            else if (a.size() == 6)
                p.addRoundedRectangle (x, y, w, h, corner, a.number (5));
            else
                p.addRoundedRectangle (x, y, w, h, corner, a.number (5), a.flag (6), a.flag (7), a.flag (8), a.flag (9));
        } },
    { "addEllipse", { 4 }, [] (juce::Path& p, const Arguments& a) { p.addEllipse (a.number (0), a.number (1), a.number (2), a.number (3)); } },
    { "addArc", { 6, 7 }, [] (juce::Path& p, const Arguments& a)
        { p.addArc (a.number (0), a.number (1), a.number (2), a.number (3), a.number (4), a.number (5), a.flagOr (6, false)); } },
    { "addCentredArc", { 7, 8 }, [] (juce::Path& p, const Arguments& a)
        { p.addCentredArc (a.number (0), a.number (1), a.number (2), a.number (3), a.number (4), a.number (5), a.number (6), a.flagOr (7, false)); } },
    { "addPieSegment", { 7 }, [] (juce::Path& p, const Arguments& a)
        { p.addPieSegment (a.number (0), a.number (1), a.number (2), a.number (3), a.number (4), a.number (5), a.number (6)); } },
    { "addTriangle", { 6 }, [] (juce::Path& p, const Arguments& a) { p.addTriangle (a.point (0), a.point (2), a.point (4)); } },
    { "addQuadrilateral", { 8 }, [] (juce::Path& p, const Arguments& a)
        { p.addQuadrilateral (a.number (0), a.number (1), a.number (2), a.number (3), a.number (4), a.number (5), a.number (6), a.number (7)); } },
    { "addPolygon", { 4, 5 }, [] (juce::Path& p, const Arguments& a) { p.addPolygon (a.point (0), a.whole (2), a.number (3), a.numberOr (4, 0)); } },
    { "addStar", { 5, 6 }, [] (juce::Path& p, const Arguments& a) { p.addStar (a.point (0), a.whole (2), a.number (3), a.number (4), a.numberOr (5, 0)); } },
    { "addLineSegment", { 5 }, [] (juce::Path& p, const Arguments& a) { p.addLineSegment ({ a.point (0), a.point (2) }, a.number (4)); } },
    { "addArrow", { 7 }, [] (juce::Path& p, const Arguments& a) { p.addArrow ({ a.point (0), a.point (2) }, a.number (4), a.number (5), a.number (6)); } },
};

juce::Path makePath (const juce::var& calls)
{
    juce::Path path;
    for (const auto& item : fields::asArray (calls, "calls"))
    {
        const Arguments arguments (item);
        const auto* call = std::find_if (std::begin (pathCalls), std::end (pathCalls), [&] (const auto& c) { return arguments.name == c.name; });
        if (call == std::end (pathCalls))
            throw ScenarioError ("unknown call '" + arguments.name + "'");
        arguments.expect (call->sizes);
        call->make (path, arguments);
    }
    return path;
}

/** "lines" holds [x1, y1, x2, y2, closesSubPath as 1 or 0] for each line. */
juce::var describePath (const juce::Path& path, float scale)
{
    juce::Array<juce::var> lines;
    juce::PathFlatteningIterator i (path, juce::AffineTransform::scale (scale), flatteningTolerance);
    while (i.next())
    {
        if (lines.size() == maxLines)
            throw ScenarioError ("the path has more than " + juce::String (maxLines) + " lines");
        lines.add (juce::Array<juce::var> { numberOrName (i.x1), numberOrName (i.y1), numberOrName (i.x2), numberOrName (i.y2), i.closesSubPath ? 1 : 0 });
    }
    auto answer = makeObject();
    set (answer, "lines", lines);
    return answer;
}

template <typename Value>
Value choose (const juce::var& v, const juce::String& what, std::initializer_list<std::pair<const char*, Value>> choices)
{
    const auto text = fields::asString (v, what);
    for (const auto& [name, value] : choices)
        if (text == name)
            return value;
    throw ScenarioError ("unknown " + what + " '" + text + "'");
}

juce::var describeStroke (const juce::Path& source, const juce::var& stroke, float scale)
{
    using Type = juce::PathStrokeType;
    Type type ((float) fields::asNumber (stroke["thickness"], "thickness"),
               choose<Type::JointStyle> (stroke["joint"], "joint", { { "mitered", Type::mitered }, { "curved", Type::curved }, { "beveled", Type::beveled } }),
               choose<Type::EndCapStyle> (stroke["cap"], "cap", { { "butt", Type::butt }, { "square", Type::square }, { "rounded", Type::rounded } }));
    if (has (stroke, "miter_limit"))
        type.setMiterLimit ((float) fields::asNumber (stroke["miter_limit"], "miter_limit"));

    juce::Path outline;
    if (has (stroke, "dashes"))
    {
        // JUCE never returns for dashes without a length, and its counter then overflows and reads before the
        // array. The zeros in front keep those reads inside this buffer, so that it does the same every time.
        const auto dashes = fields::asArray (stroke["dashes"], "dashes");
        if (dashes.isEmpty())
            throw ScenarioError ("dashes must not be empty");
        std::vector<float> lengths ((size_t) dashes.size(), 0.0f);
        for (const auto& d : dashes)
            lengths.push_back ((float) fields::asNumber (d, "dashes[]"));
        type.createDashedStroke (outline, source, lengths.data() + dashes.size(), dashes.size(), {}, scale,
                                 has (stroke, "dash_offset") ? (float) fields::asNumber (stroke["dash_offset"], "dash_offset") : 0.0f);
    }
    else if (has (stroke, "arrowheads"))
    {
        const auto heads = fields::asArray (stroke["arrowheads"], "arrowheads");
        if (heads.size() != 4)
            throw ScenarioError ("arrowheads is [start width, start length, end width, end length]");
        float sizes[4];
        for (int i = 0; i < 4; ++i)
            sizes[i] = (float) fields::asNumber (heads[i], "arrowheads[]");
        type.createStrokeWithArrowheads (outline, source, sizes[0], sizes[1], sizes[2], sizes[3], {}, scale);
    }
    else
        type.createStrokedPath (outline, source, {}, scale);

    return describePath (outline, scale);
}

/** Dashes that are not all longer than zero may keep JUCE from ever returning. */
bool mayNotReturn (const juce::var& stroke)
{
    if (const auto* dashes = stroke["dashes"].getArray())
        for (const auto& d : *dashes)
            if (! (static_cast<double> (d) > 0))
                return true;
    return false;
}

juce::var strokeInChild (const juce::var& calls, const juce::var& stroke, float scale)
{
    auto request = makeObject();
    set (request, "calls", calls);
    set (request, "stroke", stroke);
    set (request, "scale", scale);

    const juce::TemporaryFile file (".json");
    const auto json = toCanonicalJson (request);
    if (! file.getFile().replaceWithData (json.data(), json.size()))
        throw ScenarioError ("cannot write " + file.getFile().getFullPathName());

    // A stroke takes milliseconds, so this is long enough to tell.
    ChildStep child ({ "path-stroke-step", file.getFile().getFullPathName() }, 10000);
    const auto answer = child.finish();
    if (has (answer, "scenario_error"))
        throw ScenarioError (answer["scenario_error"].toString());
    return answer;
}

class PathsKind final : public ScenarioKind
{
public:
    juce::String getPrefix() const override      { return "gfx/paths"; }
    juce::String getDescription() const override { return "Path shapes and PathStrokeType outlines, flattened to lines"; }
    juce::StringArray getOutputs() const override { return { "result.json" }; }

    Outcome run (const juce::var& scenario, const juce::File&, OutputSink& sink) override
    {
        juce::Array<juce::var> observed;
        juce::String where = "scales";

        try
        {
            std::vector<float> scales;
            for (const auto& s : fields::asArray (scenario["scales"], "scales"))
                scales.push_back ((float) fields::asNumber (s, "scales[]"));

            const auto addStroke = [&] (const juce::String& shape, const juce::var& calls, const juce::var& stroke)
            {
                const auto name = fields::asString (stroke["name"], "name");
                where += " " + name;
                for (const auto scale : scales)
                {
                    auto record = begin (shape, scale);
                    set (record, "stroke", name);
                    if (mayNotReturn (stroke))
                        copyFields (strokeInChild (calls, stroke, scale), record);
                    else
                        observeStep (record, [&] { return describeStroke (makePath (calls), stroke, scale); });
                    observed.add (record);
                }
            };

            if (has (scenario, "shapes"))
                for (const auto& shape : fields::asArray (scenario["shapes"], "shapes"))
                {
                    const auto name = fields::asString (shape["name"], "name");
                    where = "shape " + name;
                    for (const auto scale : scales)
                    {
                        auto record = begin (name, scale);
                        observeStep (record, [&] { return describePath (makePath (shape["calls"]), scale); });
                        observed.add (record);
                    }

                    if (has (scenario, "each_shape_strokes"))
                        for (const auto& stroke : fields::asArray (scenario["each_shape_strokes"], "each_shape_strokes"))
                        {
                            where = "shape " + name + ", stroke";
                            addStroke (name, shape["calls"], stroke);
                        }
                }

            if (has (scenario, "strokes"))
                for (const auto& stroke : fields::asArray (scenario["strokes"], "strokes"))
                {
                    where = "stroke";
                    const auto path = fields::asString (stroke["path"], "path");
                    if (! has (scenario["paths"], path))
                        throw ScenarioError ("no path '" + path + "'");
                    addStroke (path, scenario["paths"][juce::Identifier (path)], stroke);
                }
        }
        catch (const ScenarioError& e)
        {
            return Outcome::error (where + ": " + e.message());
        }

        return writeObservations (scenario, getPrefix(), observed, sink);
    }

private:
    static juce::var begin (const juce::String& path, float scale)
    {
        auto record = makeObject();
        set (record, "path", path);
        set (record, "scale", (double) scale);
        return record;
    }

    static void copyFields (const juce::var& from, juce::var& to)
    {
        for (const auto& field : fields::asObject (from, "answer"))
            set (to, field.name.toString(), field.value);
    }
};
} // namespace

std::unique_ptr<ScenarioKind> makePathsKind() { return std::make_unique<PathsKind>(); }

int runPathStrokeStep (const juce::File& requestFile)
{
    juce::var answer;
    try
    {
        juce::var request;
        if (const auto parsed = readJsonFile (requestFile, request); parsed.failed())
            throw ScenarioError (parsed.getErrorMessage());
        answer = describeStroke (makePath (request["calls"]), request["stroke"], (float) fields::asNumber (request["scale"], "scale"));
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
