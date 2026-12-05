#include "LookAndFeel.h"

#include "CatLogo.h"
#include "Silver.h"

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

float drawWordmark (juce::Graphics& g, const juce::String& text, juce::Rectangle<float> area, float inkHeight)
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
        return area.getX();

    const float above = -b.getY();
    path.applyTransform (juce::AffineTransform::translation (-b.getX(), above * 0.5f)
                             .scaled (inkHeight / above)
                             .translated (area.getX(), area.getCentreY()));
    g.fillPath (path);
    g.strokePath (path, juce::PathStrokeType (inkHeight * 0.045f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    return path.getBounds().getRight();
}

juce::ColourGradient metalGradient (juce::Colour tint, juce::Rectangle<float> r)
{
    // Satin metal: light from above, a soft horizon in the middle, deeper at the bottom.
    juce::ColourGradient grad (tint.brighter (0.24f), 0.0f, r.getY(), tint.darker (0.2f), 0.0f, r.getBottom(), false);
    grad.addColour (0.46, tint.brighter (0.06f));
    grad.addColour (0.56, tint);
    return grad;
}

void drawSheen (juce::Graphics& g, juce::Rectangle<float> r, float corner, float strength)
{
    juce::Path shape;
    shape.addRoundedRectangle (r, corner);
    g.saveState();
    g.reduceClipRegion (shape);

    // Soft light over the upper part (satin, not gloss), and a fine bright line along the top edge.
    g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (strength * 0.5f), 0.0f, r.getY(),
                                             juce::Colours::white.withAlpha (0.0f), 0.0f, r.getY() + r.getHeight() * 0.55f, false));
    g.fillRect (r);
    g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (juce::jmin (1.0f, strength * 1.6f)), 0.0f, r.getY(),
                                             juce::Colours::white.withAlpha (0.0f), 0.0f, r.getY() + juce::jmax (4.0f, r.getHeight() * 0.35f), false));
    g.drawRoundedRectangle (r.reduced (1.0f), juce::jmax (0.0f, corner - 1.0f), 1.0f);
    g.restoreState();
}

void drawSilverKnob (juce::Graphics& g, juce::Rectangle<float> r, bool enabled, uint32_t seed)
{
    const auto c = r.getCentre();
    const float rad = r.getWidth() * 0.5f;

    // A short shadow on the plate
    g.setColour (juce::Colours::black.withAlpha (0.09f));
    g.fillEllipse (r.translated (0.0f, rad * 0.1f + 1.0f).expanded (rad * 0.03f));
    g.setColour (juce::Colours::black.withAlpha (0.12f));
    g.fillEllipse (r.translated (0.0f, rad * 0.04f + 0.5f));

    // The skirt: polished metal, bright above and dark below
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xffe6e9eb), c.x, r.getY(), juce::Colour (0xff5b6066), c.x, r.getBottom(), false));
    g.fillEllipse (r);
    g.setColour (juce::Colours::black.withAlpha (0.32f));
    g.drawEllipse (r.reduced (0.4f), 0.8f);

    // The cap: a dome of polished silver that mirrors a bright window up to the left
    const auto face = r.reduced (rad * 0.13f);
    const float fr = face.getWidth() * 0.5f;
    juce::ColourGradient body (juce::Colour (0xfffafbfb), c.x - fr * 0.38f, c.y - fr * 0.45f,
                               juce::Colour (0xff868c93), c.x + fr * 0.8f, c.y + fr * 0.9f, true);
    body.addColour (0.35, juce::Colour (0xffdee1e4));
    body.addColour (0.7, juce::Colour (0xffb1b6bb));
    g.setGradientFill (body);
    g.fillEllipse (face);

    // Tarnish: soft patches, and a darker film along the rim
    silver::drawBlotches (g, face, seed, enabled ? 1.0f : 0.6f);

    // A small, sharp glint
    g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (0.8f), c.x - fr * 0.42f, c.y - fr * 0.5f,
                                             juce::Colours::white.withAlpha (0.0f), c.x - fr * 0.42f + fr * 0.3f, c.y - fr * 0.5f, true));
    g.fillEllipse (face);

    // The edge of the cap catches light at the top and falls into shade at the bottom
    g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (0.85f), c.x, face.getY(),
                                             juce::Colours::black.withAlpha (0.3f), c.x, face.getBottom(), false));
    g.drawEllipse (face.reduced (0.5f), 1.0f);

    if (! enabled)
    {
        g.setColour (Palette::panel.withAlpha (0.45f));
        g.fillEllipse (r);
    }
}

void drawRaisedButton (juce::Graphics& g, juce::Rectangle<float> r, float corner, bool highlighted, bool down)
{
    const juce::Colour top    = down ? juce::Colour (0xffd5d9dc) : (highlighted ? juce::Colour (0xfff8f9fa) : juce::Colour (0xffeef0f2));
    const juce::Colour bottom = down ? juce::Colour (0xffdfe2e5) : (highlighted ? juce::Colour (0xffdadee1) : juce::Colour (0xffd2d6da));
    g.setGradientFill (juce::ColourGradient (top, 0.0f, r.getY(), bottom, 0.0f, r.getBottom(), false));
    g.fillRoundedRectangle (r, corner);

    if (! down)
        drawSheen (g, r, corner, 0.45f);

    g.setColour (highlighted ? Palette::outline.darker (0.2f) : Palette::outline);
    g.drawRoundedRectangle (r.reduced (0.5f), corner, 1.0f);
}

//==============================================================================
SlitageLookAndFeel::SlitageLookAndFeel()
{
    setColourScheme (getLightColourScheme());

    setColour (juce::ResizableWindow::backgroundColourId, Palette::background);
    setColour (juce::PopupMenu::backgroundColourId, Palette::panel);
    setColour (juce::PopupMenu::textColourId, Palette::text);
    setColour (juce::PopupMenu::headerTextColourId, Palette::textDim);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, Palette::grid);
    setColour (juce::PopupMenu::highlightedTextColourId, Palette::text);
    setColour (juce::TextButton::buttonColourId, Palette::raised);
    setColour (juce::TextButton::buttonOnColourId, Palette::global);
    setColour (juce::TextButton::textColourOffId, Palette::textDim);
    setColour (juce::TextButton::textColourOnId, juce::Colours::white);
    setColour (juce::TextEditor::backgroundColourId, Palette::raised);
    setColour (juce::TextEditor::textColourId, Palette::text);
    setColour (juce::TextEditor::outlineColourId, Palette::outline);
    setColour (juce::TextEditor::focusedOutlineColourId, Palette::global);
    setColour (juce::TextEditor::highlightColourId, Palette::global.withAlpha (0.25f));
    setColour (juce::CaretComponent::caretColourId, Palette::global);
    setColour (juce::TooltipWindow::backgroundColourId, Palette::raised);
    setColour (juce::TooltipWindow::textColourId, Palette::text);
    setColour (juce::TooltipWindow::outlineColourId, Palette::outline);
    setColour (juce::Slider::rotarySliderFillColourId, Palette::global);
    setColour (juce::Label::textColourId, Palette::text);
    setColour (juce::AlertWindow::backgroundColourId, Palette::panel);
    setColour (juce::AlertWindow::textColourId, Palette::text);
    setColour (juce::AlertWindow::outlineColourId, Palette::outline);
}

void SlitageLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height, float pos,
                                           float startAngle, float endAngle, juce::Slider& slider)
{
    const auto bounds = juce::Rectangle<int> (x, y, width, height).toFloat().reduced (2.0f);
    const float size = juce::jmin (bounds.getWidth(), bounds.getHeight());
    const auto area = bounds.withSizeKeepingCentre (size, size);
    const auto centre = area.getCentre();
    const float radius = size * 0.5f;
    const float track = juce::jmax (3.0f, radius * 0.085f);
    const float arcR = radius - track * 0.5f - 1.0f;
    const float angle = startAngle + pos * (endAngle - startAngle);
    const bool enabled = slider.isEnabled();
    const auto accent = enabled ? slider.findColour (juce::Slider::rotarySliderFillColourId) : Palette::off;
    const bool hover = enabled && slider.isMouseOverOrDragging();
    const juce::PathStrokeType stroke (track, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);

    // The track: a groove cut into the plate
    juce::Path trackPath;
    trackPath.addCentredArc (centre.x, centre.y, arcR, arcR, 0.0f, startAngle, endAngle, true);
    g.setColour (juce::Colours::white.withAlpha (0.6f));
    g.strokePath (trackPath, stroke, juce::AffineTransform::translation (0.0f, 0.8f));
    g.setColour (juce::Colour (0xffbfc4c9));
    g.strokePath (trackPath, stroke);

    float a0 = startAngle, a1 = angle;

    if ((bool) slider.getProperties().getWithDefault ("bipolar", false))
    {
        a0 = (startAngle + endAngle) * 0.5f;

        if (a1 < a0)
            std::swap (a0, a1);
    }

    if (a1 - a0 > 0.001f)
    {
        juce::Path value;
        value.addCentredArc (centre.x, centre.y, arcR, arcR, 0.0f, a0, a1, true);
        g.setColour (enabled ? (hover ? accent.brighter (0.12f) : accent) : accent.withAlpha (0.6f));
        g.strokePath (value, stroke);
    }

    // The knob, and its pointer engraved in the cap
    const float bodyR = arcR - track * 1.7f;
    const auto body = juce::Rectangle<float> (bodyR * 2.0f, bodyR * 2.0f).withCentre (centre);
    drawSilverKnob (g, body, enabled, silver::seedOf (slider.getName()));

    juce::Path pointer;
    const float pw = juce::jmax (2.2f, bodyR * 0.085f);
    pointer.addRoundedRectangle (-pw * 0.5f, -bodyR * 0.8f, pw, bodyR * 0.44f, pw * 0.5f);
    const auto place = juce::AffineTransform::rotation (angle).translated (centre.x, centre.y);
    g.setColour (juce::Colours::white.withAlpha (enabled ? 0.55f : 0.3f));
    g.fillPath (pointer, place.translated (0.0f, 0.9f));
    g.setColour (enabled ? Palette::metalDark : Palette::metalDark.withAlpha (0.45f));
    g.fillPath (pointer, place);
}

void SlitageLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&,
                                               bool highlighted, bool down)
{
    const auto r = b.getLocalBounds().toFloat().reduced (1.0f);
    const float corner = r.getHeight() * 0.5f;

    if (b.getToggleState())
    {
        const auto flavour = b.isEnabled() ? b.findColour (juce::TextButton::buttonOnColourId) : Palette::off;
        const auto c = down ? flavour.darker (0.08f) : (highlighted ? flavour.brighter (0.08f) : flavour);
        g.setGradientFill (metalGradient (c, r));
        g.fillRoundedRectangle (r, corner);
        drawSheen (g, r, corner, 0.3f);
        g.setColour (flavour.darker (0.6f).withAlpha (0.6f));
        g.drawRoundedRectangle (r.reduced (0.5f), corner, 1.0f);
        return;
    }

    drawRaisedButton (g, r, corner, highlighted, down);
}

void SlitageLookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& b, bool highlighted, bool)
{
    g.setFont (getTextButtonFont (b, b.getHeight()));

    if (! b.isEnabled())
        g.setColour (Palette::textFaint);
    else if (b.getToggleState())
        g.setColour (juce::Colours::white);
    else
        g.setColour (highlighted ? Palette::text : b.findColour (juce::TextButton::textColourOffId));

    g.drawFittedText (b.getButtonText(), b.getLocalBounds().reduced (6, 0), juce::Justification::centred, 1, 0.8f);
}

juce::Font SlitageLookAndFeel::getTextButtonFont (juce::TextButton&, int buttonHeight)
{
    return makeFont (juce::jlimit (11.0f, 14.0f, (float) buttonHeight * 0.48f), true).withExtraKerningFactor (0.05f);
}

juce::Font SlitageLookAndFeel::getPopupMenuFont()
{
    return makeFont (15.0f);
}

void SlitageLookAndFeel::drawPopupMenuBackground (juce::Graphics& g, int width, int height)
{
    g.fillAll (Palette::panel);
    g.setColour (Palette::outline);
    g.drawRect (0, 0, width, height, 1);
}

void SlitageLookAndFeel::drawTooltip (juce::Graphics& g, const juce::String& text, int width, int height)
{
    const auto r = juce::Rectangle<float> (0.0f, 0.0f, (float) width, (float) height);
    g.setColour (Palette::raised);
    g.fillRoundedRectangle (r, 8.0f);
    g.setColour (Palette::outline);
    g.drawRoundedRectangle (r.reduced (0.5f), 8.0f, 1.0f);
    g.setColour (Palette::text);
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
