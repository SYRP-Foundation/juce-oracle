// SPDX-License-Identifier: AGPL-3.0-only
// Scenario kind "gfx/render": what Graphics draws on an image with the software renderer.
#include "Pixels.h"
#include "ScenarioKind.h"
#include "Steps.h"

namespace oracle
{
namespace
{
void draw (juce::Graphics& g, const juce::var& item)
{
    const auto call = fields::asString (item["call"], "call");
    const auto args = fields::asArray (item["args"], "args");
    const auto expect = [&] (int count)
    {
        if (args.size() != count)
            throw ScenarioError (call + " takes " + juce::String (count) + " arguments");
    };
    const auto number = [&] (int i) { return (float) fields::asNumber (args[i], call + " argument"); };
    const auto whole = [&] (int i) { return fields::asInt (args[i], call + " argument"); };

    if (call == "addTransform")
    {
        expect (6);
        g.addTransform ({ number (0), number (1), number (2), number (3), number (4), number (5) });
    }
    else if (call == "reduceClipRegion")
    {
        expect (4);
        g.reduceClipRegion (juce::Rectangle<int> (whole (0), whole (1), whole (2), whole (3)));
    }
    else if (call == "setColour")
    {
        expect (1);
        g.setColour (asColour (args[0], "colour"));
    }
    else if (call == "setGradientFill")
    {
        expect (7);
        g.setGradientFill ({ asColour (args[0], "colour"), number (1), number (2), asColour (args[3], "colour"),
                             number (4), number (5), fields::asBool (args[6], "isRadial") });
    }
    else if (call == "fillAll")
    {
        expect (0);
        g.fillAll();
    }
    else
        throw ScenarioError ("unknown call '" + call + "'");
}

juce::var render (const juce::var& item)
{
    auto image = makeImage ((int) fields::asInteger (item["width"], "width", 1, maxSide),
                            (int) fields::asInteger (item["height"], "height", 1, maxSide));
    {
        juce::Graphics g (image);
        for (const auto& call : fields::asArray (item["calls"], "calls"))
            draw (g, call);
    }

    const juce::Image::BitmapData data (image, juce::Image::BitmapData::readOnly);
    auto answer = makeObject();
    set (answer, "rows", pixelRows (image, [&] (int x, int y) { return image.getPixelAt (x, y).getARGB(); }));
    set (answer, "premultiplied_rows", pixelRows (image, [&] (int x, int y)
    {
        const auto& p = *reinterpret_cast<const juce::PixelARGB*> (data.getPixelPointer (x, y));
        return ((juce::uint32) p.getAlpha() << 24) | ((juce::uint32) p.getRed() << 16)
             | ((juce::uint32) p.getGreen() << 8) | (juce::uint32) p.getBlue();
    }));
    return answer;
}

class RenderKind final : public ScenarioKind
{
public:
    juce::String getPrefix() const override      { return "gfx/render"; }
    juce::String getDescription() const override { return "Clips, transforms and gradients drawn by the software renderer: every pixel"; }
    juce::StringArray getOutputs() const override { return { "result.json" }; }

    Outcome run (const juce::var& scenario, const juce::File&, OutputSink& sink) override
    {
        juce::Array<juce::var> observed;
        juce::String where = "cases";
        try
        {
            const auto cases = fields::asArray (scenario["cases"], "cases");
            for (int i = 0; i < cases.size(); ++i)
            {
                where = "cases[" + juce::String (i) + "]";
                auto record = makeObject();
                set (record, "name", fields::asString (cases[i]["name"], "name"));
                observeStep (record, [&] { return render (cases[i]); });
                observed.add (record);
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

std::unique_ptr<ScenarioKind> makeRenderKind() { return std::make_unique<RenderKind>(); }
} // namespace oracle
