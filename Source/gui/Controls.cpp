#include "Controls.h"

namespace slitage::ui
{
Knob::Knob (juce::AudioProcessorValueTreeState& state, const juce::String& paramID, const juce::String& captionText,
            const Accent& a, bool bipolar)
    : caption (captionText), accent (a), param (*state.getParameter (paramID))
{
    slider.setName (paramID);
    slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    slider.setRotaryParameters (juce::MathConstants<float>::pi * 1.25f, juce::MathConstants<float>::pi * 2.75f, true);
    slider.setColour (juce::Slider::rotarySliderFillColourId, accent.deep);
    slider.setMouseDragSensitivity (220);
    slider.setVelocityModeParameters (0.6, 1, 0.0, true, juce::ModifierKeys::shiftModifier);
    slider.getProperties().set ("bipolar", bipolar);
    slider.onValueChange = [this] { repaint(); };
    addAndMakeVisible (slider);

    attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (state, paramID, slider);
    slider.setDoubleClickReturnValue (true, param.convertFrom0to1 (param.getDefaultValue()));

    // The field for an exact value lies where the value is shown; the knob paints the field
    valueEditor.setTitle (param.getName (64));
    valueEditor.setColour (juce::TextEditor::backgroundColourId, juce::Colours::transparentBlack);
    valueEditor.setColour (juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
    valueEditor.setColour (juce::TextEditor::focusedOutlineColourId, juce::Colours::transparentBlack);
    valueEditor.setColour (juce::TextEditor::textColourId, Palette::ink);
    valueEditor.setColour (juce::TextEditor::highlightColourId, accent.light.withAlpha (0.5f));
    valueEditor.setColour (juce::TextEditor::highlightedTextColourId, Palette::ink);
    valueEditor.setColour (juce::CaretComponent::caretColourId, accent.deep);
    valueEditor.setFont (makeFont (12.5f, true));
    valueEditor.setJustification (juce::Justification::centred);
    valueEditor.setBorder (juce::BorderSize<int> (0));
    valueEditor.setIndents (2, 0);
    valueEditor.setScrollbarsShown (false);
    valueEditor.setPopupMenuEnabled (false);   // its menu is a window of its own, and a click there would close the field
    valueEditor.setInputRestrictions (24);
    valueEditor.onReturnKey = [this] { closeValueEditor (true); };
    valueEditor.onEscapeKey = [this] { closeValueEditor (false); };
    valueEditor.onFocusLost = [this] { closeValueEditor (true); };
    addChildComponent (valueEditor);
}

Knob::~Knob()
{
    juce::Desktop::getInstance().removeGlobalMouseListener (&outsideClick);
}

juce::String Knob::shownText() const
{
    auto text = valueText ? valueText() : juce::String();
    return text.isNotEmpty() ? text : param.getCurrentValueAsText();
}

juce::Rectangle<int> Knob::valueArea() const
{
    const auto font = makeFont (12.0f, true);
    const float textWidth = juce::GlyphArrangement::getStringWidth (font, isEditingValue() ? juce::String ("-000.00 kbit/s") : shownText());
    const int w = juce::jlimit (62, getWidth(), (int) std::ceil (textWidth) + 20);
    return { (getWidth() - w) / 2, getHeight() - 20, w, 20 };
}

void Knob::resized()
{
    auto r = getLocalBounds();
    r.removeFromTop (captionHeight);
    r.removeFromBottom (valueHeight);
    const int size = juce::jmin (r.getWidth(), r.getHeight());
    slider.setBounds (r.withSizeKeepingCentre (size, size));
    valueEditor.setBounds (valueArea().reduced (6, 2));
}

void Knob::enablementChanged()
{
    if (! isEnabled())
    {
        closeValueEditor (false);
        setHot (false);
    }

    repaint();
}

void Knob::paint (juce::Graphics& g)
{
    const bool enabled = isEnabled();
    const float alpha = enabled ? 1.0f : 0.5f;

    g.setFont (makeFont (12.5f, true));
    g.setColour (Palette::ink2.withMultipliedAlpha (alpha));
    g.drawText (caption, getLocalBounds().removeFromTop (captionHeight - 3), juce::Justification::centred, false);

    const auto field = valueArea().toFloat();
    const float corner = field.getHeight() * 0.5f;

    if (! enabled)
        g.beginTransparencyLayer (alpha);

    drawField (g, field, corner, hot || isEditingValue());

    if (isEditingValue())
    {
        // The open field: the section's colour around it (the text is the editor's)
        g.setColour (accent.deep);
        g.drawRoundedRectangle (field.expanded (0.5f), corner + 0.5f, 1.5f);
    }
    else
    {
        g.setColour (Palette::ink);
        g.setFont (makeFont (12.0f, true));
        g.drawFittedText (shownText(), field.toNearestInt().reduced (4, 0), juce::Justification::centred, 1, 0.85f);
    }

    if (! enabled)
        g.endTransparencyLayer();
}

void Knob::setHot (bool h)
{
    if (h != hot)
    {
        hot = h;
        setMouseCursor (h ? juce::MouseCursor::IBeamCursor : juce::MouseCursor::NormalCursor);
        repaint();
    }
}

void Knob::mouseMove (const juce::MouseEvent& e)
{
    setHot (isEnabled() && ! isEditingValue() && valueArea().expanded (0, 2).contains (e.getPosition()));
}

void Knob::mouseExit (const juce::MouseEvent&)
{
    setHot (false);
}

void Knob::mouseDown (const juce::MouseEvent& e)
{
    if (valueArea().expanded (0, 2).contains (e.getPosition()))
        showValueEditor();
}

juce::String Knob::getTooltip()
{
    return hot ? juce::String ("Click to type an exact value.") : juce::String();
}

void Knob::showValueEditor()
{
    if (! isEnabled() || isEditingValue())
        return;

    setHot (false);
    valueEditor.setText (param.getCurrentValueAsText(), false);
    valueEditor.setVisible (true);
    resized();   // the field is as wide as the longest value while it is open
    valueEditor.grabKeyboardFocus();
    valueEditor.selectAll();
    juce::Desktop::getInstance().addGlobalMouseListener (&outsideClick);
    repaint();
}

void Knob::closeValueEditor (bool apply)
{
    if (! isEditingValue())
        return;   // e.g. the focus loss that closing it causes

    const auto text = valueEditor.getText();
    juce::Desktop::getInstance().removeGlobalMouseListener (&outsideClick);
    valueEditor.setVisible (false);   // gives the keyboard focus away
    resized();
    repaint();

    if (apply)
        setValueFromText (text);
}

bool Knob::setValueFromText (const juce::String& typed)
{
    const auto text = typed.trim();

    if (text.isEmpty())
        return false;

    const float value = param.getValueForText (text);

    if (! std::isfinite (value))
        return false;

    // A number, with or without its unit, or a word the parameter shows itself
    if (! text.containsAnyOf ("0123456789") && ! param.getText (value, 64).trim().equalsIgnoreCase (text))
        return false;

    if (onBeginEdit != nullptr)
        onBeginEdit();

    if (! juce::exactlyEqual (value, param.getValue()))
    {
        param.beginChangeGesture();
        param.setValueNotifyingHost (value);
        param.endChangeGesture();
    }

    if (onEndEdit != nullptr)
        onEndEdit();

    return true;
}

void Knob::pressedWhileEditing (juce::Component& target)
{
    if (&target != &valueEditor && ! valueEditor.isParentOf (&target))
        closeValueEditor (true);
}

void Knob::OutsideClick::mouseDown (const juce::MouseEvent& e)
{
    if (e.originalComponent != nullptr)
        knob.pressedWhileEditing (*e.originalComponent);
}

//==============================================================================
SegmentedChoice::SegmentedChoice (juce::RangedAudioParameter& p, juce::StringArray l, const Accent& a)
    : labels (std::move (l)), accent (a),
      attachment (p, [this] (float v) { selected = juce::roundToInt (v); repaint(); }, nullptr)
{
    attachment.sendInitialUpdate();
}

void SegmentedChoice::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat().reduced (1.0f);
    const float corner = r.getHeight() * 0.5f;
    drawGel (g, r, Gels::segment, corner, true, 0.16f);

    juce::Path shape;
    shape.addRoundedRectangle (r, corner);
    const float w = r.getWidth() / (float) juce::jmax (1, labels.size());
    const auto font = makeFont (12.5f, true);

    for (int i = 0; i < labels.size(); ++i)
    {
        const auto seg = juce::Rectangle<float> (r.getX() + w * (float) i, r.getY(), w, r.getHeight());

        if (i == selected)
        {
            juce::Graphics::ScopedSaveState state (g);
            g.reduceClipRegion (shape);
            g.setGradientFill (accent.selected.gradient (seg));
            g.fillRect (seg);
            g.setColour (juce::Colours::white.withAlpha (0.75f));
            g.fillRect (seg.withHeight (1.0f));
        }
        else if (i > 0 && i != selected + 1)
        {
            g.setColour (juce::Colour (0, 85, 150).withAlpha (0.16f));
            g.fillRect (seg.getX(), seg.getY(), 1.0f, seg.getHeight());
        }

        g.setFont (font);

        if (i == selected)
            drawTextOnGel (g, labels[i], seg.reduced (3.0f, 0.0f), juce::Justification::centred, accent.textShadow);
        else
        {
            g.setColour (Palette::ink2);
            g.drawFittedText (labels[i], seg.reduced (3.0f, 0.0f).toNearestInt(), juce::Justification::centred, 1, 0.8f);
        }
    }
}

void SegmentedChoice::mouseDown (const juce::MouseEvent& e)
{
    const int index = juce::jlimit (0, labels.size() - 1, (int) ((float) e.x / ((float) getWidth() / (float) labels.size())));

    if (index != selected)
        attachment.setValueAsCompleteGesture ((float) index);
}

//==============================================================================
PowerButton::PowerButton (juce::AudioProcessorValueTreeState& state, const juce::String& paramID, const juce::String& name)
    : juce::Button (name)
{
    setClickingTogglesState (true);
    attachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, paramID, *this);
}

void PowerButton::paintButton (juce::Graphics& g, bool highlighted, bool down)
{
    const float size = (float) juce::jmin (getWidth(), getHeight()) - 6.0f;
    const auto r = getLocalBounds().toFloat().withSizeKeepingCentre (size, size);
    const bool on = getToggleState();
    const auto c = r.getCentre();

    // Faded while it cannot be used (the codec's in low latency)
    if (! isEnabled())
        g.beginTransparencyLayer (0.45f);

    // A white ring around it, and its shadow
    juce::Path disc;
    disc.addEllipse (r.expanded (2.0f));
    juce::DropShadow (juce::Colour (0, 40, 80).withAlpha (0.45f), 4, { 0, 2 }).drawForPath (g, disc);
    g.setColour (juce::Colours::white.withAlpha (0.9f));
    g.fillEllipse (r.expanded (2.0f));

    juce::ColourGradient glass (on ? juce::Colour (0xffe9ffd6) : juce::Colour (0xfff2f2f2), c.x, r.getY() + 0.28f * size,
                                on ? juce::Colour (0xff2c8c1b) : juce::Colour (0xff8e959c), c.x + 0.72f * size, r.getY() + 0.28f * size, true);
    glass.addColour (on ? 0.38 : 0.6, on ? juce::Colour (0xff86e05a) : juce::Colour (0xffb8bec4));

    if (on)
        glass.addColour (0.78, juce::Colour (0xff3fae29));

    g.setGradientFill (glass);
    g.fillEllipse (r);

    if (highlighted || down)
    {
        g.setColour (down ? juce::Colours::black.withAlpha (0.08f) : juce::Colours::white.withAlpha (0.15f));
        g.fillEllipse (r);
    }

    // The power symbol, in white
    const float s = size / 28.0f;
    juce::Path ring, bar;
    ring.addCentredArc (c.x, c.y + 0.6f * s, 5.0f * s, 5.0f * s, 0.0f, 0.73f, juce::MathConstants<float>::twoPi - 0.73f, true);
    bar.startNewSubPath (c.x, c.y - 5.6f * s);
    bar.lineTo (c.x, c.y - 0.4f * s);
    const juce::PathStrokeType stroke (1.9f * s, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
    g.setColour (juce::Colours::black.withAlpha (on ? 0.18f : 0.12f));
    g.strokePath (ring, stroke, juce::AffineTransform::translation (0.0f, 0.8f));
    g.strokePath (bar, stroke, juce::AffineTransform::translation (0.0f, 0.8f));
    g.setColour (juce::Colours::white);
    g.strokePath (ring, stroke);
    g.strokePath (bar, stroke);

    if (! isEnabled())
        g.endTransparencyLayer();
}

//==============================================================================
void MenuLabel::setText (const juce::String& t)
{
    if (t != text)
    {
        text = t;
        repaint();
    }
}

void MenuLabel::setHot (bool h)
{
    if (h != hot)
    {
        hot = h;
        setMouseCursor (h ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
        repaint();
    }
}

void MenuLabel::mouseDown (const juce::MouseEvent&)
{
    if (onClick)
        onClick();
}

void MenuLabel::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    const auto chevron = r.removeFromRight (9.0f);
    r.removeFromRight (4.0f);
    const auto colour = hot ? Palette::ink : Palette::ink2;
    g.setFont (makeFont (12.0f, true));
    g.setColour (colour);
    g.drawText (text, r, juce::Justification::centredRight, false);
    drawChevronDown (g, chevron, colour);
}

//==============================================================================
IconButton::IconButton (const juce::String& name, Icon i) : juce::Button (name), icon (i) {}

void IconButton::paintButton (juce::Graphics& g, bool highlighted, bool down)
{
    const auto r = getLocalBounds().toFloat().reduced (1.0f);

    if (! isEnabled())
        g.beginTransparencyLayer (0.45f);

    drawGel (g, r, Gels::key, r.getHeight() * 0.5f, false, 0.5f, highlighted && isEnabled(), down);

    const auto c = r.getCentre();
    g.setColour (Palette::ink);
    const juce::PathStrokeType stroke (1.9f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
    juce::Path p;

    switch (icon)
    {
        case Icon::Previous:
        case Icon::Next:
        {
            const float dir = icon == Icon::Next ? 1.0f : -1.0f;
            p.startNewSubPath (c.x - dir * 2.2f, c.y - 4.5f);
            p.lineTo (c.x + dir * 2.3f, c.y);
            p.lineTo (c.x - dir * 2.2f, c.y + 4.5f);
            g.strokePath (p, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            break;
        }

        case Icon::Undo:
        case Icon::Redo:
        {
            // An arrow to the left over a hook (mirrored for redo), as in the 14 x 12 drawing of the design
            p.startNewSubPath (4.5f, 2.0f);
            p.lineTo (1.5f, 5.0f);
            p.lineTo (4.5f, 8.0f);
            p.startNewSubPath (2.0f, 5.0f);
            p.lineTo (8.5f, 5.0f);
            p.addCentredArc (8.5f, 8.0f, 3.0f, 3.0f, 0.0f, 0.0f, juce::MathConstants<float>::pi, false);
            p.lineTo (6.0f, 11.0f);
            auto t = juce::AffineTransform::translation (c.x - 7.0f, c.y - 6.5f);

            if (icon == Icon::Redo)
                t = juce::AffineTransform::scale (-1.0f, 1.0f, 7.0f, 6.0f).translated (c.x - 7.0f, c.y - 6.5f);

            g.strokePath (p, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded), t);
            break;
        }

        case Icon::Menu:
            for (int i = -1; i <= 1; ++i)
                g.fillEllipse (c.x + (float) i * 5.0f - 1.6f, c.y - 1.6f, 3.2f, 3.2f);
            break;
    }

    juce::ignoreUnused (stroke);

    if (! isEnabled())
        g.endTransparencyLayer();
}

//==============================================================================
void PresetField::paintButton (juce::Graphics& g, bool highlighted, bool down)
{
    const auto r = getLocalBounds().toFloat().reduced (1.0f);
    const float corner = r.getHeight() * 0.5f;

    g.setColour (juce::Colours::white.withAlpha (0.7f));   // the lit lip under the field
    g.fillRoundedRectangle (r.translated (0.0f, 1.0f), corner);
    g.setGradientFill (juce::ColourGradient (juce::Colours::white, 0.0f, r.getY(), juce::Colour (0xfff1f9ff), 0.0f, r.getBottom(), false));
    g.fillRoundedRectangle (r, corner);

    {
        juce::Path shape;
        shape.addRoundedRectangle (r, corner);
        juce::Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (shape);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0, 60, 120).withAlpha (0.22f), 0.0f, r.getY(),
                                                 juce::Colour (0, 60, 120).withAlpha (0.0f), 0.0f, r.getY() + 4.0f, false));
        g.fillRect (r.withHeight (5.0f));
    }

    g.setColour (juce::Colour (0, 70, 140).withAlpha (highlighted || down ? 0.6f : 0.45f));
    g.drawRoundedRectangle (r.reduced (0.5f), corner - 0.5f, 1.0f);

    if (editing)
        return;

    auto text = r.reduced (34.0f, 0.0f);
    g.setColour (Palette::ink);
    g.setFont (makeFont (15.0f, true));
    g.drawFittedText (getButtonText(), text.toNearestInt(), juce::Justification::centred, 1, 0.8f);
    drawChevronDown (g, r.withTrimmedLeft (r.getWidth() - 30.0f).withTrimmedRight (12.0f), Palette::ink3);
}
} // namespace slitage::ui
