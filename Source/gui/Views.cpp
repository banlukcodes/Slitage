#include "Views.h"

#include "../PluginProcessor.h"
#include "LookAndFeel.h"
#include "Silver.h"

namespace slitage::ui
{
namespace
{
    float raw (SlitageAudioProcessor& p, const char* id)
    {
        return p.apvts.getRawParameterValue (id)->load (std::memory_order_relaxed);
    }

    // ---- the VU scale -----------------------------------------------------------------------------
    constexpr double vuScaleEnd = 1.4125375446227544;   // +3 VU, the end of the scale
    constexpr float vuMaxAngle = 0.733f;                // the scale spans 42 degrees either side

    /** The needle's angle (radians, clockwise from straight up) at a deflection (1 = 0 VU). The
        deflection is proportional to voltage, as on every VU meter. */
    float vuAngle (double deflection) noexcept
    {
        return (float) (-vuMaxAngle + 2.0 * vuMaxAngle * deflection / vuScaleEnd);
    }

    double vuToDeflection (double vu) noexcept   { return std::pow (10.0, vu / 20.0); }

    /** The mirror along the VU scale: a band of polished silver under the needle's path. */
    juce::Path vuMirror (const VuMeterView::Geometry& geo)
    {
        const float r = geo.radius - 4.5f;
        juce::Path arc, band;
        arc.addCentredArc (geo.pivot.x, geo.pivot.y, r, r, 0.0f, vuAngle (vuToDeflection (-20.0)), vuAngle (vuScaleEnd), true);
        juce::PathStrokeType (5.0f, juce::PathStrokeType::curved, juce::PathStrokeType::butt).createStrokedPath (band, arc);
        return band;
    }

    /** The VU needle pointing straight up from the origin: blued steel, tapering to a fine point. */
    juce::Path vuNeedle (float length)
    {
        juce::Path needle;
        needle.startNewSubPath (-1.8f, 0.0f);
        needle.lineTo (-0.45f, -length);
        needle.lineTo (0.45f, -length);
        needle.lineTo (1.8f, 0.0f);
        needle.closeSubPath();
        return needle;
    }

    // ---- the oscilloscope ---------------------------------------------------------------------------
    /** Amplitude per division (1 = full scale): 1-2-5 steps, the last fitting full scale in 4 divisions. */
    constexpr std::array<float, 9> scopeSteps { { 0.001f, 0.002f, 0.005f, 0.01f, 0.02f, 0.05f, 0.1f, 0.2f, 0.25f } };

    // ---- the instruments: enamel dials behind glass, set into the silver -------------------------------
    // Ink: the input in pale silver grey, each output in a deep ink of its section's colour
    const juce::Colour inkIn { 0xffaab0b7 }, inkTape { 0xff1d3047 }, inkCodec { 0xff452a63 };

    // Blued steel, as on the hands of a watch. Its colour comes from a thin film of oxide, the same kind
    // of colour as the tarnish on the silver.
    const juce::Colour bluedLight { 0xff6f9de0 }, bluedSteel { 0xff1f3e72 }, bluedDark { 0xff0c1a33 };

    // Warm white enamel, as on the dial of a watch
    const juce::Colour enamel { 0xfff7f5ef };

    constexpr float frameWidth = 8.0f;      // the silver frame around a rectangular dial
    constexpr float legendHeight = 17.0f;   // the strip below an instrument where its legend is engraved
    constexpr float gonioRing = 13.0f;      // the silver ring around the goniometer's round dial

    /** Words engraved in the silver, like the names of the controls. */
    void engrave (juce::Graphics& g, const juce::String& text, juce::Rectangle<float> area, juce::Justification justification)
    {
        g.setFont (makeFont (10.0f, "Demi Bold").withExtraKerningFactor (0.12f));
        g.setColour (juce::Colours::white.withAlpha (0.55f));
        g.drawText (text, area.translated (0.0f, 1.0f), justification, false);
        g.setColour (Palette::textDim);
        g.drawText (text, area, justification, false);
    }

    /** The key to a trace: a word engraved in the silver and a short stroke of the ink. The stroke starts
        at least textWidth after the word's start, so stacked keys line up. Returns the width used. */
    float engraveKey (juce::Graphics& g, const char* text, juce::Colour ink, juce::Point<float> leftCentre, float textWidth = 0.0f)
    {
        const auto font = makeFont (10.0f, "Demi Bold").withExtraKerningFactor (0.12f);
        const float w = juce::jmax (textWidth, juce::GlyphArrangement::getStringWidth (font, text) + 2.0f);
        engrave (g, text, { leftCentre.x, leftCentre.y - 7.0f, w + 4.0f, 14.0f }, juce::Justification::centredLeft);
        g.setColour (ink);
        g.fillRoundedRectangle (juce::Rectangle<float> (16.0f, 2.6f).withPosition (leftCentre.x + w + 5.0f, leftCentre.y - 1.3f), 1.3f);
        return w + 5.0f + 16.0f;
    }

    /** Enamel in a shape: a little lighter towards the middle. */
    void fillEnamel (juce::Graphics& g, const juce::Path& shape, juce::Rectangle<float> b)
    {
        g.setColour (enamel);
        g.fillPath (shape);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xfffdfcfa), b.getCentreX(), b.getCentreY(),
                                                 juce::Colour (0x00fdfcfa), b.getX(), b.getY(), true));
        g.fillPath (shape);
    }

    /** A frame of tarnished silver, the same metal as the plates, around a rectangular dial. Returns the
        opening, where the frame turns down to the dial in a chamfer. */
    juce::Rectangle<float> drawFrame (juce::Graphics& g, juce::Rectangle<float> r, uint32_t seed)
    {
        silver::drawPlate (g, r, 9.0f, seed, 0.9f);

        const auto window = r.reduced (frameWidth);
        juce::Path chamfer;
        chamfer.addRoundedRectangle (window.expanded (2.5f), 6.0f);
        chamfer.addRoundedRectangle (window, 4.0f);
        chamfer.setUsingNonZeroWinding (false);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff6c7178), 0.0f, window.getY() - 2.5f,
                                                 juce::Colour (0xfff2f4f5), 0.0f, window.getBottom() + 2.5f, false));
        g.fillPath (chamfer);
        g.setColour (juce::Colour (0xff2c2f33).withAlpha (0.75f));
        g.drawRoundedRectangle (window.expanded (0.5f), 4.5f, 1.0f);
        return window;
    }

    /** What the glass mirrors, at the same slant as the gloss on the plates: the room, a little darker, and
        a window in it as a broad light band. On white enamel a reflection shows only against something
        darker, so the room around the band is what makes the glass visible. */
    void drawReflection (juce::Graphics& g, juce::Rectangle<float> b)
    {
        const juce::Point<float> from (b.getX(), b.getY()), to (b.getX() + b.getWidth() * 0.55f, b.getY() + b.getHeight() * 0.75f);

        juce::ColourGradient room (juce::Colours::black.withAlpha (0.03f), from.x, from.y, juce::Colours::black.withAlpha (0.045f), to.x, to.y, false);
        room.addColour (0.18, juce::Colours::black.withAlpha (0.0f));
        room.addColour (0.38, juce::Colours::black.withAlpha (0.0f));
        room.addColour (0.62, juce::Colours::black.withAlpha (0.04f));
        g.setGradientFill (room);
        g.fillRect (b);

        juce::ColourGradient window (juce::Colours::white.withAlpha (0.0f), from.x, from.y, juce::Colours::white.withAlpha (0.0f), to.x, to.y, false);
        window.addColour (0.2, juce::Colours::white.withAlpha (0.0f));
        window.addColour (0.27, juce::Colours::white.withAlpha (0.22f));
        window.addColour (0.34, juce::Colours::white.withAlpha (0.08f));
        window.addColour (0.4, juce::Colours::white.withAlpha (0.0f));
        g.setGradientFill (window);
        g.fillRect (b);
    }

    /** The glass over a rectangular dial, and the recess it lies in: the frame's shadow along the top and
        the left, and the reflection. */
    void drawGlass (juce::Graphics& g, const juce::Path& window, juce::Rectangle<float> b)
    {
        juce::Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (window);
        g.setGradientFill (juce::ColourGradient (juce::Colours::black.withAlpha (0.17f), 0.0f, b.getY(),
                                                 juce::Colours::black.withAlpha (0.0f), 0.0f, b.getY() + 10.0f, false));
        g.fillRect (b.withHeight (10.0f));
        g.setGradientFill (juce::ColourGradient (juce::Colours::black.withAlpha (0.08f), b.getX(), 0.0f,
                                                 juce::Colours::black.withAlpha (0.0f), b.getX() + 7.0f, 0.0f, false));
        g.fillRect (b.withWidth (7.0f));
        drawReflection (g, b);
    }

    /** The glass over a round dial: the ring's shadow, deepest at the upper left, and the reflection. */
    void drawRoundGlass (juce::Graphics& g, juce::Rectangle<float> e)
    {
        const auto c = e.getCentre();
        const float r = e.getWidth() * 0.5f;
        juce::Path disc;
        disc.addEllipse (e);
        juce::Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (disc);
        juce::ColourGradient shade (juce::Colours::transparentBlack, c.x + r * 0.05f, c.y + r * 0.08f,
                                    juce::Colours::black.withAlpha (0.2f), c.x + r * 1.09f, c.y + r * 0.08f, true);
        shade.addColour (0.86, juce::Colours::transparentBlack);
        g.setGradientFill (shade);
        g.fillEllipse (e);
        drawReflection (g, e);
    }

    /** A label on a dial while its section is off. */
    void drawOffLabel (juce::Graphics& g, juce::Rectangle<float> dial, const char* text, float visibility)
    {
        const auto font = makeFont (11.0f, "Demi Bold").withExtraKerningFactor (0.2f);
        const auto label = juce::Rectangle<float> (juce::GlyphArrangement::getStringWidth (font, text) + 24.0f, 22.0f).withCentre (dial.getCentre());
        g.setColour (enamel.withAlpha (visibility));
        g.fillRoundedRectangle (label, 4.0f);
        g.setColour (juce::Colours::black.withAlpha (0.12f * visibility));
        g.drawRoundedRectangle (label.reduced (0.5f), 4.0f, 0.8f);
        g.setColour (Palette::textFaint.withAlpha (visibility));
        g.setFont (font);
        g.drawText (text, label, juce::Justification::centred, false);
    }

    /** v at a fractional position, linearly interpolated. */
    float sampleAt (const std::vector<float>& v, double t) noexcept
    {
        const auto i = (size_t) t;
        const float f = (float) (t - (double) i);
        return v[i] + f * (v[i + 1] - v[i]);
    }

    // ---- the sections ---------------------------------------------------------------------------------
    const char* sectionName (dsp::Section s)
    {
        switch (s)
        {
            case dsp::Section::tube:  return "TUBE";
            case dsp::Section::tape:  return "TAPE";
            case dsp::Section::codec: break;
        }

        return "CODEC";
    }

    juce::Colour sectionColour (dsp::Section s)
    {
        switch (s)
        {
            case dsp::Section::tube:  return Palette::tube;
            case dsp::Section::tape:  return Palette::tape;
            case dsp::Section::codec: break;
        }

        return Palette::codec;
    }
}

//==============================================================================
void CachedLayer::draw (juce::Graphics& g, int width, int height, const std::function<void (juce::Graphics&)>& paintLayer)
{
    if (width <= 0 || height <= 0)
        return;

    // Drawn at the resolution of the screen (the window's scale and the display's), then shown 1:1
    float scale = juce::jlimit (1.0f, 8.0f, g.getInternalContext().getPhysicalPixelScaleFactor());

    if (step > 0.0f)
        scale = std::ceil (scale / step - 0.001f) * step;

    const int pw = juce::roundToInt ((float) width * scale), ph = juce::roundToInt ((float) height * scale);

    if (! image.isValid() || image.getWidth() != pw || image.getHeight() != ph)
    {
        image = juce::Image (juce::Image::ARGB, pw, ph, true);
        juce::Graphics ig (image);
        ig.addTransform (juce::AffineTransform::scale ((float) pw / (float) width, (float) ph / (float) height));
        paintLayer (ig);
    }

    juce::Graphics::ScopedSaveState state (g);
    g.setImageResamplingQuality (step > 0.0f ? juce::Graphics::highResamplingQuality : juce::Graphics::mediumResamplingQuality);
    g.drawImageTransformed (image, juce::AffineTransform::scale ((float) width / (float) pw, (float) height / (float) ph));
}

//==============================================================================
void PlateDisplay::fillPlate (juce::Graphics& g) const
{
    if (paintPlate)
    {
        juce::Graphics::ScopedSaveState state (g);
        g.addTransform (juce::AffineTransform::translation ((float) -getX(), (float) -getY()));
        paintPlate (g);
    }
    else
    {
        g.fillAll (Palette::panel);
    }
}

//==============================================================================
VuMeterView::VuMeterView (SlitageAudioProcessor& p) : proc (p)
{
    // What came in while no one was looking is not the level now
    std::array<double, 2> stale {};
    proc.getEngine().tube.vu.take (stale);

    setTooltip ("Grid level, VU ballistics (IEC 60268-17). 0 VU: the peaks of a sine reach the grid-current point.");
}

VuMeterView::Geometry VuMeterView::geometry() const
{
    Geometry geo;
    geo.bezel = getLocalBounds().toFloat().withTrimmedBottom (legendHeight);
    geo.face = geo.bezel.reduced (frameWidth);   // the opening of drawFrame()
    const auto f = geo.face;
    geo.capRadius = juce::jlimit (7.0f, 12.0f, f.getHeight() * 0.055f);

    // As large as the dial allows, with room outside the scale for the numbers and the - and + signs, and
    // the washer over the pivot whole above the bottom edge. On a narrow dial the pivot comes up halfway
    // towards the scale, so the dial is not empty at the top.
    constexpr float outside = 26.0f, margin = 10.0f;
    const float lowest = f.getBottom() - geo.capRadius - 5.0f;
    const float byWidth = (f.getWidth() * 0.5f - 10.0f) / std::sin (vuMaxAngle + 0.1f) - outside;
    const float byHeight = lowest - f.getY() - outside - margin;
    geo.radius = juce::jmax (30.0f, juce::jmin (byWidth, byHeight));
    geo.pivot = { f.getCentreX(), lowest - 0.5f * (byHeight - geo.radius) };
    return geo;
}

void VuMeterView::advance (float dt)
{
    auto& tap = proc.getEngine().tube.vu;
    std::array<double, 2> mean {};

    if (tap.take (mean) > 0)
    {
        input = std::max (mean[0], mean[1]);
        sinceAudio = 0.0f;
    }
    else if ((sinceAudio += dt) > 0.25f)
    {
        input = 0.0;   // no audio for a while: the host has stopped, and the needle returns to rest
    }

    // Between blocks of audio the input is held, so large host buffers do not make the needle pulse
    needle.advance (input, (double) dt);

    const bool on = raw (proc, params::tubeOn) > 0.5f;
    dim = approach (dim, on ? 0.0f : 1.0f, dt, 0.08f);
    const float angle = vuAngle (needle.deflection());

    if (std::abs (angle - paintedAngle) > 2.0e-4f || std::abs (dim - paintedDim) > 0.004f)
    {
        paintedAngle = angle;
        paintedDim = dim;
        repaint();
    }
}

void VuMeterView::paintFace (juce::Graphics& g, const Geometry& geo) const
{
    drawFrame (g, geo.bezel, 11u);

    const auto f = geo.face;
    const float R = geo.radius;
    juce::Path dial;
    dial.addRoundedRectangle (f, geo.faceCorner);
    fillEnamel (g, dial, f);

    const auto ink = Palette::meterInk, red = Palette::meterRed;

    auto arc = [&] (double d0, double d1, float r, float thickness, juce::Colour c)
    {
        juce::Path p;
        p.addCentredArc (geo.pivot.x, geo.pivot.y, r, r, 0.0f, vuAngle (d0), vuAngle (d1), true);
        g.setColour (c);
        g.strokePath (p, juce::PathStrokeType (thickness, juce::PathStrokeType::curved, juce::PathStrokeType::butt));
    };

    // The mirror under the needle's path, as on a precision meter: the needle is read where it covers its
    // own reflection, so the eye is straight in front of it and the reading has no parallax. It mirrors
    // the room in soft bands, like the silver around it.
    {
        const auto band = vuMirror (geo);
        const auto b = band.getBounds();
        juce::ColourGradient mirror (juce::Colour (0xffc3c8cd), b.getX(), 0.0f, juce::Colour (0xffb4bac0), b.getRight(), 0.0f, false);
        mirror.addColour (0.22, juce::Colour (0xffe9ecee));
        mirror.addColour (0.36, juce::Colour (0xfffbfcfc));
        mirror.addColour (0.44, juce::Colour (0xffa1a8af));
        mirror.addColour (0.63, juce::Colour (0xffdfe3e6));
        mirror.addColour (0.8, juce::Colour (0xff9ea5ac));
        g.setGradientFill (mirror);
        g.fillPath (band);
        g.setColour (juce::Colours::black.withAlpha (0.28f));
        g.strokePath (band, juce::PathStrokeType (0.6f));
    }

    // The red zone above 0 VU, and the scale line from -20 to +3
    arc (1.0, vuScaleEnd, R + 2.0f, 3.5f, red);
    arc (vuToDeflection (-20.0), vuScaleEnd, R, 1.0f, ink);

    struct Mark
    {
        float vu;
        bool major;
    };

    static constexpr Mark marks[] = { { -20.0f, true }, { -10.0f, true }, { -9.0f, false }, { -8.0f, false }, { -7.0f, true },
                                      { -6.0f, false }, { -5.0f, true }, { -4.0f, false }, { -3.0f, true }, { -2.5f, false },
                                      { -2.0f, true }, { -1.5f, false }, { -1.0f, true }, { -0.5f, false }, { 0.0f, true },
                                      { 0.5f, false }, { 1.0f, true }, { 1.5f, false }, { 2.0f, true }, { 2.5f, false },
                                      { 3.0f, true } };
    const auto numberFont = makeFont (juce::jlimit (10.0f, 13.5f, R * 0.082f), "Medium");
    g.setFont (numberFont);

    for (const auto& m : marks)
    {
        const float a = vuAngle (vuToDeflection (m.vu));
        const float length = m.major ? 10.0f : 5.5f;
        g.setColour (m.vu >= 0.0f ? red : ink);
        g.drawLine (juce::Line<float> (geo.at (a, R), geo.at (a, R + length)), m.major ? 1.2f : 0.8f);

        if (m.major)
            g.drawText (juce::String (juce::roundToInt (std::abs (m.vu))),
                        juce::Rectangle<float> (30.0f, 16.0f).withCentre (geo.at (a, R + length + 9.0f)),
                        juce::Justification::centred, false);
    }

    g.setFont (makeFont (numberFont.getHeight() * 1.35f, "Medium"));
    g.setColour (ink);
    g.drawText (utf8 ("\xe2\x80\x93"), juce::Rectangle<float> (24.0f, 20.0f).withCentre (geo.at (vuAngle (vuToDeflection (-20.0)) - 0.12f, R + 19.0f)),
                juce::Justification::centred, false);
    g.setColour (red);
    g.drawText ("+", juce::Rectangle<float> (24.0f, 20.0f).withCentre (geo.at (vuAngle (vuScaleEnd) + 0.11f, R + 19.0f)),
                juce::Justification::centred, false);

    // The percent scale inside the mirror: the needle reads voltage, so 50 % is -6 VU and 10 % is -20 VU
    const float rp = R - 13.0f;
    arc (0.0, 1.0, rp, 0.7f, ink.withAlpha (0.55f));
    g.setFont (makeFont (juce::jlimit (8.5f, 10.0f, R * 0.06f), "Medium"));

    for (int pct = 0; pct <= 100; pct += 20)
    {
        const float a = vuAngle (pct / 100.0);
        g.setColour (ink.withAlpha (0.55f));
        g.drawLine (juce::Line<float> (geo.at (a, rp), geo.at (a, rp - 4.5f)), 0.8f);
        g.setColour (ink.withAlpha (0.62f));
        g.drawText (juce::String (pct), juce::Rectangle<float> (28.0f, 12.0f).withCentre (geo.at (a, rp - 12.0f)),
                    juce::Justification::centred, false);
    }

    g.setColour (ink);
    g.setFont (makeFont (juce::jlimit (14.0f, 20.0f, f.getHeight() * 0.085f), "Medium").withExtraKerningFactor (0.18f));
    g.drawText ("VU", juce::Rectangle<float> (120.0f, 40.0f).withCentre (geo.at (0.0f, R * 0.45f)), juce::Justification::centred, false);

    // What it measures, engraved in the silver below the instrument
    engrave (g, "GRID LEVEL", getLocalBounds().toFloat().removeFromBottom (legendHeight).withTrimmedLeft (4.0f).withTrimmedTop (2.0f),
             juce::Justification::centredLeft);
}

void VuMeterView::paint (juce::Graphics& g)
{
    fillPlate (g);
    const auto geo = geometry();
    face.draw (g, getWidth(), getHeight(), [this, &geo] (juce::Graphics& fg) { paintFace (fg, geo); });

    juce::Path window;
    window.addRoundedRectangle (geo.face, geo.faceCorner);
    juce::Graphics::ScopedSaveState state (g);
    g.reduceClipRegion (window);

    // The needle and its shadow on the dial. Seen straight on, as a screen always is, the needle covers
    // its reflection in the mirror.
    const float a = vuAngle (needle.deflection());
    auto shape = vuNeedle (geo.radius + 11.0f);
    shape.applyTransform (juce::AffineTransform::rotation (a).translated (geo.pivot));

    g.setColour (juce::Colours::black.withAlpha (0.14f));
    g.fillPath (shape, juce::AffineTransform::translation (2.0f, 2.6f));

    // Blued steel: deep blue, lighter where the edge on the lit side catches the light
    const juce::Point<float> across (std::cos (a), std::sin (a));
    juce::ColourGradient steel (bluedLight, geo.pivot.x - across.x * 1.8f, geo.pivot.y - across.y * 1.8f,
                                bluedDark, geo.pivot.x + across.x * 1.8f, geo.pivot.y + across.y * 1.8f, false);
    steel.addColour (0.45, bluedSteel);
    g.setGradientFill (steel);
    g.fillPath (shape);

    // A flat washer of silver over the pivot, turned on a lathe, with a blued screw in the middle
    const float wr = geo.capRadius;
    const auto washer = juce::Rectangle<float> (wr * 2.0f, wr * 2.0f).withCentre (geo.pivot);
    g.setColour (juce::Colours::black.withAlpha (0.2f));
    g.fillEllipse (washer.translated (1.2f, 1.8f));
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xfff8f9fa), washer.getX() + wr * 0.62f, washer.getY() + wr * 0.55f,
                                             juce::Colour (0xff8f969d), washer.getRight(), washer.getBottom(), true));
    g.fillEllipse (washer);
    g.setColour (juce::Colours::black.withAlpha (0.07f));
    g.drawEllipse (washer.reduced (wr * 0.22f), 0.6f);
    g.drawEllipse (washer.reduced (wr * 0.42f), 0.6f);
    silver::drawBlotches (g, washer, 77u, 0.6f);
    g.setColour (juce::Colours::black.withAlpha (0.42f));
    g.drawEllipse (washer.reduced (0.4f), 0.8f);

    const auto screw = juce::Rectangle<float> (wr * 0.6f, wr * 0.6f).withCentre (geo.pivot);
    g.setGradientFill (juce::ColourGradient (bluedLight, screw.getX(), screw.getY(), bluedDark, screw.getRight(), screw.getBottom(), false));
    g.fillEllipse (screw);
    g.setColour (juce::Colours::black.withAlpha (0.35f));
    g.drawEllipse (screw, 0.5f);

    // Switched off: the dial fades behind the glass
    if (dim > 0.002f)
    {
        g.setColour (enamel.withAlpha (0.55f * dim));
        g.fillPath (window);
    }

    drawGlass (g, window, geo.face);
}

//==============================================================================
ScopeView::ScopeView (SlitageAudioProcessor& p) : proc (p)
{
    logPerDivision = std::log (scopeSteps[(size_t) step]);
    setTooltip ("Tape input (grey) and output (blue), time-aligned. 2 ms per division.");
}

juce::Rectangle<float> ScopeView::screenArea() const
{
    return getLocalBounds().toFloat().withTrimmedBottom (legendHeight).reduced (frameWidth);   // the opening of drawFrame()
}

float ScopeView::capture()
{
    auto& tap = proc.getEngine().tapeScope;
    const double fs = tap.getSampleRate();

    if (std::abs (fs - rate) > 0.5 || in.empty())
    {
        rate = fs;
        window = juce::jmax (64, juce::roundToInt (divisionsX * secondsPerDivision * fs));
        search = juce::jmax (64, juce::roundToInt (0.025 * fs));
        const auto n = (size_t) (window + search + 2);
        in.assign (n, 0.0f);
        out.assign (n, 0.0f);
        lowpassed.assign (n, 0.0f);
        lastWritten = -1;
        hasSignature = false;
    }

    const int n = (int) in.size();
    const int64_t written = tap.read (in.data(), out.data(), n);

    if (written == lastWritten)
        return -1.0f;

    lastWritten = written;

    // The trigger follows the input with its DC removed and its treble filtered off (two one-pole
    // lowpasses at 250 Hz), so it locks to the fundamental and not to the detail.
    double sum = 0.0;

    for (int i = 0; i < n; ++i)
        sum += in[(size_t) i];

    const float dc = (float) (sum / n);
    const float a = 1.0f - std::exp (-juce::MathConstants<float>::twoPi * 250.0f / (float) rate);
    float s1 = in[0] - dc, s2 = s1;
    double energy = 0.0;

    for (int i = 0; i < n; ++i)
    {
        s1 += a * ((in[(size_t) i] - dc) - s1);
        s2 += a * (s1 - s2);
        lowpassed[(size_t) i] = s2;
        energy += (double) s2 * s2;
    }

    const float hysteresis = 0.2f * (float) std::sqrt (energy / n);

    // Rising zero crossings in the search span, at a fraction of a sample (the newest 24 are kept)
    constexpr int maxCandidates = 24;
    std::array<double, maxCandidates> found {};
    int numFound = 0;
    bool armed = false;

    if (hysteresis > 1.0e-7f)
    {
        for (int i = 1; i <= search; ++i)
        {
            const float x0 = lowpassed[(size_t) i - 1], x1 = lowpassed[(size_t) i];

            if (x0 < -hysteresis)
                armed = true;

            if (armed && x0 < 0.0f && x1 >= 0.0f)
            {
                found[(size_t) (numFound++ % maxCandidates)] = (double) (i - 1) + (double) (x0 / (x0 - x1));
                armed = false;
            }
        }
    }

    // Of those, the one whose waveform looks most like the last picture (all else equal, the newest)
    auto signatureOf = [&] (double t, std::array<float, signatureLength>& sig)
    {
        for (int k = 0; k < signatureLength; ++k)
            sig[(size_t) k] = sampleAt (lowpassed, t + ((double) k + 0.5) * window / signatureLength);
    };

    double start = (double) search;   // no trigger: the newest stretch
    std::array<float, signatureLength> candidate {}, best {};
    signatureOf (start, best);
    double bestScore = 1.0e30;

    for (int c = 0; c < std::min (numFound, maxCandidates); ++c)
    {
        const double t = found[(size_t) c];
        signatureOf (t, candidate);
        double score = 0.15 * (search - t) / search;

        if (hasSignature)
        {
            double d = 0.0, e = 1.0e-20;

            for (size_t k = 0; k < (size_t) signatureLength; ++k)
            {
                const double diff = (double) candidate[k] - signature[k];
                d += diff * diff;
                e += (double) candidate[k] * candidate[k] + (double) signature[k] * signature[k];
            }

            score += d / e;
        }

        if (score < bestScore)
        {
            bestScore = score;
            start = t;
            best = candidate;
        }
    }

    signature = best;
    hasSignature = true;

    // Each column: the lowest and highest value in its slice of time
    const double perColumn = (double) window / columns;
    float peak = 0.0f;

    auto fill = [&] (const std::vector<float>& v, Trace& trace)
    {
        for (int c = 0; c < columns; ++c)
        {
            const double t0 = start + c * perColumn, t1 = t0 + perColumn;
            const float first = sampleAt (v, t0), last = sampleAt (v, t1);
            float lo = juce::jmin (first, last), hi = juce::jmax (first, last);

            for (auto i = (size_t) std::ceil (t0); (double) i < t1; ++i)
            {
                lo = juce::jmin (lo, v[i]);
                hi = juce::jmax (hi, v[i]);
            }

            trace.lo[(size_t) c] = lo - dc;
            trace.hi[(size_t) c] = hi - dc;
            peak = juce::jmax (peak, std::abs (lo - dc), std::abs (hi - dc));
        }
    };

    fill (in, targetIn);
    fill (out, targetOut);

    if (! hasFrame)
    {
        shownIn = targetIn;
        shownOut = targetOut;
        hasFrame = true;
    }

    return peak;
}

void ScopeView::advance (float dt)
{
    sinceCapture += dt;
    const float peak = capture();

    if (peak >= 0.0f)
    {
        // The height: one step up at once when the music gets louder, down after 1.5 s when it gets quieter
        const float elapsed = sinceCapture;
        sinceCapture = 0.0f;
        recentPeak = juce::jmax (peak, recentPeak * std::exp (-elapsed / 1.5f));
        int wanted = (int) scopeSteps.size() - 1;

        for (int i = 0; i < (int) scopeSteps.size(); ++i)
        {
            if (recentPeak <= scopeSteps[(size_t) i] * 3.6f * (i < step ? 0.8f : 1.0f))
            {
                wanted = i;
                break;
            }
        }

        if (wanted > step)
        {
            step = wanted;
            lowerFor = 0.0f;
        }
        else if (wanted < step && (lowerFor += elapsed) > 1.5f)
        {
            step = wanted;
            lowerFor = 0.0f;
        }
        else if (wanted == step)
        {
            lowerFor = 0.0f;
        }
    }

    // The picture moves towards the newest one, like the afterglow of a phosphor screen
    const float k = 1.0f - std::exp (-dt / 0.06f);
    float moved = 0.0f;

    auto follow = [&] (std::array<float, columns>& shown, const std::array<float, columns>& target)
    {
        for (size_t c = 0; c < (size_t) columns; ++c)
        {
            const float d = (target[c] - shown[c]) * k;
            shown[c] += d;
            moved = juce::jmax (moved, std::abs (d));
        }
    };

    follow (shownIn.lo, targetIn.lo);
    follow (shownIn.hi, targetIn.hi);
    follow (shownOut.lo, targetOut.lo);
    follow (shownOut.hi, targetOut.hi);

    const float previousLog = logPerDivision, previousAlpha = traceAlpha;
    logPerDivision = approach (logPerDivision, std::log (scopeSteps[(size_t) step]), dt, 0.15f);
    traceAlpha = approach (traceAlpha, raw (proc, params::tapeOn) > 0.5f ? 1.0f : 0.0f, dt, 0.08f);

    if (needsPaint || (hasFrame && moved > std::exp (logPerDivision) * 0.002f)
        || std::abs (logPerDivision - previousLog) > 1.0e-4f || std::abs (traceAlpha - previousAlpha) > 1.0e-3f)
    {
        needsPaint = false;
        repaint();
    }
}

void ScopeView::paintScreen (juce::Graphics& g) const
{
    auto bounds = getLocalBounds().toFloat();
    const auto s = drawFrame (g, bounds.withTrimmedBottom (legendHeight), 21u);
    juce::Path dial;
    dial.addRoundedRectangle (s, 4.0f);
    fillEnamel (g, dial, s);

    // The graticule, printed finely: ten by eight divisions, and the centre lines in fifths
    const float dx = s.getWidth() / (float) divisionsX, dy = s.getHeight() / (float) divisionsY;
    const float cx = s.getCentreX(), cy = s.getCentreY();
    g.setColour (juce::Colours::black.withAlpha (0.09f));

    for (int i = 1; i < divisionsX; ++i)
        if (i != divisionsX / 2)
            g.fillRect (s.getX() + (float) i * dx - 0.3f, s.getY(), 0.6f, s.getHeight());

    for (int j = 1; j < divisionsY; ++j)
        if (j != divisionsY / 2)
            g.fillRect (s.getX(), s.getY() + (float) j * dy - 0.3f, s.getWidth(), 0.6f);

    g.setColour (juce::Colours::black.withAlpha (0.2f));
    g.fillRect (s.getX(), cy - 0.4f, s.getWidth(), 0.8f);
    g.fillRect (cx - 0.4f, s.getY(), 0.8f, s.getHeight());

    for (int i = 1; i < divisionsX * 5; ++i)
        g.fillRect (s.getX() + (float) i * dx / 5.0f - 0.3f, cy - 2.5f, 0.6f, 5.0f);

    for (int j = 1; j < divisionsY * 5; ++j)
        g.fillRect (cx - 2.5f, s.getY() + (float) j * dy / 5.0f - 0.3f, 5.0f, 0.6f);

    // The keys to the traces and the time base, engraved in the silver below the instrument
    const auto legend = bounds.removeFromBottom (legendHeight).withTrimmedTop (2.0f).reduced (4.0f, 0.0f);
    const float y = legend.getCentreY();
    const float w = engraveKey (g, "IN", inkIn, { legend.getX(), y });
    engraveKey (g, "OUT", inkTape, { legend.getX() + w + 14.0f, y });
    engrave (g, juce::String (juce::roundToInt (secondsPerDivision * 1000.0)) + " ms/div", legend, juce::Justification::centredRight);
}

void ScopeView::paint (juce::Graphics& g)
{
    fillPlate (g);
    screen.draw (g, getWidth(), getHeight(), [this] (juce::Graphics& sg) { paintScreen (sg); });

    const auto s = screenArea();
    juce::Path opening;
    opening.addRoundedRectangle (s, 4.0f);

    {
        juce::Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (opening);

        if (hasFrame && traceAlpha > 0.004f)
        {
            const float scale = s.getHeight() / (float) divisionsY / std::exp (logPerDivision);
            std::array<float, columns> top {}, bottom {};

            // A band from the lowest to the highest value of each column, at least about 1.4 pixels thick
            auto band = [&] (const Trace& trace)
            {
                for (size_t c = 0; c < (size_t) columns; ++c)
                {
                    const float y0 = s.getCentreY() - trace.hi[c] * scale, y1 = s.getCentreY() - trace.lo[c] * scale, mid = 0.5f * (y0 + y1);
                    top[c] = juce::jlimit (s.getY() - 4.0f, s.getBottom() + 4.0f, juce::jmin (y0, mid - 0.7f));
                    bottom[c] = juce::jlimit (s.getY() - 4.0f, s.getBottom() + 4.0f, juce::jmax (y1, mid + 0.7f));
                }

                auto xOf = [&] (size_t c) { return s.getX() + (float) c * s.getWidth() / (float) (columns - 1); };
                juce::Path p;
                p.startNewSubPath (xOf (0), top[0]);

                for (size_t c = 1; c < (size_t) columns; ++c)
                    p.lineTo (xOf (c), top[c]);

                for (size_t c = (size_t) columns; c-- > 0;)
                    p.lineTo (xOf (c), bottom[c]);

                p.closeSubPath();
                return p;
            };

            // In ink: the input pale, the output deep, with a little bleed at its edge as on paper
            g.setColour (inkIn.withAlpha (0.6f * traceAlpha));
            g.fillPath (band (shownIn));

            const auto outPath = band (shownOut);
            g.setColour (inkTape.withAlpha (0.12f * traceAlpha));
            g.strokePath (outPath, juce::PathStrokeType (2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour (inkTape.withAlpha (0.95f * traceAlpha));
            g.fillPath (outPath);
        }

        if (traceAlpha < 0.996f)
            drawOffLabel (g, s, "TAPE OFF", 1.0f - traceAlpha);
    }

    drawGlass (g, opening, s);
}

//==============================================================================
GoniometerView::GoniometerView (SlitageAudioProcessor& p) : proc (p)
{
    densityIn.assign ((size_t) (gridSize * gridSize), 0.0f);
    densityOut.assign ((size_t) (gridSize * gridSize), 0.0f);
    picture = juce::Image (juce::Image::ARGB, gridSize, gridSize, true);
    setTooltip ("Goniometer of the codec's input (grey) and output (violet): M upright, S flat.");
}

juce::Rectangle<float> GoniometerView::dialArea() const
{
    // As large as the height allows, a little above the middle so the ring's shadow has room below it
    const auto b = getLocalBounds().toFloat();
    const float side = juce::jmax (60.0f, juce::jmin (b.getWidth(), b.getHeight()) - 8.0f);
    return juce::Rectangle<float> (side, side).withCentre (b.getCentre().translated (0.0f, -2.0f));
}

juce::Rectangle<float> GoniometerView::screenArea() const
{
    return dialArea().reduced (gonioRing);   // the enamel inside the ring
}

juce::Rectangle<float> GoniometerView::figureArea() const
{
    return screenArea().reduced (11.0f);   // room for the graduation around the figure
}

void GoniometerView::splat (std::vector<float>& density, float x, float y, float weight) noexcept
{
    // x and y in units of the figure's radius, y upwards. Bilinear: a point between cells lights each
    // of them in proportion, so the figure stays smooth.
    const float gx = (x * 0.5f + 0.5f) * (float) (gridSize - 1);
    const float gy = (0.5f - y * 0.5f) * (float) (gridSize - 1);

    if (! (gx >= 0.0f && gy >= 0.0f && gx < (float) (gridSize - 1) && gy < (float) (gridSize - 1)))
        return;

    const int ix = (int) gx, iy = (int) gy;
    const float fx = gx - (float) ix, fy = gy - (float) iy;
    auto* cell = density.data() + (size_t) (iy * gridSize + ix);
    cell[0] += weight * (1.0f - fx) * (1.0f - fy);
    cell[1] += weight * fx * (1.0f - fy);
    cell[gridSize] += weight * (1.0f - fx) * fy;
    cell[gridSize + 1] += weight * fx * fy;
}

void GoniometerView::advance (float dt)
{
    const juce::ScopedNoDenormals noDenormals;   // the afterglow decays towards zero for ever
    auto& tap = proc.getEngine().codecGonio;
    const double fs = juce::jmax (8000.0, tap.getSampleRate());
    const int maxCount = (int) std::ceil (fs * 0.1);   // at most a tenth of a second per frame

    if ((int) inL.size() < maxCount)
        for (auto* v : { &inL, &inR, &outL, &outR })
            v->resize ((size_t) maxCount);

    int count = 0;
    readPosition = tap.read (readPosition, inL.data(), inR.data(), outL.data(), outR.data(), maxCount, count);

    // The afterglow: every point fades with a time constant of a fifth of a second
    const float fade = std::exp (-dt / 0.2f);
    float lit = 0.0f;

    for (auto* density : { &densityIn, &densityOut })
    {
        for (auto& d : *density)
        {
            d *= fade;
            lit = juce::jmax (lit, d);
        }
    }

    // The size: at once when the music gets louder, slowly when it gets quieter
    float peak = 0.0f;

    for (size_t i = 0; i < (size_t) count; ++i)
        peak = juce::jmax (peak, inL[i] * inL[i] + inR[i] * inR[i], outL[i] * outL[i] + outR[i] * outR[i]);

    // Below -40 dBFS the figure stops growing, so hiss in a pause stays a small spot in the middle
    recentPeak = juce::jmax (std::sqrt (peak), recentPeak * std::exp (-dt / 2.0f));
    const float wanted = 0.9f / juce::jmax (recentPeak, 0.01f);
    scale = approach (scale, wanted, dt, wanted < scale ? 0.08f : 1.0f);

    // Each sample leaves a point, and another halfway to the one before, so lines stay whole. The light
    // a point gives does not depend on the sample rate.
    const float weight = 0.5f * 48000.0f / (float) fs;
    const float k = scale * 0.70710678f;

    auto trace = [&] (std::vector<float>& density, const std::vector<float>& left, const std::vector<float>& right)
    {
        float px = 0.0f, py = 0.0f;

        for (size_t i = 0; i < (size_t) count; ++i)
        {
            const float x = (right[i] - left[i]) * k, y = (left[i] + right[i]) * k;

            if (i > 0)
                splat (density, 0.5f * (x + px), 0.5f * (y + py), weight);

            splat (density, x, y, weight);
            px = x;
            py = y;
        }
    };

    trace (densityIn, inL, inR);
    trace (densityOut, outL, outR);

    const float previousAlpha = traceAlpha;
    const bool low = proc.isLowLatency();

    if (low != lowLatencyLabel)
    {
        lowLatencyLabel = low;   // the label says why the codec is off
        needsPaint = true;
    }

    const bool running = raw (proc, params::codecOn) > 0.5f && ! low;
    traceAlpha = approach (traceAlpha, running ? 1.0f : 0.0f, dt, 0.08f);

    if (count == 0 && lit < 0.004f && ! needsPaint && std::abs (traceAlpha - previousAlpha) < 1.0e-3f)
        return;   // nothing glows and nothing came in

    // The picture: the output over the input, each as light that saturates gently
    {
        constexpr float half = 1.2f;   // the light at which a cell is half lit
        const float ir = inkIn.getFloatRed() * 255.0f, ig = inkIn.getFloatGreen() * 255.0f, ib = inkIn.getFloatBlue() * 255.0f;
        const float orr = inkCodec.getFloatRed() * 255.0f, og = inkCodec.getFloatGreen() * 255.0f, ob = inkCodec.getFloatBlue() * 255.0f;
        juce::Image::BitmapData bits (picture, juce::Image::BitmapData::writeOnly);

        for (int y = 0; y < gridSize; ++y)
        {
            for (int x = 0; x < gridSize; ++x)
            {
                const auto i = (size_t) (y * gridSize + x);
                const float di = densityIn[i], dout = densityOut[i];
                const float ai = 0.75f * di / (di + 0.6f * half), ao = 0.95f * dout / (dout + half);   // the input a little stronger, so where it reaches beyond the output shows
                const float a = ao + ai * (1.0f - ao);

                reinterpret_cast<juce::PixelARGB*> (bits.getPixelPointer (x, y))
                    ->setARGB ((juce::uint8) (a * 255.0f), (juce::uint8) (orr * ao + ir * ai * (1.0f - ao)),
                               (juce::uint8) (og * ao + ig * ai * (1.0f - ao)), (juce::uint8) (ob * ao + ib * ai * (1.0f - ao)));
            }
        }
    }

    needsPaint = false;
    repaint();
}

void GoniometerView::paintScreen (juce::Graphics& g) const
{
    const auto ring = dialArea(), e = screenArea(), f = figureArea();
    const auto c = ring.getCentre();
    const float outer = ring.getWidth() * 0.5f, re = e.getWidth() * 0.5f;

    // A ring of the same tarnished silver as the plates, turned on a lathe, like the bezel of a watch
    silver::drawPlate (g, ring, outer, 33u, 0.9f);
    g.setColour (juce::Colours::white.withAlpha (0.14f));

    for (float r = outer - 2.0f; r > re + 3.0f; r -= 2.5f)
        g.drawEllipse (juce::Rectangle<float> (r * 2.0f, r * 2.0f).withCentre (c), 0.5f);

    // The directions engraved in the ring: mono up, each channel alone on its diagonal, out of phase flat
    {
        const float rl = 0.5f * (outer + re + 2.5f);
        auto letter = [&] (const char* text, float angle)
        {
            const juce::Point<float> p (c.x + rl * std::sin (angle), c.y - rl * std::cos (angle));
            const auto area = juce::Rectangle<float> (20.0f, 12.0f).withCentre (p);
            g.setFont (makeFont (9.0f, "Demi Bold"));
            g.setColour (juce::Colours::white.withAlpha (0.55f));
            g.drawText (text, area.translated (0.0f, 0.8f), juce::Justification::centred, false);
            g.setColour (Palette::textDim);
            g.drawText (text, area, juce::Justification::centred, false);
        };

        constexpr float quarter = juce::MathConstants<float>::halfPi, eighth = quarter * 0.5f;
        letter ("M", 0.0f);
        letter ("L", -eighth);
        letter ("R", eighth);
        letter ("S", -quarter);
        letter ("S", quarter);
    }

    // Where the ring turns down to the dial, and the enamel
    juce::Path chamfer, disc;
    chamfer.addEllipse (e.expanded (2.5f));
    chamfer.addEllipse (e);
    chamfer.setUsingNonZeroWinding (false);
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff6c7178), 0.0f, e.getY() - 2.5f,
                                             juce::Colour (0xfff2f4f5), 0.0f, e.getBottom() + 2.5f, false));
    g.fillPath (chamfer);
    g.setColour (juce::Colour (0xff2c2f33).withAlpha (0.7f));
    g.drawEllipse (e.expanded (0.5f), 1.0f);
    disc.addEllipse (e);
    fillEnamel (g, disc, e);

    // The graduation, as on a watch: every 5 degrees, longer every 45
    for (int i = 0; i < 72; ++i)
    {
        const float a = (float) i * juce::MathConstants<float>::twoPi / 72.0f;
        const bool major = i % 9 == 0;
        const juce::Point<float> dir (std::sin (a), -std::cos (a));
        const float r0 = re - 1.5f, r1 = r0 - (major ? 8.0f : 3.0f);
        g.setColour (juce::Colours::black.withAlpha (major ? 0.5f : 0.35f));
        g.drawLine (juce::Line<float> (c + dir * r0, c + dir * r1), major ? 1.0f : 0.6f);
    }

    // The scale: the full radius and half of it, the M and S axes, and the L and R diagonals dashed
    const float R = f.getWidth() * 0.5f, d = R * 0.70710678f;
    g.setColour (juce::Colours::black.withAlpha (0.1f));
    g.drawEllipse (f, 0.6f);
    g.setColour (juce::Colours::black.withAlpha (0.07f));
    g.drawEllipse (f.reduced (R * 0.5f), 0.6f);
    g.setColour (juce::Colours::black.withAlpha (0.16f));
    g.drawLine (c.x, f.getY(), c.x, f.getBottom(), 0.7f);
    g.drawLine (f.getX(), c.y, f.getRight(), c.y, 0.7f);

    // Each diagonal dashed on its own: a dash running over the end of one line would join it to the next
    g.setColour (juce::Colours::black.withAlpha (0.12f));

    for (const float sx : { -1.0f, 1.0f })
    {
        juce::Path diagonal, dashed;
        diagonal.startNewSubPath (c.x - sx * d, c.y - d);
        diagonal.lineTo (c.x + sx * d, c.y + d);
        const float dashes[] = { 3.0f, 3.0f };
        juce::PathStrokeType (0.7f).createDashedStroke (dashed, diagonal, dashes, 2);
        g.fillPath (dashed);
    }

    // The keys to the traces, engraved in the silver beside the instrument, one above the other
    const auto b = getLocalBounds().toFloat();
    const float textWidth = juce::GlyphArrangement::getStringWidth (makeFont (10.0f, "Demi Bold").withExtraKerningFactor (0.12f), "OUT") + 2.0f;
    engraveKey (g, "IN", inkIn, { b.getX() + 4.0f, b.getBottom() - 25.0f }, textWidth);
    engraveKey (g, "OUT", inkCodec, { b.getX() + 4.0f, b.getBottom() - 9.0f }, textWidth);
}

void GoniometerView::paint (juce::Graphics& g)
{
    fillPlate (g);
    screen.draw (g, getWidth(), getHeight(), [this] (juce::Graphics& sg) { paintScreen (sg); });

    const auto e = screenArea();
    {
        juce::Path disc;
        disc.addEllipse (e);
        juce::Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (disc);

        if (traceAlpha > 0.004f)
        {
            g.setOpacity (traceAlpha);
            g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
            g.drawImage (picture, figureArea());
            g.setOpacity (1.0f);
        }

        if (traceAlpha < 0.996f)
            drawOffLabel (g, e, lowLatencyLabel ? "LOW LATENCY" : "CODEC OFF", 1.0f - traceAlpha);
    }

    drawRoundGlass (g, e);
}

//==============================================================================
ChainView::ChainView (SlitageAudioProcessor& p)
    : proc (p),
      attachment (*p.apvts.getParameter (params::chain),
                  [this] (float v)
                  {
                      chain = juce::jlimit (0, dsp::numChainOrders - 1, juce::roundToInt (v));
                      repaint();
                  },
                  nullptr)
{
    attachment.sendInitialUpdate();
    setTooltip ("Order of the sections. Click a box to choose its section; the two swap places.");
}

std::array<juce::Rectangle<float>, 3> ChainView::slotAreas() const
{
    auto r = getLocalBounds().toFloat().reduced (2.0f, 0.0f);
    r.removeFromLeft (24.0f);    // IN
    r.removeFromRight (32.0f);   // OUT
    const float arrowWidth = juce::jlimit (16.0f, 24.0f, r.getWidth() * 0.065f);
    const float w = (r.getWidth() - 4.0f * arrowWidth) / 3.0f;
    std::array<juce::Rectangle<float>, 3> slots;
    r.removeFromLeft (arrowWidth);

    for (auto& s : slots)
    {
        s = r.removeFromLeft (w).withSizeKeepingCentre (w, juce::jmin (34.0f, r.getHeight()));
        r.removeFromLeft (arrowWidth);
    }

    return slots;
}

int ChainView::slotAt (juce::Point<float> p) const
{
    const auto slots = slotAreas();

    for (int i = 0; i < 3; ++i)
        if (slots[(size_t) i].expanded (4.0f, 8.0f).contains (p))
            return i;

    return -1;
}

void ChainView::advance (float)
{
    const std::array<bool, 3> now { { raw (proc, params::tubeOn) > 0.5f, raw (proc, params::tapeOn) > 0.5f,
                                      raw (proc, params::codecOn) > 0.5f && ! proc.isLowLatency() } };

    if (now != on)
    {
        on = now;
        repaint();
    }
}

void ChainView::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat().reduced (2.0f, 0.0f);
    const auto slots = slotAreas();
    const float cy = slots[0].getCentreY();
    const auto& order = dsp::chainOrders[(size_t) chain];

    g.setFont (makeFont (11.0f, "Demi Bold").withExtraKerningFactor (0.08f));
    g.setColour (Palette::textDim);
    g.drawText ("IN", juce::Rectangle<float> (r.getX(), cy - 8.0f, 24.0f, 16.0f), juce::Justification::centredLeft, false);
    g.drawText ("OUT", juce::Rectangle<float> (r.getRight() - 32.0f, cy - 8.0f, 32.0f, 16.0f), juce::Justification::centredRight, false);

    auto arrow = [&] (float x0, float x1)
    {
        g.setColour (Palette::textFaint);
        g.drawLine (x0 + 4.0f, cy, x1 - 6.0f, cy, 1.4f);
        juce::Path head;
        head.addTriangle (x1 - 3.0f, cy, x1 - 8.0f, cy - 3.5f, x1 - 8.0f, cy + 3.5f);
        g.fillPath (head);
    };

    arrow (r.getX() + 18.0f, slots[0].getX());
    arrow (slots[0].getRight(), slots[1].getX());
    arrow (slots[1].getRight(), slots[2].getX());
    arrow (slots[2].getRight(), r.getRight() - 30.0f);

    for (size_t i = 0; i < slots.size(); ++i)
    {
        const auto section = order[i];
        const auto b = slots[i];
        const float corner = b.getHeight() * 0.5f;
        const bool hot = (int) i == hovered || (int) i == menuSlot;
        const bool sectionOn = on[(size_t) section];

        if (sectionOn)
        {
            const auto c = sectionColour (section);
            g.setGradientFill (metalGradient (hot ? c.brighter (0.1f) : c, b));
            g.fillRoundedRectangle (b, corner);
            drawSheen (g, b, corner, 0.3f);
            g.setColour (c.darker (0.6f).withAlpha (0.55f));
            g.drawRoundedRectangle (b.reduced (0.5f), corner, 1.0f);
            g.setColour (juce::Colours::white);
        }
        else
        {
            drawRaisedButton (g, b, corner, hot, false);
            g.setColour (Palette::textFaint);
        }

        // The name, and a small chevron: a click opens the choice
        auto t = b.reduced (10.0f, 0.0f);
        const auto chevron = t.removeFromRight (8.0f);
        g.setFont (makeFont (11.5f, "Demi Bold").withExtraKerningFactor (0.1f));
        g.drawFittedText (sectionName (section), t.toNearestInt(), juce::Justification::centred, 1, 0.8f);

        juce::Path v;
        v.startNewSubPath (chevron.getX(), cy - 2.0f);
        v.lineTo (chevron.getCentreX(), cy + 2.0f);
        v.lineTo (chevron.getRight(), cy - 2.0f);
        g.strokePath (v, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
}

void ChainView::mouseMove (const juce::MouseEvent& e)
{
    const int slot = slotAt (e.position);

    if (slot != hovered)
    {
        hovered = slot;
        setMouseCursor (slot >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
        repaint();
    }
}

void ChainView::mouseExit (const juce::MouseEvent&)
{
    if (hovered >= 0)
    {
        hovered = -1;
        repaint();
    }
}

void ChainView::mouseDown (const juce::MouseEvent& e)
{
    const int slot = slotAt (e.position);

    if (slot < 0)
        return;

    const auto& order = dsp::chainOrders[(size_t) chain];
    const char* positions[] = { "First in the chain", "Second in the chain", "Third in the chain" };
    const char* names[] = { "Tube", "Tape", "Codec" };

    juce::PopupMenu menu;
    menu.setLookAndFeel (&getLookAndFeel());
    menu.addSectionHeader (positions[slot]);

    for (int s = 0; s < 3; ++s)
        menu.addColouredItem (s + 1, names[s], sectionColour ((dsp::Section) s), true, (int) order[(size_t) slot] == s);

    menuSlot = slot;
    repaint();

    const auto area = localAreaToGlobal (slotAreas()[(size_t) slot].toNearestInt());
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (area).withMinimumWidth (area.getWidth()),
                        [safe = juce::Component::SafePointer<ChainView> (this), slot] (int result)
                        {
                            if (safe == nullptr)
                                return;

                            safe->menuSlot = -1;
                            safe->repaint();

                            if (result > 0)
                                safe->choose (slot, (dsp::Section) (result - 1));
                        });
}

int ChainView::orderWith (int chainIndex, int slot, dsp::Section section) noexcept
{
    // The chosen section moves into the box, and the one that was there takes its place
    auto order = dsp::chainOrders[(size_t) juce::jlimit (0, dsp::numChainOrders - 1, chainIndex)];
    const auto from = (size_t) (std::find (order.begin(), order.end(), section) - order.begin());
    std::swap (order[(size_t) juce::jlimit (0, 2, slot)], order[from]);
    return dsp::chainIndexOf (order);
}

void ChainView::choose (int slot, dsp::Section section)
{
    const int index = orderWith (chain, slot, section);

    if (index >= 0 && index != chain)
        attachment.setValueAsCompleteGesture ((float) index);
}

//==============================================================================
LevelMeters::LevelMeters (SlitageAudioProcessor& p) : proc (p) {}

void LevelMeters::advance (float dt)
{
    auto& em = proc.getEngine().meters;
    const float peaks[] = { em.inPeak.exchange (0.0f), em.outPeak.exchange (0.0f) };
    const float rms[] = { em.inRms.load (std::memory_order_relaxed), em.outRms.load (std::memory_order_relaxed) };
    textTimer += dt;
    const bool updateText = textTimer >= 0.3f;

    if (updateText)
        textTimer = 0.0f;

    for (size_t i = 0; i < meters.size(); ++i)
    {
        auto& m = meters[i];
        const float pDb = (float) dsp::gainToDb (peaks[i], -90.0);
        const float rDb = (float) dsp::gainToDb (rms[i], -90.0);

        m.rmsDb = approach (m.rmsDb, rDb, dt, 0.08f);
        m.peakDb = approach (m.peakDb, pDb, dt, pDb > m.peakDb ? 0.015f : 0.25f);

        // The marker holds the highest peak for a second, then falls at 15 dB/s.
        if (m.peakDb >= m.holdDb)
        {
            m.holdDb = m.peakDb;
            m.holdTime = 1.0f;
        }
        else if (m.holdTime > 0.0f)
        {
            m.holdTime -= dt;
        }
        else
        {
            m.holdDb = juce::jmax (m.peakDb, m.holdDb - 15.0f * dt);
        }

        // The number shows the highest peak of the last two seconds.
        if (pDb >= m.maxDb || m.maxTime <= 0.0f)
        {
            m.maxDb = pDb;
            m.maxTime = 2.0f;
        }
        else
        {
            m.maxTime -= dt;
        }

        if (pDb > -0.05f)
            m.clipTime = 2.0f;
        else
            m.clipTime = juce::jmax (0.0f, m.clipTime - dt);

        if (updateText)
            m.text = m.maxDb <= -89.5f ? juce::String ("-inf") : juce::String (m.maxDb, 1);
    }

    repaint();
}

void LevelMeters::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    const float rowH = r.getHeight() / 2.0f;
    const char* names[] = { "IN", "OUT" };

    for (size_t i = 0; i < meters.size(); ++i)
    {
        const auto& m = meters[i];
        auto row = r.removeFromTop (rowH);
        const auto label = row.removeFromLeft (34.0f);
        const auto value = row.removeFromRight (44.0f);
        row.removeFromRight (8.0f);
        const auto bar = row.withSizeKeepingCentre (row.getWidth(), 10.0f);
        auto x = [&] (float db) { return bar.getX() + (juce::jlimit (-60.0f, 6.0f, db) + 60.0f) / 66.0f * bar.getWidth(); };

        g.setColour (Palette::textDim);
        g.setFont (makeFont (11.0f, "Demi Bold").withExtraKerningFactor (0.08f));
        g.drawText (names[i], label, juce::Justification::centredLeft, false);

        // A groove in the plate
        g.setColour (juce::Colours::white.withAlpha (0.6f));
        g.drawRoundedRectangle (bar.translated (0.0f, 0.8f).reduced (0.5f), 5.0f, 1.0f);
        g.setColour (Palette::grid);
        g.fillRoundedRectangle (bar, 5.0f);
        g.setColour (juce::Colours::black.withAlpha (0.12f));
        g.drawRoundedRectangle (bar.reduced (0.5f), 5.0f, 1.0f);

        const float fill = x (m.rmsDb) - bar.getX();

        if (fill > 0.5f)
        {
            const auto lit = bar.withWidth (juce::jmax (fill, 5.0f));

            if (i == 0)
                g.setColour (Palette::textDim.withAlpha (0.6f));
            else
                g.setGradientFill (metalGradient (Palette::global, lit));

            g.fillRoundedRectangle (lit, 5.0f);
        }

        g.setColour (Palette::outline.darker (0.3f));
        g.drawVerticalLine (juce::roundToInt (x (0.0f)), bar.getY() - 2.0f, bar.getBottom() + 2.0f);

        if (m.holdDb > -59.0f)
        {
            g.setColour (m.holdDb > -0.05f ? Palette::warn : Palette::text.withAlpha (0.75f));
            g.fillRect (x (m.holdDb) - 1.0f, bar.getY() - 1.0f, 2.0f, bar.getHeight() + 2.0f);
        }

        g.setColour (m.clipTime > 0.0f ? Palette::warn : Palette::textDim);
        g.setFont (makeFont (11.5f, "Medium"));
        g.drawText (m.text, value, juce::Justification::centredRight, false);
    }
}
} // namespace slitage::ui
