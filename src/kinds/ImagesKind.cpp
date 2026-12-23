// SPDX-License-Identifier: AGPL-3.0-only
// Scenario kind "gfx/images": decoded image files, convolution kernels, and the shadow and glow effects.
#include "Hashing.h"
#include "InputFiles.h"
#include "ScenarioKind.h"
#include "Steps.h"

#include <juce_graphics/juce_graphics.h>

namespace oracle
{
namespace
{
constexpr int maxSide = 1024;

juce::Colour asColour (const juce::var& v, const juce::String& what)
{
    const auto text = fields::asString (v, what);
    if (text.length() != 8 || ! text.containsOnly ("0123456789abcdef"))
        throw ScenarioError (what + " must be 8 lowercase hex digits (ARGB)");
    return juce::Colour ((juce::uint32) text.getHexValue64());
}

/** Images made here are software images on every platform, so that JUCE's own code does the drawing. */
juce::Image makeImage (int width, int height)
{
    return { juce::Image::ARGB, width, height, true, juce::SoftwareImageType() };
}

juce::Image makeSource (const juce::var& source)
{
    if (fields::asString (source["format"], "format") != "argb")
        throw ScenarioError ("format must be argb");

    auto image = makeImage ((int) fields::asInteger (source["width"], "width", 1, maxSide),
                            (int) fields::asInteger (source["height"], "height", 1, maxSide));
    for (const auto& fill : fields::asArray (source["fill"], "fill"))
    {
        const auto rect = fields::asArray (fill["rect"], "rect");
        if (rect.size() != 4)
            throw ScenarioError ("rect is [x, y, width, height]");
        const juce::Rectangle<int> area (fields::asInt (rect[0], "rect x"), fields::asInt (rect[1], "rect y"),
                                         fields::asInt (rect[2], "rect width", 0), fields::asInt (rect[3], "rect height", 0));
        if (! image.getBounds().contains (area))
            throw ScenarioError ("rect is outside the image");

        const auto colour = asColour (fill["argb"], "argb");
        for (int y = area.getY(); y < area.getBottom(); ++y)
            for (int x = area.getX(); x < area.getRight(); ++x)
                image.setPixelAt (x, y, colour);
    }
    return image;
}

/** "rows" has one string per row from the top: each pixel's unpremultiplied ARGB, separated by spaces. */
juce::var describeImage (const juce::Image& image)
{
    auto answer = makeObject();
    set (answer, "loaded", image.isValid());
    if (! image.isValid())
        return answer;

    set (answer, "width", image.getWidth());
    set (answer, "height", image.getHeight());
    set (answer, "has_alpha", image.hasAlphaChannel());
    if (image.getWidth() > maxSide || image.getHeight() > maxSide)
    {
        set (answer, "omitted", "the image is larger than " + juce::String (maxSide) + " pixels");
        return answer;
    }

    juce::Array<juce::var> rows;
    for (int y = 0; y < image.getHeight(); ++y)
    {
        juce::StringArray row;
        for (int x = 0; x < image.getWidth(); ++x)
            row.add (juce::String::toHexString ((int) image.getPixelAt (x, y).getARGB()).paddedLeft ('0', 8));
        rows.add (row.joinIntoString (" "));
    }
    set (answer, "rows", rows);
    return answer;
}

juce::var convolve (const juce::var& step)
{
    const auto size = (int) fields::asInteger (step["size"], "size", 1, 99);
    if (has (step, "gaussian_radius") == has (step, "values"))
        throw ScenarioError ("a convolve step needs either 'gaussian_radius' or 'values'");

    juce::ImageConvolutionKernel kernel (size);
    if (has (step, "gaussian_radius"))
        kernel.createGaussianBlur ((float) fields::asNumber (step["gaussian_radius"], "gaussian_radius"));
    else
    {
        const auto rows = fields::asArray (step["values"], "values");
        if (rows.size() != size)
            throw ScenarioError ("values must have 'size' rows");
        for (int y = 0; y < size; ++y)
        {
            const auto row = fields::asArray (rows[y], "values[]");
            if (row.size() != size)
                throw ScenarioError ("a row of values must have 'size' numbers");
            for (int x = 0; x < size; ++x)
                kernel.setKernelValue (x, y, (float) fields::asNumber (row[x], "values[][]"));
        }
    }

    const auto source = makeSource (step["source"]);
    auto result = makeImage (source.getWidth(), source.getHeight());
    kernel.applyToImage (result, source, result.getBounds());
    return describeImage (result);
}

juce::var applyEffect (const juce::var& step)
{
    const auto name = fields::asString (step["effect"], "effect");
    const auto colour = asColour (step["colour"], "colour");
    std::unique_ptr<juce::ImageEffectFilter> effect;

    if (name == "drop_shadow")
    {
        const auto offset = fields::asArray (step["offset"], "offset");
        if (offset.size() != 2)
            throw ScenarioError ("offset is [x, y]");
        auto shadow = std::make_unique<juce::DropShadowEffect>();
        shadow->setShadowProperties ({ colour, (int) fields::asInteger (step["radius"], "radius", 0, maxSide),
                                       { fields::asInt (offset[0], "offset x"), fields::asInt (offset[1], "offset y") } });
        effect = std::move (shadow);
    }
    else if (name == "glow")
    {
        auto glow = std::make_unique<juce::GlowEffect>();
        glow->setGlowProperties ((float) fields::asNumber (step["radius"], "radius"), colour);
        effect = std::move (glow);
    }
    else
        throw ScenarioError ("unknown effect '" + name + "'");

    auto source = makeSource (step["source"]);
    auto result = makeImage (source.getWidth(), source.getHeight());
    {
        juce::Graphics g (result);
        effect->applyEffect (source, g, 1.0f, 1.0f);
    }
    return describeImage (result);
}

class ImagesKind final : public ScenarioKind
{
public:
    juce::String getPrefix() const override      { return "gfx/images"; }
    juce::String getDescription() const override { return "ImageFileFormat::loadFrom, ImageConvolutionKernel, DropShadowEffect and GlowEffect: every pixel"; }
    juce::StringArray getOutputs() const override { return { "result.json" }; }

    Outcome run (const juce::var& scenario, const juce::File& scenarioFile, OutputSink& sink) override
    {
        return runSteps (scenario, getPrefix(), sink, [&] (const juce::String& op, const juce::var& step, juce::var& record)
        {
            if (op == "decode")
            {
                // From memory, so that JUCE sees no file name.
                const auto bytes = loadInput (findInput (step, scenarioFile.getParentDirectory()));
                set (record, "file_sha256", sha256Hex (bytes));
                observeStep (record, [&] { return describeImage (juce::ImageFileFormat::loadFrom (bytes.getData(), bytes.getSize())); });
            }
            else if (op == "convolve")
                observeStep (record, [&] { return convolve (step); });
            else if (op == "effect")
                observeStep (record, [&] { return applyEffect (step); });
            else
                throw ScenarioError ("unknown op '" + op + "'");
        });
    }
};
} // namespace

std::unique_ptr<ScenarioKind> makeImagesKind() { return std::make_unique<ImagesKind>(); }
} // namespace oracle
