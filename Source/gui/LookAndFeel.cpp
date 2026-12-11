#include "LookAndFeel.h"

#include "CatLogo.h"

namespace slitage::ui
{
namespace
{
    /** A closed outline through the midpoints of the traced points, with the points as control points. */
    template <size_t N>
    juce::Path smoothClosed (const float (&pts)[N][2])
    {
        auto pt = [&] (size_t i) { return juce::Point<float> (pts[i % N][0], pts[i % N][1]); };
        auto mid = [&] (size_t i) { return (pt (i) + pt (i + 1)) * 0.5f; };
        juce::Path p;
        p.startNewSubPath (mid (0));

        for (size_t i = 1; i <= N; ++i)
            p.quadraticTo (pt (i), mid (i));

        p.closeSubPath();
        return p;
    }

    const juce::Path& catLogoPath()
    {
        static const juce::Path path = []
        {
            juce::Path p;
            p.addPath (smoothClosed (catlogo::outline));
            p.addPath (smoothClosed (catlogo::leftEye));
            p.addPath (smoothClosed (catlogo::rightEye));
            p.setUsingNonZeroWinding (false);   // the eyes are holes
            return p;
        }();

        return path;
    }

    /** Lindra's lettering. */
    juce::Font wordmarkFont (float height)
    {
        return juce::Font (juce::FontOptions ("Mukta Mahee", "ExtraBold", height));
    }

    juce::Path rounded (juce::Rectangle<float> r, float corner)
    {
        juce::Path p;
        p.addRoundedRectangle (r, corner);
        return p;
    }

    /** A shadow inside a shape: the shadow of a frame around it, cast through the shape onto itself. */
    void innerShadow (juce::Graphics& g, const juce::Path& shape, juce::Colour colour, int radius, juce::Point<int> offset)
    {
        juce::Path frame;
        frame.addRectangle (shape.getBounds().expanded ((float) radius * 3.0f + 8.0f));
        frame.addPath (shape);
        frame.setUsingNonZeroWinding (false);

        juce::Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (shape);
        juce::DropShadow (colour, radius, offset).drawForPath (g, frame);
    }

    /** A soft-edged ellipse of white, as if blurred with a gaussian of the given width (sigma). */
    void softBlob (juce::Graphics& g, float cx, float cy, float rx, float ry, float alpha, float sigma)
    {
        const float outer = rx + 2.5f * sigma;
        juce::Graphics::ScopedSaveState state (g);
        g.addTransform (juce::AffineTransform::scale (1.0f, (ry + 2.5f * sigma) / outer, cx, cy));

        juce::ColourGradient grad (juce::Colours::white.withAlpha (alpha), cx, cy, juce::Colours::white.withAlpha (0.0f), cx + outer, cy, true);
        auto at = [&] (float r, float share)
        {
            const double t = juce::jlimit (0.0, 1.0, (double) (r / outer));

            if (t > 0.0 && t < 1.0)
                grad.addColour (t, juce::Colours::white.withAlpha (alpha * share));
        };

        at (rx - 2.0f * sigma, 0.98f);
        at (rx - sigma, 0.84f);
        at (rx, 0.5f);
        at (rx + sigma, 0.16f);
        g.setGradientFill (grad);
        g.fillEllipse (cx - outer, cy - outer, outer * 2.0f, outer * 2.0f);
    }

    juce::Path svgArc (float cx, float cy, float r, float fromDeg, float toDeg)
    {
        juce::Path p;
        p.addCentredArc (cx, cy, r, r, 0.0f, juce::degreesToRadians (fromDeg), juce::degreesToRadians (toDeg), true);
        return p;
    }

    /** Maps a drawing made in a view box of w x h onto area, kept in proportion and centred. */
    juce::AffineTransform viewBox (float w, float h, juce::Rectangle<float> area)
    {
        const float s = juce::jmin (area.getWidth() / w, area.getHeight() / h);
        return juce::AffineTransform::scale (s).translated (area.getCentreX() - w * s * 0.5f, area.getCentreY() - h * s * 0.5f);
    }
}

//==============================================================================
juce::ColourGradient Gel::gradient (juce::Rectangle<float> r) const
{
    juce::ColourGradient grad (top, 0.0f, r.getY(), bottom, 0.0f, r.getBottom(), false);
    grad.addColour (0.46, upper);
    grad.addColour (0.54, lower);
    return grad;
}

const Accent& Accents::byDeepColour (juce::Colour c) noexcept
{
    for (const auto* a : { &cassette, &codec, &global, &bypass, &update })
        if (a->deep == c)
            return *a;

    return header;
}

juce::Font makeFont (float height, bool bold)
{
    return makeFont (height, bold ? "Demi Bold" : "Medium");
}

juce::Font makeFont (float height, const char* style)
{
    return juce::Font (juce::FontOptions ("Avenir Next", juce::String (style), height));
}

float catLogoWidth (float height)
{
    return height * catlogo::aspect;
}

void drawCatLogo (juce::Graphics& g, juce::Rectangle<float> area)
{
    g.fillPath (catLogoPath(), juce::AffineTransform::scale (area.getHeight()).translated (area.getX(), area.getY()));
}

namespace
{
    /** The wordmark's letters as a path, placed as drawWordmark() draws them (empty if the font has none). */
    juce::Path wordmarkPath (const juce::String& text, juce::Rectangle<float> area, float inkHeight)
    {
        // Drawn as a path so it can be sized by its letters and given a touch of extra weight with a thin
        // stroke, as in Lindra. The height is measured from the baseline to the top of the letters (the 'g'
        // hangs below), so "Slitage" stands as tall as "Lindra" does.
        juce::GlyphArrangement ga;
        ga.addLineOfText (wordmarkFont (100.0f), text, 0.0f, 0.0f);   // baseline at y = 0
        juce::Path path;
        ga.createPath (path);
        const auto b = path.getBounds();

        if (b.isEmpty() || b.getY() >= 0.0f)
            return {};

        const float above = -b.getY();
        path.applyTransform (juce::AffineTransform::translation (-b.getX(), above * 0.5f)
                                 .scaled (inkHeight / above)
                                 .translated (area.getX(), area.getCentreY()));
        return path;
    }
}

float drawWordmark (juce::Graphics& g, const juce::String& text, juce::Rectangle<float> area, float inkHeight)
{
    const auto path = wordmarkPath (text, area, inkHeight);

    if (path.isEmpty())
        return area.getX();

    g.fillPath (path);
    g.strokePath (path, juce::PathStrokeType (inkHeight * 0.045f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    return path.getBounds().getRight();
}

float wordmarkRight (const juce::String& text, juce::Rectangle<float> area, float inkHeight)
{
    const auto path = wordmarkPath (text, area, inkHeight);
    return path.isEmpty() ? area.getX() : path.getBounds().getRight() + inkHeight * 0.0225f;   // with half the stroke
}

//==============================================================================
void drawSky (juce::Graphics& g, juce::Rectangle<float> area)
{
    // Drawn in the 1180 x 760 of the design and scaled to the area
    constexpr float W = 1180.0f, H = 760.0f;
    juce::Graphics::ScopedSaveState state (g);
    g.reduceClipRegion (area.toNearestInt());
    g.addTransform (juce::AffineTransform::scale (area.getWidth() / W, area.getHeight() / H).translated (area.getX(), area.getY()));

    juce::ColourGradient sky (juce::Colour (0xff1586d6), 0.0f, 0.0f, juce::Colour (0xfff4fcff), 0.0f, H, false);
    sky.addColour (0.2, juce::Colour (0xff3fa9ea));
    sky.addColour (0.5, juce::Colour (0xff8fd3f7));
    sky.addColour (0.78, juce::Colour (0xffd3f0fd));
    g.setGradientFill (sky);
    g.fillRect (0.0f, 0.0f, W, H);

    // The glow of a sun beyond the upper left corner
    {
        const float cx = 0.16f * W, cy = 0.02f * H;
        juce::Graphics::ScopedSaveState sun (g);
        g.addTransform (juce::AffineTransform::scale (1.0f, H / W, cx, cy));
        juce::ColourGradient glow (juce::Colours::white.withAlpha (0.75f), cx, cy, juce::Colours::white.withAlpha (0.0f), cx + 0.6f * W, cy, true);
        glow.addColour (0.35, juce::Colours::white.withAlpha (0.22f));
        g.setGradientFill (glow);
        g.fillRect (-W, -2.0f * W, 3.0f * W, 4.0f * W);
    }

    // Soft clouds: each a few blurred ellipses
    juce::Random rng (3);
    struct Cloud { float cx, cy, rx, ry, alpha; };
    const Cloud clouds[] = { { 170, 70, 210, 46, 0.8f }, { 420, 95, 160, 34, 0.7f }, { 760, 64, 240, 50, 0.75f }, { 1040, 110, 190, 40, 0.7f },
                             { 300, 610, 260, 60, 0.55f }, { 900, 640, 300, 70, 0.6f }, { 600, 330, 380, 80, 0.35f } };

    for (const auto& c : clouds)
    {
        softBlob (g, c.cx, c.cy, c.rx, c.ry, c.alpha, 16.0f);

        for (int i = 0; i < 3; ++i)
        {
            const float x = c.cx + (rng.nextFloat() - 0.5f) * c.rx;
            const float y = c.cy - (5.0f + rng.nextFloat() * (c.ry * 0.6f - 5.0f));
            const float rx = c.rx * (0.25f + 0.15f * rng.nextFloat());
            const float ry = c.ry * (0.6f + 0.3f * rng.nextFloat());
            softBlob (g, x, y, rx, ry, c.alpha * 0.8f, 16.0f);
        }
    }

    // A swoosh of green and teal light near the bottom, with a fine white line along it
    juce::Path swoosh;
    swoosh.startNewSubPath (-40, 700);
    swoosh.cubicTo (220, 560, 520, 610, 760, 520);
    swoosh.cubicTo (960, 445, 1100, 470, 1240, 400);
    swoosh.lineTo (1240, 470);
    swoosh.cubicTo (1080, 540, 940, 520, 760, 590);
    swoosh.cubicTo (540, 670, 240, 640, -40, 760);
    swoosh.closeSubPath();

    juce::ColourGradient aurora (juce::Colour (0x008af36a), -40.0f, 0.0f, juce::Colour (0x002fd0b0), 1240.0f, 0.0f, false);
    aurora.addColour (0.3, juce::Colour (0xff7be86a).withAlpha (0.55f));
    aurora.addColour (0.7, juce::Colour (0xff2fd0b0).withAlpha (0.45f));

    for (const auto [width, opacity] : { std::pair { 12.0f, 0.12f }, std::pair { 7.0f, 0.16f }, std::pair { 3.0f, 0.2f } })
    {
        auto soft = aurora;
        soft.multiplyOpacity (opacity);
        g.setGradientFill (soft);
        g.strokePath (swoosh, juce::PathStrokeType (width, juce::PathStrokeType::curved));
    }

    g.setGradientFill (aurora);
    g.fillPath (swoosh);

    juce::Path line;
    line.startNewSubPath (-40, 680);
    line.cubicTo (260, 575, 560, 600, 800, 505);
    line.cubicTo (980, 440, 1120, 455, 1240, 420);
    juce::ColourGradient white (juce::Colours::white.withAlpha (0.0f), -40.0f, 0.0f, juce::Colours::white.withAlpha (0.0f), 1240.0f, 0.0f, false);
    white.addColour (0.4, juce::Colours::white.withAlpha (0.63f));

    for (const auto [width, opacity] : { std::pair { 10.0f, 0.15f }, std::pair { 5.0f, 0.3f }, std::pair { 2.0f, 0.9f } })
    {
        auto soft = white;
        soft.multiplyOpacity (opacity);
        g.setGradientFill (soft);
        g.strokePath (line, juce::PathStrokeType (width, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
}

void drawHeaderBar (juce::Graphics& g, juce::Rectangle<float> r)
{
    juce::DropShadow (juce::Colour (0, 55, 115).withAlpha (0.38f), 12, { 0, 3 }).drawForRectangle (g, r.toNearestInt());
    g.setGradientFill (Gels::header.gradient (r));
    g.fillRect (r);
    g.setColour (juce::Colours::white.withAlpha (0.85f));
    g.fillRect (r.withHeight (1.0f));
    g.setColour (juce::Colour (0, 70, 140).withAlpha (0.45f));
    g.fillRect (r.withTop (r.getBottom() - 1.0f));
}

void drawGlassPanel (juce::Graphics& g, juce::Rectangle<float> r, float corner)
{
    const auto shape = rounded (r, corner);
    juce::DropShadow (juce::Colour (0, 58, 120).withAlpha (0.3f), 26, { 0, 12 }).drawForPath (g, shape);

    juce::ColourGradient fill (juce::Colours::white.withAlpha (0.86f), 0.0f, r.getY(), juce::Colour (226, 243, 253).withAlpha (0.76f), 0.0f, r.getBottom(), false);
    fill.addColour (0.55, juce::Colour (242, 250, 255).withAlpha (0.78f));
    g.setGradientFill (fill);
    g.fillPath (shape);

    g.setColour (juce::Colour (0, 85, 150).withAlpha (0.2f));
    g.drawRoundedRectangle (r.expanded (0.5f), corner + 0.5f, 1.0f);
    g.setColour (juce::Colours::white.withAlpha (0.55f));
    g.drawRoundedRectangle (r.reduced (0.5f), corner - 0.5f, 1.0f);

    // The lit top edge
    juce::Graphics::ScopedSaveState state (g);
    g.reduceClipRegion (r.withHeight (corner * 0.6f).toNearestInt());
    g.setColour (juce::Colours::white);
    g.drawRoundedRectangle (r.reduced (0.5f), corner - 0.5f, 1.2f);
}

void drawBand (juce::Graphics& g, juce::Rectangle<float> r, const Accent& accent, bool on)
{
    const float corner = 12.0f;
    const auto shape = rounded (r, corner);

    if (on)
        juce::DropShadow (accent.shadow, 7, { 0, 2 }).drawForPath (g, shape);

    g.setGradientFill ((on ? accent.band : Gels::off).gradient (r));
    g.fillPath (shape);

    juce::Graphics::ScopedSaveState state (g);
    g.reduceClipRegion (shape);
    g.setColour (juce::Colours::white.withAlpha (0.95f));
    g.drawRoundedRectangle (r.translated (0.0f, 0.5f).withTrimmedBottom (1.0f), corner, 1.0f);
    g.setColour ((on ? accent.deep : juce::Colour (0xff6f7e89)).darker (0.4f).withAlpha (0.35f));
    g.fillRect (r.withTop (r.getBottom() - 1.0f));
}

void drawGel (juce::Graphics& g, juce::Rectangle<float> r, const Gel& gel, float corner, bool outline, float shadow,
              bool highlighted, bool down)
{
    const auto shape = rounded (r, corner);

    if (shadow > 0.0f)
        juce::DropShadow (juce::Colour (0, 45, 100).withAlpha (shadow), 3, { 0, 1 }).drawForPath (g, shape);

    g.setGradientFill (gel.gradient (r));
    g.fillPath (shape);

    if (highlighted || down)
    {
        g.setColour (down ? juce::Colour (0, 40, 90).withAlpha (0.1f) : juce::Colours::white.withAlpha (0.2f));
        g.fillPath (shape);
    }

    {
        juce::Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (shape);
        g.setColour (juce::Colours::white.withAlpha (0.9f));
        g.drawRoundedRectangle (r.translated (0.0f, 0.5f).withTrimmedBottom (1.0f).reduced (0.3f, 0.0f), corner, 1.0f);
    }

    if (outline)
    {
        g.setColour (juce::Colour (0, 85, 150).withAlpha (0.3f));
        g.drawRoundedRectangle (r.expanded (0.5f), corner + 0.5f, 1.0f);
    }
}

void drawWell (juce::Graphics& g, juce::Rectangle<float> r, float corner)
{
    // The lit lip below the well
    g.setColour (juce::Colours::white.withAlpha (0.95f));
    g.fillRoundedRectangle (r.translated (0.0f, 1.0f), corner);

    const auto shape = rounded (r, corner);
    juce::ColourGradient fill (juce::Colour (0xfff8fdff), 0.0f, r.getY(), juce::Colour (0xffc7e7f8), 0.0f, r.getBottom(), false);
    fill.addColour (0.5, juce::Colour (0xffe3f4fd));
    g.setGradientFill (fill);
    g.fillPath (shape);

    innerShadow (g, shape, juce::Colour (0, 70, 130).withAlpha (0.25f), 7, { 0, 2 });
    g.setColour (juce::Colour (0, 90, 150).withAlpha (0.28f));
    g.drawRoundedRectangle (r.reduced (0.5f), corner - 0.5f, 1.0f);
}

void drawWellShine (juce::Graphics& g, juce::Rectangle<float> r, float corner)
{
    // The upper part of the glass catches the sky: rounded at the top, a wide flat curve at the bottom
    const float h = r.getHeight() * 0.46f, dip = 22.0f;
    juce::Path p;
    p.startNewSubPath (r.getX(), r.getY() + corner);
    p.quadraticTo (r.getX(), r.getY(), r.getX() + corner, r.getY());
    p.lineTo (r.getRight() - corner, r.getY());
    p.quadraticTo (r.getRight(), r.getY(), r.getRight(), r.getY() + corner);
    p.lineTo (r.getRight(), r.getY() + h - dip);
    p.quadraticTo (r.getRight(), r.getY() + h, r.getCentreX(), r.getY() + h);
    p.quadraticTo (r.getX(), r.getY() + h, r.getX(), r.getY() + h - dip);
    p.closeSubPath();

    g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (0.62f), 0.0f, r.getY(),
                                             juce::Colours::white.withAlpha (0.08f), 0.0f, r.getY() + h, false));
    g.fillPath (p);
}

void drawField (juce::Graphics& g, juce::Rectangle<float> r, float corner, bool highlighted)
{
    const auto shape = rounded (r, corner);
    g.setGradientFill (juce::ColourGradient (juce::Colours::white, 0.0f, r.getY(), juce::Colour (0xfff0f8fe), 0.0f, r.getBottom(), false));
    g.fillPath (shape);

    {
        // Its upper edge lies in shade
        juce::Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (shape);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0, 60, 110).withAlpha (0.2f), 0.0f, r.getY(),
                                                 juce::Colour (0, 60, 110).withAlpha (0.0f), 0.0f, r.getY() + 3.5f, false));
        g.fillRect (r.withHeight (4.0f));
    }

    g.setColour (juce::Colour (0, 85, 150).withAlpha (highlighted ? 0.5f : 0.22f));
    g.drawRoundedRectangle (r.expanded (0.5f), corner + 0.5f, 1.0f);
}

void drawDivider (juce::Graphics& g, float x, float top, float bottom)
{
    g.setColour (juce::Colour (0, 85, 150).withAlpha (0.16f));
    g.fillRect (x, top, 1.0f, bottom - top);
    g.setColour (juce::Colours::white.withAlpha (0.9f));
    g.fillRect (x + 1.0f, top, 1.0f, bottom - top);
}

void drawTextOnGel (juce::Graphics& g, const juce::String& text, juce::Rectangle<float> r, juce::Justification j, juce::Colour shadow, float alpha)
{
    g.setColour (shadow.withMultipliedAlpha (alpha));
    g.drawText (text, r.translated (0.0f, 1.0f), j, false);
    g.setColour (juce::Colours::white.withAlpha (alpha));
    g.drawText (text, r, j, false);
}

void drawGlassKnob (juce::Graphics& g, juce::Rectangle<float> area, float value, const Accent& accent, bool bipolar, bool hover)
{
    const float d = juce::jmin (area.getWidth(), area.getHeight());
    const auto box = area.withSizeKeepingCentre (d, d);
    const float cx = box.getCentreX(), cy = box.getCentreY();
    const float ring = juce::jmax (3.6f, d * 0.068f);
    const float R = d * 0.5f - ring * 0.5f - 1.0f;
    const float ro = R - ring * 0.5f - juce::jmax (3.5f, d * 0.075f);
    const float angle = -135.0f + 270.0f * juce::jlimit (0.0f, 1.0f, value);
    const juce::PathStrokeType stroke (ring, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);

    // The track, and the value on it
    const auto track = svgArc (cx, cy, R, -135.0f, 135.0f);
    g.setColour (juce::Colour (0xffd0e4f2));
    g.strokePath (track, stroke);
    g.setColour (juce::Colour (0, 70, 130).withAlpha (0.06f));
    g.strokePath (track, stroke, juce::AffineTransform::translation (0.0f, -0.6f));

    float a0 = -135.0f, a1 = angle;

    if (bipolar)
    {
        a0 = juce::jmin (0.0f, angle);
        a1 = juce::jmax (0.0f, angle);
    }

    if (a1 - a0 > 0.8f)
    {
        juce::ColourGradient arc (accent.light, box.getX(), box.getBottom(), accent.deep, box.getRight(), box.getY(), false);
        g.setGradientFill (hover ? juce::ColourGradient (accent.light.brighter (0.08f), box.getX(), box.getBottom(),
                                                         accent.deep.brighter (0.08f), box.getRight(), box.getY(), false)
                                 : arc);
        g.strokePath (svgArc (cx, cy, R, a0, a1), stroke);
    }

    // The glass: a soft shadow under it, a gradient that is lightest towards the top, a bright reflection
    // along its lower rim and a gloss over its upper half
    {
        const float sigma = d * 0.035f;
        const float oy = cy + d * 0.04f, outer = ro + 2.5f * sigma;
        const juce::Colour shade (0, 55, 110);
        juce::ColourGradient shadow (shade.withAlpha (0.42f), cx, oy, shade.withAlpha (0.0f), cx + outer, oy, true);
        shadow.addColour (juce::jlimit (0.0, 1.0, (double) ((ro - sigma) / outer)), shade.withAlpha (0.36f));
        shadow.addColour (juce::jlimit (0.0, 1.0, (double) (ro / outer)), shade.withAlpha (0.21f));
        shadow.addColour (juce::jlimit (0.0, 1.0, (double) ((ro + sigma) / outer)), shade.withAlpha (0.07f));
        g.setGradientFill (shadow);
        g.fillEllipse (cx - outer, oy - outer, outer * 2.0f, outer * 2.0f);
    }

    const auto orb = juce::Rectangle<float> (ro * 2.0f, ro * 2.0f).withCentre ({ cx, cy });
    juce::ColourGradient glass (juce::Colours::white, cx, cy - 0.4f * ro, juce::Colour (0xff8fbddc), cx + 1.44f * ro, cy - 0.4f * ro, true);
    glass.addColour (0.42, juce::Colour (0xffeff8fe));
    glass.addColour (0.8, juce::Colour (0xffc3dff2));
    g.setGradientFill (glass);
    g.fillEllipse (orb);
    g.setColour (juce::Colour (20, 88, 140).withAlpha (hover ? 0.6f : 0.42f));
    g.drawEllipse (orb.reduced (0.5f), 1.0f);

    g.setColour (juce::Colours::white.withAlpha (0.75f));
    g.strokePath (svgArc (cx, cy, ro * 0.84f, 110.0f, 250.0f),
                  juce::PathStrokeType (juce::jmax (1.0f, d * 0.02f), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    const auto gloss = juce::Rectangle<float> (ro * 1.4f, ro * 0.88f).withCentre ({ cx, cy - ro * 0.43f });
    g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (0.96f), 0.0f, gloss.getY(),
                                             juce::Colours::white.withAlpha (0.05f), 0.0f, gloss.getBottom(), false));
    g.fillEllipse (gloss);

    // The dot that points at the value
    const float rad = juce::degreesToRadians (angle);
    const juce::Point<float> dot (cx + ro * 0.66f * std::sin (rad), cy - ro * 0.66f * std::cos (rad));
    const float dr = juce::jmax (2.3f, d * 0.045f);
    g.setColour (accent.deep);
    g.fillEllipse (dot.x - dr, dot.y - dr, dr * 2.0f, dr * 2.0f);
    g.setColour (juce::Colours::white);
    g.drawEllipse (dot.x - dr, dot.y - dr, dr * 2.0f, dr * 2.0f, 1.3f);
}

void drawCassetteIcon (juce::Graphics& g, juce::Rectangle<float> area, juce::Colour c)
{
    const auto t = viewBox (22.0f, 15.0f, area);
    const float s = std::sqrt (std::abs (t.getDeterminant()));
    juce::Path shell, reels, base;
    shell.addRoundedRectangle (1.0f, 1.0f, 20.0f, 13.0f, 2.4f);
    reels.addEllipse (4.8f, 4.8f, 4.4f, 4.4f);
    reels.addEllipse (12.8f, 4.8f, 4.4f, 4.4f);
    base.startNewSubPath (5.0f, 14.0f);
    base.lineTo (6.5f, 11.0f);
    base.lineTo (15.5f, 11.0f);
    base.lineTo (17.0f, 14.0f);
    g.setColour (c);
    g.strokePath (shell, juce::PathStrokeType (1.6f * s), t);
    g.strokePath (reels, juce::PathStrokeType (1.4f * s), t);
    g.strokePath (base, juce::PathStrokeType (1.4f * s), t);
}

void drawCodecIcon (juce::Graphics& g, juce::Rectangle<float> area, juce::Colour c)
{
    const auto t = viewBox (21.0f, 15.0f, area);
    const float heights[] = { 5.0f, 9.0f, 13.0f, 8.0f, 11.0f };
    juce::Path bars;

    for (int i = 0; i < 5; ++i)
        bars.addRoundedRectangle (1.0f + (float) i * 4.0f, 14.0f - heights[i], 2.6f, heights[i], 1.0f);

    g.setColour (c);
    g.fillPath (bars, t);
}

void drawSwapIcon (juce::Graphics& g, juce::Rectangle<float> area, juce::Colour c)
{
    const auto t = viewBox (16.0f, 12.0f, area);
    const float s = std::sqrt (std::abs (t.getDeterminant()));
    juce::Path p;
    p.startNewSubPath (1.0f, 3.5f);   p.lineTo (13.0f, 3.5f);
    p.startNewSubPath (10.0f, 0.8f);  p.lineTo (13.0f, 3.5f);  p.lineTo (10.0f, 6.2f);
    p.startNewSubPath (15.0f, 8.5f);  p.lineTo (3.0f, 8.5f);
    p.startNewSubPath (6.0f, 5.8f);   p.lineTo (3.0f, 8.5f);   p.lineTo (6.0f, 11.2f);
    g.setColour (c);
    g.strokePath (p, juce::PathStrokeType (1.5f * s, juce::PathStrokeType::curved, juce::PathStrokeType::rounded), t);
}

void drawChevronDown (juce::Graphics& g, juce::Rectangle<float> area, juce::Colour c)
{
    const auto r = area.withSizeKeepingCentre (juce::jmin (area.getWidth(), 9.0f), juce::jmin (area.getHeight(), 5.0f));
    juce::Path v;
    v.addTriangle (r.getX(), r.getY(), r.getRight(), r.getY(), r.getCentreX(), r.getBottom());
    g.setColour (c);
    g.fillPath (v);
}

//==============================================================================
SlitageLookAndFeel::SlitageLookAndFeel()
{
    setColourScheme (getLightColourScheme());

    setColour (juce::ResizableWindow::backgroundColourId, juce::Colour (0xffbfe6fb));
    setColour (juce::PopupMenu::backgroundColourId, juce::Colour (0xfff7fcff));
    setColour (juce::PopupMenu::textColourId, Palette::ink);
    setColour (juce::PopupMenu::headerTextColourId, Palette::ink2);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, juce::Colour (0xffcdeafc));
    setColour (juce::PopupMenu::highlightedTextColourId, Palette::ink);
    setColour (juce::TextButton::buttonColourId, juce::Colours::white);
    setColour (juce::TextButton::buttonOnColourId, Accents::header.deep);
    setColour (juce::TextButton::textColourOffId, Palette::ink2);
    setColour (juce::TextButton::textColourOnId, juce::Colours::white);
    setColour (juce::TextEditor::backgroundColourId, juce::Colours::transparentWhite);
    setColour (juce::TextEditor::textColourId, Palette::ink);
    setColour (juce::TextEditor::outlineColourId, juce::Colours::transparentWhite);
    setColour (juce::TextEditor::focusedOutlineColourId, juce::Colours::transparentWhite);
    setColour (juce::TextEditor::highlightColourId, Accents::codec.light.withAlpha (0.45f));
    setColour (juce::TextEditor::highlightedTextColourId, Palette::ink);
    setColour (juce::CaretComponent::caretColourId, Accents::codec.deep);
    setColour (juce::TooltipWindow::backgroundColourId, juce::Colours::white);
    setColour (juce::TooltipWindow::textColourId, Palette::ink);
    setColour (juce::TooltipWindow::outlineColourId, Palette::hairline);
    setColour (juce::Slider::rotarySliderFillColourId, Accents::global.deep);
    setColour (juce::Label::textColourId, Palette::ink);
    setColour (juce::AlertWindow::backgroundColourId, juce::Colour (0xfff4fbff));
    setColour (juce::AlertWindow::textColourId, Palette::ink);
    setColour (juce::AlertWindow::outlineColourId, Palette::hairline);
}

void SlitageLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height, float pos,
                                           float, float, juce::Slider& slider)
{
    const auto& accent = Accents::byDeepColour (slider.findColour (juce::Slider::rotarySliderFillColourId));
    const bool bipolar = (bool) slider.getProperties().getWithDefault ("bipolar", false);
    const bool enabled = slider.isEnabled();

    if (! enabled)
        g.beginTransparencyLayer (0.5f);

    drawGlassKnob (g, juce::Rectangle<int> (x, y, width, height).toFloat(), pos, accent, bipolar, enabled && slider.isMouseOverOrDragging());

    if (! enabled)
        g.endTransparencyLayer();
}

void SlitageLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&, bool highlighted, bool down)
{
    const auto r = b.getLocalBounds().toFloat().reduced (1.0f);
    const bool header = (bool) b.getProperties().getWithDefault ("header", false);
    const bool on = b.getToggleState();
    const auto& accent = Accents::byDeepColour (b.findColour (juce::TextButton::buttonOnColourId));
    const auto& gel = on ? accent.selected : (header ? Gels::key : Gels::segment);

    if (! b.isEnabled())
        g.beginTransparencyLayer (0.55f);

    drawGel (g, r, gel, r.getHeight() * 0.5f, ! header, header ? 0.5f : 0.16f, highlighted && b.isEnabled(), down);

    if (! b.isEnabled())
        g.endTransparencyLayer();
}

void SlitageLookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& b, bool highlighted, bool)
{
    g.setFont (getTextButtonFont (b, b.getHeight()));
    const auto area = b.getLocalBounds().toFloat().reduced (6.0f, 0.0f);
    const bool header = (bool) b.getProperties().getWithDefault ("header", false);

    if (b.getToggleState())
    {
        const auto& accent = Accents::byDeepColour (b.findColour (juce::TextButton::buttonOnColourId));
        drawTextOnGel (g, b.getButtonText(), area, juce::Justification::centred, accent.textShadow, b.isEnabled() ? 1.0f : 0.6f);
        return;
    }

    g.setColour (! b.isEnabled() ? Palette::inkOff : (header || highlighted ? Palette::ink : Palette::ink2));
    g.drawFittedText (b.getButtonText(), area.toNearestInt(), juce::Justification::centred, 1, 0.8f);
}

juce::Font SlitageLookAndFeel::getTextButtonFont (juce::TextButton&, int buttonHeight)
{
    return makeFont (juce::jlimit (11.5f, 13.0f, (float) buttonHeight * 0.44f), true);
}

juce::Font SlitageLookAndFeel::getPopupMenuFont()
{
    return makeFont (15.0f);
}

void SlitageLookAndFeel::drawPopupMenuBackground (juce::Graphics& g, int width, int height)
{
    const auto r = juce::Rectangle<int> (width, height).toFloat();
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xfffbfeff), 0.0f, 0.0f, juce::Colour (0xffeaf6fe), 0.0f, r.getBottom(), false));
    g.fillRect (r);
    g.setColour (juce::Colour (0, 85, 150).withAlpha (0.35f));
    g.drawRect (r, 1.0f);
}

void SlitageLookAndFeel::drawTooltip (juce::Graphics& g, const juce::String& text, int width, int height)
{
    const auto r = juce::Rectangle<float> (0.0f, 0.0f, (float) width, (float) height);
    g.setGradientFill (juce::ColourGradient (juce::Colours::white, 0.0f, 0.0f, juce::Colour (0xffeaf6fe), 0.0f, r.getBottom(), false));
    g.fillRoundedRectangle (r, 9.0f);
    g.setColour (juce::Colour (0, 85, 150).withAlpha (0.35f));
    g.drawRoundedRectangle (r.reduced (0.5f), 9.0f, 1.0f);
    g.setColour (Palette::ink);
    g.setFont (makeFont (13.5f));
    g.drawFittedText (text, r.reduced (12.0f, 7.0f).toNearestInt(), juce::Justification::centredLeft, 10, 1.0f);
}

juce::Rectangle<int> SlitageLookAndFeel::getTooltipBounds (const juce::String& tipText, juce::Point<int> screenPos,
                                                           juce::Rectangle<int> parentArea)
{
    constexpr int maxWidth = 340;
    const auto font = makeFont (13.5f);
    juce::GlyphArrangement ga;
    ga.addFittedText (font, tipText, 0.0f, 0.0f, (float) maxWidth, 600.0f, juce::Justification::topLeft, 10, 1.0f);
    const auto textBounds = ga.getBoundingBox (0, -1, true);
    const int w = juce::jmin (maxWidth, (int) std::ceil (textBounds.getWidth())) + 26;
    const int h = (int) std::ceil (textBounds.getHeight()) + 16;

    return juce::Rectangle<int> (screenPos.x > parentArea.getCentreX() ? screenPos.x - (w + 12) : screenPos.x + 24,
                                 screenPos.y > parentArea.getCentreY() ? screenPos.y - (h + 6) : screenPos.y + 6,
                                 w, h)
        .constrainedWithin (parentArea);
}
} // namespace slitage::ui
