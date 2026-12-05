#include "Views.h"

#include "../PluginProcessor.h"
#include "LookAndFeel.h"

namespace slitage::ui
{
namespace
{
    float raw (SlitageAudioProcessor& p, const char* id)
    {
        return p.apvts.getRawParameterValue (id)->load (std::memory_order_relaxed);
    }

    int choiceOf (SlitageAudioProcessor& p, const char* id, int count)
    {
        return juce::jlimit (0, count - 1, juce::roundToInt (raw (p, id)));
    }

    juce::Path svgArc (float cx, float cy, float r, float fromDeg, float toDeg)
    {
        juce::Path p;
        p.addCentredArc (cx, cy, r, r, 0.0f, juce::degreesToRadians (fromDeg), juce::degreesToRadians (toDeg), true);
        return p;
    }

    /** A soft shadow: a dark ellipse as if blurred with a gaussian of width sigma. */
    void softShadow (juce::Graphics& g, float cx, float cy, float rx, float ry, juce::Colour colour, float sigma)
    {
        const float outer = rx + 2.5f * sigma;
        juce::Graphics::ScopedSaveState state (g);
        g.addTransform (juce::AffineTransform::scale (1.0f, (ry + 2.5f * sigma) / outer, cx, cy));
        juce::ColourGradient grad (colour, cx, cy, colour.withAlpha (0.0f), cx + outer, cy, true);
        grad.addColour (juce::jlimit (0.0, 1.0, (double) ((rx - sigma) / outer)), colour.withMultipliedAlpha (0.84f));
        grad.addColour (juce::jlimit (0.0, 1.0, (double) (rx / outer)), colour.withMultipliedAlpha (0.5f));
        grad.addColour (juce::jlimit (0.0, 1.0, (double) ((rx + sigma) / outer)), colour.withMultipliedAlpha (0.16f));
        g.setGradientFill (grad);
        g.fillEllipse (cx - outer, cy - outer, outer * 2.0f, outer * 2.0f);
    }

    /** The point where a line from `from` touches the circle on its lower side. */
    juce::Point<float> lowerTangent (juce::Point<float> from, juce::Point<float> centre, float r)
    {
        const auto d = from - centre;
        const float dist = juce::jmax (r + 0.01f, d.getDistanceFromOrigin());
        const float a = std::atan2 (d.y, d.x);
        const float alpha = std::acos (r / dist);
        const juce::Point<float> p1 (centre.x + r * std::cos (a + alpha), centre.y + r * std::sin (a + alpha));
        const juce::Point<float> p2 (centre.x + r * std::cos (a - alpha), centre.y + r * std::sin (a - alpha));
        return p1.y > p2.y ? p1 : p2;
    }

    // ---- the cassette, drawn in its own box of 296 x 188 (a shell of 100.4 x 63.8 mm)
    constexpr float W = CassetteView::cassetteW, H = CassetteView::cassetteH;
    constexpr float hubLeftX = 87.0f, hubRightX = 209.0f, hubY = 89.0f;
    constexpr float packLeft = 64.0f, packRight = 43.0f;   // side A a little way in
    constexpr float pxPerMm = W / 100.4f;
    constexpr float shadowRoom = 24.0f;                    // the shadow below the shell

    /** How fast each hub turns while playing (rad/s): the tape's speed over the radius of its pack. */
    float hubSpeed (float packRadiusPx) noexcept
    {
        return (float) (dsp::TapeTuning::speed * 1000.0 / (packRadiusPx / pxPerMm));
    }

    struct TapeLook
    {
        const char* position;
        juce::Colour inner, middle, outer;   // the oxide on the pack
    };

    const TapeLook& lookOf (int type) noexcept
    {
        static const TapeLook looks[] = {
            { "NORMAL POSITION", juce::Colour (0xff6b4634), juce::Colour (0xff553425), juce::Colour (0xff3e241a) },   // ferric: brown
            { "HIGH POSITION",   juce::Colour (0xff4a3d38), juce::Colour (0xff342a26), juce::Colour (0xff1f1816) },   // chrome: almost black
            { "METAL POSITION",  juce::Colour (0xff5d5f64), juce::Colour (0xff43454a), juce::Colour (0xff2a2b2f) } }; // metal: dark grey
        return looks[juce::jlimit (0, 2, type)];
    }

    juce::String tauText (double seconds)
    {
        return juce::String (juce::roundToInt (seconds * 1.0e6)) + utf8 (" \xc2\xb5s");
    }

    juce::String signedDb (double db)
    {
        return (db >= 0.0 ? "+" : utf8 ("\xe2\x88\x92")) + juce::String (std::abs (db), 1) + " dB";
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
CassetteView::CassetteView (SlitageAudioProcessor& p) : proc (p)
{
    setInterceptsMouseClicks (true, false);
}

void CassetteView::resized()
{
    under.invalidate();
    over.invalidate();
}

float CassetteView::dbToX (float db) const noexcept
{
    return meterX0() + (juce::jlimit (meterMinDb, meterMaxDb, db) - meterMinDb) / (meterMaxDb - meterMinDb) * meterW;
}

void CassetteView::advance (float dt)
{
    const int type = choiceOf (proc, params::tapeType, dsp::numTapeTypes);
    const int deck = choiceOf (proc, params::tapeDeck, dsp::numDecks);
    const bool on = raw (proc, params::tapeOn) > 0.5f;
    bool changed = false;

    if (type != shownType || deck != shownDeck || on != shownOn)
    {
        if (type != shownType)
        {
            under.invalidate();   // the pack's colour and the label
            over.invalidate();
        }

        shownType = type;
        shownDeck = deck;
        shownOn = on;
        changed = true;
    }

    // ---- the record level: the mean since the last look, with the 300 ms of a VU meter
    auto& tap = proc.getEngine().tape.recordLevel;
    std::array<double, 2> mean {}, peaks {};
    tap.take (mean);
    tap.takePeaks (peaks);

    for (size_t c = 0; c < 2; ++c)
    {
        const float before = levelDb[c], peakBefore = peakDb[c];
        levelLin[c] = approach (levelLin[c], (float) mean[c], dt, 0.065f);
        levelDb[c] = juce::jlimit (-60.0f, 12.0f, (float) dsp::gainToDb (levelLin[c], -60.0));

        const float p = (float) dsp::gainToDb (peaks[c], -60.0);

        if (p >= peakDb[c])
        {
            peakDb[c] = approach (peakDb[c], p, dt, 0.015f);
            holdTime[c] = 1.0f;
        }
        else if (holdTime[c] > 0.0f)
        {
            holdTime[c] -= dt;
        }
        else
        {
            peakDb[c] = juce::jmax (-60.0f, peakDb[c] - 15.0f * dt);
        }

        changed = changed || std::abs (levelDb[c] - before) > 0.01f || std::abs (peakDb[c] - peakBefore) > 0.01f;
    }

    // ---- the hubs: they turn while audio comes in, and start and stop like a capstan motor
    auto& em = proc.getEngine().meters;
    const auto samples = em.samples.load (std::memory_order_relaxed);
    const bool advanced = lastSamples >= 0 && samples != lastSamples;
    lastSamples = samples;
    const bool signal = em.inRms.load (std::memory_order_relaxed) > 1.0e-4f;   // above -80 dBFS
    sinceAudio = advanced && signal ? 0.0f : sinceAudio + dt;
    const bool playing = on && sinceAudio < 0.5f;
    const float before = speed;
    speed = approach (speed, playing ? 1.0f : 0.0f, dt, 0.18f);

    if (speed < 1.0e-3f && ! playing)
        speed = 0.0f;

    if (speed > 0.0f)
    {
        angleLeft = std::fmod (angleLeft + hubSpeed (packLeft) * speed * dt, juce::MathConstants<float>::twoPi);
        angleRight = std::fmod (angleRight + hubSpeed (packRight) * speed * dt, juce::MathConstants<float>::twoPi);
    }

    if (changed || speed > 0.0f || before > 0.0f)
        repaint();
}

void CassetteView::paintCassetteUnder (juce::Graphics& g) const
{
    const auto& look = lookOf (shownType);
    const auto& spec = dsp::tapeTypeSpec ((dsp::TapeType) juce::jlimit (0, dsp::numTapeTypes - 1, shownType));

    softShadow (g, W * 0.5f, H - 4.0f, W * 0.44f, 9.0f, juce::Colour (0, 60, 110).withAlpha (0.3f), 6.0f);

    juce::Path shell;
    shell.addRoundedRectangle (0.8f, 0.8f, W - 1.6f, H - 1.6f, 11.0f);
    juce::Graphics::ScopedSaveState state (g);
    g.reduceClipRegion (shell);

    // The clear shell
    juce::ColourGradient body (juce::Colour (0xfff4fbff).withAlpha (0.78f), 0.0f, 0.0f, juce::Colour (0xffa9d5ee).withAlpha (0.62f), W, H, false);
    body.addColour (0.55, juce::Colour (0xffcfe9f8).withAlpha (0.55f));
    g.setGradientFill (body);
    g.fillRect (0.0f, 0.0f, W, H);

    // The tape packs
    for (const auto [cx, r] : { std::pair { hubLeftX, packLeft }, std::pair { hubRightX, packRight } })
    {
        juce::ColourGradient pack (look.inner.withAlpha (0.93f), cx, hubY, look.outer.withAlpha (0.93f), cx + r, hubY, true);
        pack.addColour (0.55, look.middle.withAlpha (0.93f));
        g.setGradientFill (pack);
        g.fillEllipse (cx - r, hubY - r, 2.0f * r, 2.0f * r);
        g.setColour (juce::Colours::white.withAlpha (0.05f));

        for (float rr = 22.0f; rr < r; rr += 5.0f)
            g.drawEllipse (cx - rr, hubY - rr, 2.0f * rr, 2.0f * rr, 1.0f);

        g.setColour (juce::Colour (255, 220, 190).withAlpha (0.22f));
        g.strokePath (svgArc (cx, hubY, r - 3.0f, -60.0f, 10.0f), juce::PathStrokeType (3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    // The tape: from the bottom of each pack round the guide rollers and along the front
    const juce::Point<float> leftRoller (20.0f, 167.0f), rightRoller (W - 20.0f, 167.0f);
    juce::Path tape;
    tape.startNewSubPath (lowerTangent (leftRoller.translated (-5.0f, -2.0f), { hubLeftX, hubY }, packLeft));
    tape.lineTo (leftRoller.translated (-5.0f, -2.0f));
    tape.lineTo (leftRoller.translated (1.0f, 5.6f));
    tape.lineTo (rightRoller.translated (-1.0f, 5.6f));
    tape.lineTo (rightRoller.translated (5.0f, -2.0f));
    tape.lineTo (lowerTangent (rightRoller.translated (5.0f, -2.0f), { hubRightX, hubY }, packRight));
    g.setColour (juce::Colour (0xff4a2c20).withAlpha (0.85f));
    g.strokePath (tape, juce::PathStrokeType (1.6f));

    for (const auto roller : { leftRoller, rightRoller })
    {
        g.setColour (juce::Colours::white.withAlpha (0.75f));
        g.fillEllipse (roller.x - 5.6f, roller.y - 5.6f, 11.2f, 11.2f);
        g.setColour (juce::Colour (30, 80, 120).withAlpha (0.5f));
        g.drawEllipse (roller.x - 5.6f, roller.y - 5.6f, 11.2f, 11.2f, 1.0f);
    }

    // The window between the hubs
    const juce::Rectangle<float> window (hubLeftX + 26.0f, hubY - 20.0f, hubRightX - hubLeftX - 52.0f, 40.0f);
    g.setColour (juce::Colours::white.withAlpha (0.18f));
    g.fillRoundedRectangle (window, 6.0f);
    g.setColour (juce::Colour (30, 80, 120).withAlpha (0.35f));
    g.drawRoundedRectangle (window, 6.0f, 1.0f);

    // The head area along the bottom, with its openings
    juce::Path head;
    head.startNewSubPath (44.0f, H);
    head.lineTo (58.0f, 148.0f);
    head.lineTo (W - 58.0f, 148.0f);
    head.lineTo (W - 44.0f, H);
    head.closeSubPath();
    g.setColour (juce::Colour (210, 234, 248).withAlpha (0.55f));
    g.fillPath (head);
    g.setColour (juce::Colour (30, 80, 120).withAlpha (0.45f));
    g.strokePath (head, juce::PathStrokeType (1.0f));
    g.setColour (juce::Colour (20, 50, 80).withAlpha (0.28f));

    for (const auto [x, w] : { std::pair { 92.0f, 15.0f }, std::pair { W * 0.5f - 16.0f, 32.0f }, std::pair { W - 107.0f, 15.0f } })
        g.fillRoundedRectangle (x, 161.0f, w, 18.0f, 2.0f);

    g.setColour (juce::Colour (20, 50, 80).withAlpha (0.3f));

    for (const float x : { 76.0f, W - 76.0f })
        g.fillEllipse (x - 4.4f, 169.0f - 4.4f, 8.8f, 8.8f);

    // The label: written by hand, with the tape printed on its stripe
    const juce::Rectangle<float> label (18.0f, 9.0f, 260.0f, 36.0f);
    juce::Path labelShape;
    labelShape.addRoundedRectangle (label, 4.0f);
    g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (0.96f), 0.0f, label.getY(),
                                             juce::Colour (0xffeef3f6).withAlpha (0.96f), 0.0f, label.getBottom(), false));
    g.fillPath (labelShape);
    {
        juce::Graphics::ScopedSaveState stripeState (g);
        g.reduceClipRegion (labelShape);
        g.setColour (juce::Colour (0xffffa53a).withAlpha (0.95f));
        g.fillRect (label.withTop (36.0f));
    }
    g.setColour (juce::Colour (30, 80, 120).withAlpha (0.25f));
    g.strokePath (labelShape, juce::PathStrokeType (0.8f));

    g.setColour (juce::Colour (0xff1d4f9a));
    g.setFont (juce::Font (juce::FontOptions ("Bradley Hand", "Bold", 19.0f)));
    g.drawSingleLineText ("Slitage mix", 28, 31);
    g.setColour (juce::Colour (0xfff28a0c));
    g.setFont (makeFont (15.0f, "Bold"));
    g.drawSingleLineText ("A", 252, 31);

    const auto stripe = "TYPE " + juce::String (spec.name).fromFirstOccurrenceOf (" ", false, false) + utf8 (" \xc2\xb7 ") + look.position
                        + utf8 (" \xc2\xb7 ") + tauText (spec.replayTau) + utf8 (" \xc2\xb7 C60");
    g.setColour (juce::Colours::white);
    g.setFont (makeFont (6.4f, "Bold").withExtraKerningFactor (0.055f));
    g.drawSingleLineText (stripe, 148, 43, juce::Justification::horizontallyCentred);

    // Screws
    for (const auto [x, y] : { std::pair { 11.0f, 11.0f }, std::pair { W - 11.0f, 11.0f }, std::pair { 11.0f, H - 11.0f },
                               std::pair { W - 11.0f, H - 11.0f }, std::pair { W * 0.5f, 134.0f } })
    {
        g.setColour (juce::Colour (0xffe9f1f6));
        g.fillEllipse (x - 3.6f, y - 3.6f, 7.2f, 7.2f);
        g.setColour (juce::Colour (30, 70, 110).withAlpha (0.55f));
        g.drawEllipse (x - 3.6f, y - 3.6f, 7.2f, 7.2f, 0.9f);
        g.setColour (juce::Colour (30, 70, 110).withAlpha (0.6f));
        g.drawLine (x - 2.0f, y, x + 2.0f, y, 0.9f);
        g.drawLine (x, y - 2.0f, x, y + 2.0f, 0.9f);
    }
}

void CassetteView::paintHub (juce::Graphics& g, juce::Point<float> c, float angle) const
{
    g.setColour (juce::Colours::white.withAlpha (0.92f));
    g.fillEllipse (c.x - 19.0f, c.y - 19.0f, 38.0f, 38.0f);
    g.setColour (juce::Colour (30, 80, 120).withAlpha (0.55f));
    g.drawEllipse (c.x - 19.0f, c.y - 19.0f, 38.0f, 38.0f, 1.2f);
    g.setColour (juce::Colour (0xffdbeaf3));
    g.fillEllipse (c.x - 12.5f, c.y - 12.5f, 25.0f, 25.0f);
    g.setColour (juce::Colour (30, 80, 120).withAlpha (0.55f));
    g.drawEllipse (c.x - 12.5f, c.y - 12.5f, 25.0f, 25.0f, 1.0f);

    // Six teeth, turning with the hub
    for (int i = 0; i < 6; ++i)
    {
        const float a = angle + juce::degreesToRadians ((float) i * 60.0f + 15.0f);
        const juce::Line<float> tooth (c.x + 12.5f * std::sin (a), c.y - 12.5f * std::cos (a), c.x + 7.4f * std::sin (a), c.y - 7.4f * std::cos (a));
        juce::Path p;
        p.startNewSubPath (tooth.getStart());
        p.lineTo (tooth.getEnd());
        g.setColour (juce::Colours::white);
        g.strokePath (p, juce::PathStrokeType (3.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour (juce::Colour (30, 80, 120).withAlpha (0.35f));
        g.strokePath (p, juce::PathStrokeType (0.8f));
    }
}

void CassetteView::paintCassetteOver (juce::Graphics& g) const
{
    // The gloss over the shell, and its edges
    juce::Path shell;
    shell.addRoundedRectangle (0.8f, 0.8f, W - 1.6f, H - 1.6f, 11.0f);
    {
        juce::Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (shell);
        juce::Path gloss;
        gloss.startNewSubPath (0.0f, 0.0f);
        gloss.lineTo (W * 0.78f, 0.0f);
        gloss.lineTo (W * 0.36f, H);
        gloss.lineTo (0.0f, H);
        gloss.closeSubPath();
        juce::ColourGradient shine (juce::Colours::white.withAlpha (0.85f * 0.55f), 0.0f, 0.0f, juce::Colours::white.withAlpha (0.0f), 0.6f * W, H, false);
        shine.addColour (0.45, juce::Colours::white.withAlpha (0.18f * 0.55f));
        shine.addColour (0.46, juce::Colours::white.withAlpha (0.0f));
        g.setGradientFill (shine);
        g.fillPath (gloss);
    }

    g.setColour (juce::Colour (25, 85, 135).withAlpha (0.62f));
    g.drawRoundedRectangle (0.8f, 0.8f, W - 1.6f, H - 1.6f, 11.0f, 1.4f);
    g.setColour (juce::Colours::white.withAlpha (0.85f));
    g.drawRoundedRectangle (3.6f, 3.6f, W - 7.2f, H - 7.2f, 8.6f, 1.0f);
}

void CassetteView::paint (juce::Graphics& g)
{
    // ---- the cassette
    {
        juce::Graphics::ScopedSaveState state (g);
        g.addTransform (juce::AffineTransform::translation (cassetteX, cassetteY));

        if (! shownOn)
            g.beginTransparencyLayer (0.5f);

        under.draw (g, (int) W, (int) (H + shadowRoom), [this] (juce::Graphics& lg) { paintCassetteUnder (lg); });
        paintHub (g, { hubLeftX, hubY }, angleLeft);
        paintHub (g, { hubRightX, hubY }, angleRight);
        over.draw (g, (int) W, (int) H, [this] (juce::Graphics& lg) { paintCassetteOver (lg); });

        if (! shownOn)
            g.endTransparencyLayer();
    }

    // ---- the record level
    const auto& spec = dsp::tapeTypeSpec ((dsp::TapeType) juce::jlimit (0, dsp::numTapeTypes - 1, shownType));
    g.setColour (Palette::ink2);
    g.setFont (makeFont (12.5f, true));
    g.drawText ("Record level", juce::Rectangle<float> (meterX0(), meterY, 180.0f, 16.0f), juce::Justification::centredLeft, false);

    const char* names[] = { "L", "R" };

    for (int c = 0; c < 2; ++c)
    {
        const float y = meterY + 26.0f + 22.0f * (float) c;
        g.setColour (Palette::ink3);
        g.setFont (makeFont (11.0f, "Bold"));
        g.drawText (names[c], juce::Rectangle<float> (meterX, y - 1.0f, 14.0f, 15.0f), juce::Justification::centredLeft, false);

        const juce::Rectangle<float> track (meterX0(), y, meterW, 13.0f);
        juce::Path shape;
        shape.addRoundedRectangle (track, 6.5f);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xffe9f4fb), 0.0f, track.getY(), juce::Colours::white, 0.0f, track.getBottom(), false));
        g.fillPath (shape);

        juce::Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (shape);
        const float fill = dbToX (levelDb[(size_t) c]) - track.getX();

        if (fill > 0.5f && shownOn)
        {
            // The colours lie along the whole scale: green to 0, yellow, orange and red above
            juce::ColourGradient grad (juce::Colour (0xff46c9f2), track.getX(), 0.0f, juce::Colour (0xfff0482b), track.getRight(), 0.0f, false);
            grad.addColour (0.5, juce::Colour (0xff43d08f));
            grad.addColour (0.66, juce::Colour (0xffa6d93a));
            grad.addColour (0.74, juce::Colour (0xffffc03c));
            grad.addColour (0.82, juce::Colour (0xffff8a2a));
            const auto lit = track.withWidth (juce::jmax (fill, 6.0f));
            g.setGradientFill (grad);
            g.fillRoundedRectangle (lit, 6.5f);
            g.setColour (juce::Colours::white.withAlpha (0.55f));
            g.fillRoundedRectangle (lit.withTrimmedTop (1.0f).withHeight (track.getHeight() * 0.45f).reduced (1.0f, 0.0f), 3.0f);
        }

        g.setGradientFill (juce::ColourGradient (juce::Colour (0, 60, 110).withAlpha (0.3f), 0.0f, track.getY(),
                                                 juce::Colour (0, 60, 110).withAlpha (0.0f), 0.0f, track.getY() + 3.5f, false));
        g.fillRect (track.withHeight (4.0f));

        if (shownOn && peakDb[(size_t) c] > meterMinDb)
        {
            const float px = dbToX (peakDb[(size_t) c]);
            const juce::Rectangle<float> marker (px - 1.5f, y + 2.0f, 3.0f, 9.0f);
            g.setColour (juce::Colours::white.withAlpha (0.8f));
            g.fillRoundedRectangle (marker.expanded (1.0f), 2.0f);
            g.setColour (Palette::amber);
            g.fillRoundedRectangle (marker, 1.5f);
        }

        g.setColour (juce::Colour (0, 80, 140).withAlpha (0.22f));
        g.strokePath (shape, juce::PathStrokeType (1.0f));
    }

    // The tape's MOL, marked under the bars
    {
        const float x = dbToX ((float) spec.molDb), y = meterY + 64.0f;
        juce::Path mark;
        mark.addTriangle (x, y, x - 3.5f, y + 5.0f, x + 3.5f, y + 5.0f);
        g.setColour (Accents::cassette.deep);
        g.fillPath (mark);
    }

    g.setFont (makeFont (10.5f, true));

    for (const auto [db, text] : { std::pair { -20.0f, "-20" }, std::pair { -10.0f, "-10" }, std::pair { -5.0f, "-5" },
                                   std::pair { 0.0f, "0" }, std::pair { 3.0f, "+3" }, std::pair { 6.0f, "+6" } })
    {
        const float x = dbToX (db);
        g.setColour (db == 0.0f ? Palette::ink : Palette::ink3);
        g.drawText (juce::String (text).replace ("-", utf8 ("\xe2\x88\x92")), juce::Rectangle<float> (x - 15.0f, meterY + 70.0f, 30.0f, 14.0f),
                    juce::Justification::centred, false);
    }

    // ---- the tape's and the deck's data
    {
        const auto& deck = dsp::deckSpec ((dsp::Deck) juce::jlimit (0, dsp::numDecks - 1, shownDeck));
        const juce::Rectangle<float> box (340.0f, 116.0f, 192.0f, 64.0f);
        g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (0.92f), 0.0f, box.getY(),
                                                 juce::Colour (240, 248, 254).withAlpha (0.85f), 0.0f, box.getBottom(), false));
        g.fillRoundedRectangle (box, 11.0f);
        g.setColour (juce::Colour (0, 85, 150).withAlpha (0.2f));
        g.drawRoundedRectangle (box.expanded (0.5f), 11.5f, 1.0f);

        const auto regular = makeFont (11.0f, "Medium"), bold = makeFont (11.0f, "Demi Bold");
        const auto dot = utf8 (" \xc2\xb7 ");
        juce::AttributedString text;
        text.setLineSpacing (16.5f - 11.0f * 1.25f);
        auto add = [&] (const juce::String& s, bool strong) { text.append (s, strong ? bold : regular, strong ? Palette::ink : Palette::ink2); };
        add (spec.name, true);
        add (dot + spec.material + dot + tauText (spec.replayTau) + "\n", false);
        add ("MOL ", false);
        add (signedDb (spec.molDb), true);
        add (dot + "SOL 10k ", false);
        add (signedDb (spec.solDb) + "\n", true);
        add ("Wow & flutter ", false);
        add (juce::String (deck.wowFlutterWrms * 100.0, 3).trimCharactersAtEnd ("0") + " %", true);
        add (" WRMS", false);
        text.setWordWrap (juce::AttributedString::none);
        text.draw (g, box.reduced (11.0f, 7.0f));
    }

    drawWellShine (g, getLocalBounds().toFloat());
}

void CassetteView::mouseMove (const juce::MouseEvent& e)
{
    mouse = e.position;
}

juce::String CassetteView::getTooltip()
{
    if (mouse.x < meterX - 4.0f)
        return utf8 ("A compact cassette at 4.76 cm/s. The hubs turn while audio plays.");

    if (mouse.y < 108.0f)
        return utf8 ("Record level: the signal to the tape, 0 dB = the reference level (200 nWb/m). "
                     "The orange mark is the tape's MOL, where 400 Hz has 3 % third harmonic.");

    return utf8 ("The tape: its MOL and its SOL at 10 kHz (dB re 200 nWb/m) and its replay equalisation. "
                 "The deck: its own wow and flutter (weighted RMS), before WOW and FLUTTER.");
}

//==============================================================================
SpectrumView::SpectrumView (SlitageAudioProcessor& p) : proc (p)
{
    shownIn.fill (floorDb - 6.0f);
    shownOut.fill (floorDb - 6.0f);
    targetIn.fill (floorDb - 6.0f);
    targetOut.fill (floorDb - 6.0f);
}

float SpectrumView::barEdgeHz (int bar) noexcept
{
    return minHz * std::pow (maxHz / minHz, (float) bar / (float) numBars);
}

juce::Rectangle<float> SpectrumView::plotArea() const noexcept
{
    // The axis runs from x 16 to the width less 16, the bars from -72 dB at y 158 to -6 dB at y 46
    return { 16.0f, 46.0f, (float) getWidth() - 32.0f, 112.0f };
}

float SpectrumView::hzToX (float hz) const noexcept
{
    const auto r = plotArea();
    return r.getX() + std::log (juce::jlimit (minHz, maxHz, hz) / minHz) / std::log (maxHz / minHz) * r.getWidth();
}

float SpectrumView::dbToY (float db) const noexcept
{
    const auto r = plotArea();
    return r.getBottom() - (juce::jlimit (floorDb, topDb, db) - floorDb) / (topDb - floorDb) * r.getHeight();
}

void SpectrumView::advance (float dt)
{
    const bool low = proc.isLowLatency();
    const bool on = raw (proc, params::codecOn) > 0.5f && ! low;
    auto& codec = proc.getEngine().codec;
    bool changed = false;

    if (const auto* info = codec.info.read(); info != nullptr && info->active && on)
    {
        // Each band's energy goes to the bars it overlaps, by the share of its width
        std::array<double, numBars> pin {}, pout {};
        static const auto edges = []
        {
            std::array<float, numBars + 1> e {};

            for (int i = 0; i <= numBars; ++i)
                e[(size_t) i] = barEdgeHz (i);

            return e;
        }();

        for (int b = 0; b < info->numBands; ++b)
        {
            const double e0 = info->edgeHz[(size_t) b], e1 = info->edgeHz[(size_t) b + 1];

            if (e1 <= e0 || e1 <= minHz || e0 >= maxHz)
                continue;

            const double sIn = std::pow (10.0, info->signalDb[(size_t) b] / 10.0);
            const double sOut = std::pow (10.0, info->decodedDb[(size_t) b] / 10.0);

            for (int i = 0; i < numBars; ++i)
            {
                const double overlap = std::min (e1, (double) edges[(size_t) i + 1]) - std::max (e0, (double) edges[(size_t) i]);

                if (overlap > 0.0)
                {
                    const double share = overlap / (e1 - e0);
                    pin[(size_t) i] += sIn * share;
                    pout[(size_t) i] += sOut * share;
                }
            }
        }

        for (size_t i = 0; i < (size_t) numBars; ++i)
        {
            targetIn[i] = (float) juce::jlimit (-150.0, 0.0, 10.0 * std::log10 (pin[i] + 1.0e-30));
            targetOut[i] = (float) juce::jlimit (-150.0, 0.0, 10.0 * std::log10 (pout[i] + 1.0e-30));
        }

        sinceFrame = 0.0f;
    }
    else
    {
        sinceFrame += dt;
    }

    if (! on || sinceFrame > 0.3f)
    {
        targetIn.fill (floorDb - 6.0f);
        targetOut.fill (floorDb - 6.0f);
    }

    // The bars rise in about 60 ms and fall in about 300 ms
    for (size_t i = 0; i < (size_t) numBars; ++i)
    {
        for (auto [shown, target] : { std::pair<float*, float> { &shownIn[i], targetIn[i] }, std::pair<float*, float> { &shownOut[i], targetOut[i] } })
        {
            const float t = juce::jmax (floorDb - 6.0f, target);
            const float next = approach (*shown, t, dt, t > *shown ? 0.02f : 0.1f);
            changed = changed || std::abs (next - *shown) > 0.02f;
            *shown = next;
        }
    }

    // What is written above the bars, and the lowpass
    const int channels = proc.getNumProcessedChannels();
    const float kbps = raw (proc, params::bitrate);
    const bool autoBw = raw (proc, params::autoBandwidth) > 0.5f;
    const double rate = proc.getCurrentSampleRate() > 0.0 ? proc.getCurrentSampleRate() : 48000.0;
    const float bw = (float) juce::jmin (0.5 * rate, autoBw ? dsp::autoBandwidthHz (kbps, channels) : (double) raw (proc, params::bandwidth));
    const auto blocks = params::blockChoices();
    const int block = choiceOf (proc, params::block, blocks.size());
    const auto dot = utf8 (" \xc2\xb7 ");
    auto detail = juce::String (channels == 1 ? "mono" : (raw (proc, params::jointStereo) > 0.5f ? "joint stereo" : "stereo"))
                  + dot + blocks[block].upToFirstOccurrenceOf (" ms", false, false) + " ms blocks";

    if (raw (proc, params::removed) > 0.5f)
        detail << dot << "hearing what is removed";

    const auto rateNow = params::formatKbps (kbps);
    const auto stateNow = on ? juce::String() : juce::String (low ? "Off in low latency" : "Codec off");
    const float loss = raw (proc, params::packetLoss);
    const int bars = loss <= 0.0f ? 5 : (loss <= 5.0f ? 4 : (loss <= 15.0f ? 3 : (loss <= 30.0f ? 2 : (loss <= 60.0f ? 1 : 0))));

    if (rateNow != rateText || detail != detailText || stateNow != stateText || bars != qualityBars || ! juce::exactlyEqual (loss, lossPercent)
        || on != running)
    {
        rateText = rateNow;
        detailText = detail;
        stateText = stateNow;
        qualityBars = bars;
        lossPercent = loss;
        running = on;
        changed = true;
    }

    bandwidthHz = bw;
    const float x = hzToX (bw);
    const float before = bandwidthX;
    bandwidthX = bandwidthX < 0.0f ? x : approach (bandwidthX, x, dt, 0.08f);
    changed = changed || std::abs (bandwidthX - before) > 0.02f;

    if (changed)
        repaint();
}

void SpectrumView::paintGrid (juce::Graphics& g) const
{
    const auto r = plotArea();
    g.setColour (juce::Colour (30, 110, 170).withAlpha (0.13f));

    for (const float db : { -60.0f, -48.0f, -36.0f, -24.0f, -12.0f })
        g.fillRect (r.getX(), dbToY (db) - 0.5f, r.getWidth(), 1.0f);

    g.setFont (makeFont (10.5f, true));

    for (const auto [hz, text] : { std::pair { 100.0f, "100" }, std::pair { 1000.0f, "1k" }, std::pair { 10000.0f, "10k" } })
    {
        const float x = hzToX (hz);
        g.setColour (juce::Colour (30, 110, 170).withAlpha (0.13f));
        g.fillRect (x - 0.5f, r.getY() - 6.0f, 1.0f, r.getHeight() + 6.0f);
        g.setColour (juce::Colour (0xff5f8fb3));
        g.drawText (text, juce::Rectangle<float> (x - 20.0f, r.getBottom() + 4.0f, 40.0f, 13.0f), juce::Justification::centred, false);
    }
}

void SpectrumView::paint (juce::Graphics& g)
{
    const auto r = plotArea();
    grid.draw (g, getWidth(), getHeight(), [this] (juce::Graphics& lg) { paintGrid (lg); });

    // Above the lowpass nothing is sent: hatched, with a dashed line at the frequency
    const float xb = juce::jlimit (r.getX(), r.getRight(), bandwidthX);

    if (xb < r.getRight() - 0.5f)
    {
        juce::Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (juce::Rectangle<float> (xb, r.getY() - 6.0f, r.getRight() - xb, r.getHeight() + 6.0f).toNearestIntEdges());
        g.setColour (juce::Colour (15, 90, 150).withAlpha (0.14f));
        const float h = r.getHeight() + 6.0f;

        for (float x0 = xb - h; x0 < r.getRight(); x0 += 9.9f)
            g.drawLine (x0, r.getBottom(), x0 + h, r.getBottom() - h, 2.4f);
    }

    const float dashes[] = { 3.0f, 3.0f };
    g.setColour (Accents::codec.deep.withAlpha (running ? 1.0f : 0.4f));
    g.drawDashedLine ({ xb, r.getY() - 6.0f, xb, r.getBottom() }, dashes, 2, 1.2f);
    g.setFont (makeFont (11.0f, "Bold"));
    const auto bwText = params::formatHz (bandwidthHz);

    if (xb > r.getX() + 70.0f)
        g.drawText (bwText, juce::Rectangle<float> (xb - 85.0f, r.getY() - 4.0f, 80.0f, 14.0f), juce::Justification::centredRight, false);
    else
        g.drawText (bwText, juce::Rectangle<float> (xb + 5.0f, r.getY() - 4.0f, 80.0f, 14.0f), juce::Justification::centredLeft, false);

    // The bars: outlined, what comes in; blue, what the decoder gets back
    const float step = r.getWidth() / (float) numBars;
    const float base = r.getBottom();
    const juce::ColourGradient reflection (juce::Colour (0xff27adf0).withAlpha (0.3f), 0.0f, base + 2.0f,
                                           juce::Colour (0xff27adf0).withAlpha (0.0f), 0.0f, base + 28.0f, false);

    for (int i = 0; i < numBars; ++i)
    {
        const float x0 = r.getX() + (float) i * step + 1.2f, w = step - 2.4f;
        const float yin = dbToY (shownIn[(size_t) i]), yout = dbToY (shownOut[(size_t) i]);

        if (yin < base - 0.5f)
        {
            const juce::Rectangle<float> bar (x0, yin, w, base - yin);
            g.setColour (juce::Colours::white.withAlpha (0.55f));
            g.fillRoundedRectangle (bar, 1.6f);
            g.setColour (juce::Colour (15, 95, 155).withAlpha (0.32f));
            g.drawRoundedRectangle (bar.reduced (0.4f), 1.6f, 0.8f);
        }

        if (yout < base - 0.5f)
        {
            const juce::Rectangle<float> bar (x0, yout, w, base - yout);
            juce::ColourGradient blue (juce::Colour (0xff7fe0ff), 0.0f, bar.getY(), juce::Colour (0xff0a7fcf), 0.0f, bar.getBottom(), false);
            blue.addColour (0.5, juce::Colour (0xff27adf0));
            g.setGradientFill (blue);
            g.fillRoundedRectangle (bar, 1.6f);
            g.setColour (juce::Colours::white.withAlpha (0.38f));
            g.fillRoundedRectangle (juce::Rectangle<float> (x0 + 1.0f, yout + 1.0f, w * 0.38f, juce::jmax (0.0f, base - yout - 2.0f)), 1.0f);

            g.setGradientFill (reflection);
            g.fillRect (juce::Rectangle<float> (x0, base + 2.0f, w, juce::jmin (26.0f, base - yout)));
        }
    }

    g.setColour (juce::Colours::white.withAlpha (0.95f));
    g.fillRect (r.getX(), base, r.getWidth(), 1.0f);

    // The bit rate and how it is coded (faded while the codec is not in the chain)
    if (! running)
        g.beginTransparencyLayer (0.45f);

    g.setColour (Palette::ink);
    g.setFont (makeFont (19.0f, "Bold"));
    g.drawSingleLineText (rateText, 18, 30);
    const float rateWidth = juce::GlyphArrangement::getStringWidth (makeFont (19.0f, "Bold"), rateText);
    g.setColour (juce::Colour (0xff4d7ea4));
    g.setFont (makeFont (12.0f, "Medium"));
    g.drawSingleLineText (detailText, juce::roundToInt (18.0f + rateWidth + 10.0f), 30);

    // Packet loss: the share that was set, in five bars
    {
        const float qx = (float) getWidth() - 116.0f, qy = 14.0f;

        for (int i = 0; i < 5; ++i)
        {
            const float h = 5.0f + (float) i * 3.2f;
            g.setColour (i < qualityBars ? Palette::good : juce::Colour (0, 85, 150).withAlpha (0.15f));
            g.fillRoundedRectangle (qx + (float) i * 6.0f, qy + 16.0f - h, 4.0f, h, 1.2f);
        }

        g.setFont (makeFont (11.5f, true));
        g.setColour (lossPercent <= 0.0f ? Palette::goodText : (lossPercent <= 15.0f ? Palette::amber.darker (0.25f) : Palette::warn));
        const auto text = lossPercent <= 0.0f ? juce::String ("No packet loss")
                                              : juce::String (lossPercent, lossPercent < 10.0f ? 1 : 0) + " % packet loss";
        g.drawSingleLineText (text, juce::roundToInt (qx + 34.0f), juce::roundToInt (qy + 14.0f));
    }

    if (! running)
        g.endTransparencyLayer();

    if (stateText.isNotEmpty())
    {
        g.setColour (Palette::ink3);
        g.setFont (makeFont (14.0f, true));
        g.drawText (stateText, r, juce::Justification::centred, false);
    }

    drawWellShine (g, getLocalBounds().toFloat());
}

juce::String SpectrumView::getTooltip()
{
    return utf8 ("Outlined bars: the signal as it comes in. Blue bars: what the decoder gets back; where a band has none, the "
                 "codec left it out. Hatched: above the codec's lowpass, nothing is sent.");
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
    setTooltip ("The order of the sections. A click on a section or on Swap order swaps them.");
}

float ChainView::pillWidth (dsp::Section s) const
{
    const auto font = makeFont (14.0f, "Bold");
    const float text = juce::GlyphArrangement::getStringWidth (font, s == dsp::Section::cassette ? "Cassette" : "Codec");
    return std::ceil (14.0f + 22.0f + 7.0f + text + 14.0f);
}

std::array<float, 2> ChainView::targetX() const
{
    // In, an arrow, the first section, an arrow, the second
    const auto& order = dsp::chainOrders[(size_t) chain];
    std::array<float, 2> xs {};
    float left = 60.0f;

    for (const auto section : order)
    {
        xs[(size_t) section] = left;
        left += pillWidth (section) + 32.0f;
    }

    return xs;
}

juce::Rectangle<float> ChainView::swapButtonArea() const noexcept
{
    return { 142.0f, 56.0f, 112.0f, 24.0f };
}

void ChainView::advance (float dt)
{
    const std::array<bool, 2> now { { raw (proc, params::tapeOn) > 0.5f, raw (proc, params::codecOn) > 0.5f && ! proc.isLowLatency() } };
    bool changed = now != on;
    on = now;

    // The pills glide to their places
    const auto target = targetX();

    for (size_t s = 0; s < 2; ++s)
    {
        const float before = x[s];
        x[s] = x[s] < 0.0f ? target[s] : approach (x[s], target[s], dt, 0.09f);

        if (std::abs (x[s] - target[s]) < 0.05f)
            x[s] = target[s];

        changed = changed || std::abs (x[s] - before) > 0.01f;
    }

    if (changed)
        repaint();
}

void ChainView::paint (juce::Graphics& g)
{
    constexpr float pillY = 12.0f, pillH = 34.0f, cy = pillY + pillH * 0.5f;
    const float total = pillWidth (dsp::Section::cassette) + pillWidth (dsp::Section::codec) + 32.0f;
    const float outX = 60.0f + total + 32.0f;

    g.setFont (makeFont (12.0f, "Bold"));
    g.setColour (Palette::ink3);
    g.drawText ("In", juce::Rectangle<float> (12.0f, cy - 8.0f, 24.0f, 16.0f), juce::Justification::centredLeft, false);
    g.drawText ("Out", juce::Rectangle<float> (outX + 2.0f, cy - 8.0f, 30.0f, 16.0f), juce::Justification::centredLeft, false);

    auto arrow = [&] (float x0, float x1)
    {
        g.setColour (juce::Colour (0, 85, 150).withAlpha (0.35f));
        g.fillRect (x0, cy - 1.0f, x1 - x0 - 6.0f, 2.0f);
        juce::Path head;
        head.addTriangle (x1, cy, x1 - 7.0f, cy - 5.0f, x1 - 7.0f, cy + 5.0f);
        g.setColour (juce::Colour (0, 85, 150).withAlpha (0.45f));
        g.fillPath (head);
    };

    // The arrows stay where they are; the pills move between them
    arrow (32.0f, 54.0f);
    const auto& order = dsp::chainOrders[(size_t) chain];
    arrow (60.0f + pillWidth (order[0]) + 6.0f, 60.0f + pillWidth (order[0]) + 26.0f);
    arrow (60.0f + total + 6.0f, outX - 2.0f);

    for (int s = 0; s < 2; ++s)
    {
        const auto section = (dsp::Section) s;
        const auto& accent = section == dsp::Section::cassette ? Accents::cassette : Accents::codec;
        const juce::Rectangle<float> pill (x[(size_t) s], pillY, pillWidth (section), pillH);
        const bool sectionOn = on[(size_t) s];
        juce::Path shape;
        shape.addRoundedRectangle (pill, pillH * 0.5f);

        if (sectionOn)
            juce::DropShadow (accent.shadow, 6, { 0, 2 }).drawForPath (g, shape);

        drawGel (g, pill, sectionOn ? accent.band : Gels::off, pillH * 0.5f, false, 0.0f, hovered == s, false);
        g.setColour (accent.deep.darker (0.2f).withAlpha (sectionOn ? 0.25f : 0.1f));
        g.drawRoundedRectangle (pill.expanded (0.5f), pillH * 0.5f + 0.5f, 1.0f);

        const auto icon = juce::Rectangle<float> (pill.getX() + 14.0f, cy - 7.5f, 22.0f, 15.0f);

        if (section == dsp::Section::cassette)
            drawCassetteIcon (g, icon, juce::Colours::white);
        else
            drawCodecIcon (g, icon, juce::Colours::white);

        g.setFont (makeFont (14.0f, "Bold"));
        drawTextOnGel (g, section == dsp::Section::cassette ? "Cassette" : "Codec", pill.withTrimmedLeft (43.0f), juce::Justification::centredLeft,
                       sectionOn ? accent.textShadow : juce::Colour (0x40000000));
    }

    // Swap order
    const auto b = swapButtonArea();
    drawGel (g, b, Gels::segment, b.getHeight() * 0.5f, true, 0.16f, hovered == 2, false);
    drawSwapIcon (g, juce::Rectangle<float> (b.getX() + 12.0f, b.getCentreY() - 6.0f, 16.0f, 12.0f), Palette::ink2);
    g.setFont (makeFont (12.0f, true));
    g.setColour (hovered == 2 ? Palette::ink : Palette::ink2);
    g.drawText ("Swap order", b.withTrimmedLeft (34.0f), juce::Justification::centredLeft, false);
}

void ChainView::mouseMove (const juce::MouseEvent& e)
{
    int now = -1;

    if (swapButtonArea().contains (e.position))
        now = 2;
    else
        for (int s = 0; s < 2; ++s)
            if (juce::Rectangle<float> (x[(size_t) s], 12.0f, pillWidth ((dsp::Section) s), 34.0f).contains (e.position))
                now = s;

    if (now != hovered)
    {
        hovered = now;
        setMouseCursor (now >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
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
    mouseMove (e);

    if (hovered >= 0)
        swap();
}

void ChainView::swap()
{
    attachment.setValueAsCompleteGesture ((float) swapped (chain));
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
            m.text = m.maxDb <= -89.5f ? juce::String ("-inf") : juce::String (m.maxDb, 1).replace ("-", utf8 ("\xe2\x88\x92"));
    }

    repaint();
}

void LevelMeters::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    const float rowH = r.getHeight() / 2.0f;
    const char* names[] = { "In", "Out" };

    for (size_t i = 0; i < meters.size(); ++i)
    {
        const auto& m = meters[i];
        auto row = r.removeFromTop (rowH);
        const auto label = row.removeFromLeft (30.0f);
        const auto value = row.removeFromRight (42.0f);
        row.removeFromRight (4.0f);
        const auto track = row.withSizeKeepingCentre (row.getWidth(), 12.0f);
        auto x = [&] (float db) { return track.getX() + (juce::jlimit (-60.0f, 6.0f, db) + 60.0f) / 66.0f * track.getWidth(); };

        g.setColour (Palette::ink3);
        g.setFont (makeFont (11.5f, "Bold"));
        g.drawText (names[i], label, juce::Justification::centredLeft, false);

        juce::Path shape;
        shape.addRoundedRectangle (track, 6.0f);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xffe9f4fb), 0.0f, track.getY(), juce::Colours::white, 0.0f, track.getBottom(), false));
        g.fillPath (shape);

        {
            juce::Graphics::ScopedSaveState state (g);
            g.reduceClipRegion (shape);
            const float fill = x (m.rmsDb) - track.getX();

            if (fill > 0.5f)
            {
                juce::ColourGradient grad (juce::Colour (0xff46c9f2), track.getX(), 0.0f, juce::Colour (0xfff0482b), track.getRight(), 0.0f, false);
                grad.addColour (0.62, juce::Colour (0xff43d08f));
                grad.addColour (0.82, juce::Colour (0xffa6d93a));
                grad.addColour (0.9, juce::Colour (0xffffc03c));
                const auto lit = track.withWidth (juce::jmax (fill, 6.0f));
                g.setGradientFill (grad);
                g.fillRoundedRectangle (lit, 6.0f);
                g.setColour (juce::Colours::white.withAlpha (0.55f));
                g.fillRoundedRectangle (lit.withTrimmedTop (1.0f).withHeight (track.getHeight() * 0.45f).reduced (1.0f, 0.0f), 3.0f);
            }

            g.setGradientFill (juce::ColourGradient (juce::Colour (0, 60, 110).withAlpha (0.3f), 0.0f, track.getY(),
                                                     juce::Colour (0, 60, 110).withAlpha (0.0f), 0.0f, track.getY() + 3.5f, false));
            g.fillRect (track.withHeight (4.0f));

            if (m.holdDb > -59.0f)
            {
                g.setColour (m.holdDb > -0.05f ? Palette::warn : Palette::ink.withAlpha (0.55f));
                g.fillRect (x (m.holdDb) - 1.0f, track.getY() + 1.0f, 2.0f, track.getHeight() - 2.0f);
            }
        }

        g.setColour (juce::Colour (0, 80, 140).withAlpha (0.22f));
        g.strokePath (shape, juce::PathStrokeType (1.0f));

        g.setColour (m.clipTime > 0.0f ? Palette::warn : Palette::ink2);
        g.setFont (makeFont (11.5f, true));
        g.drawText (m.text, value, juce::Justification::centredRight, false);
    }
}
} // namespace slitage::ui
