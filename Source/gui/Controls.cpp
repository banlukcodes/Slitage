#include "Controls.h"

#include "LookAndFeel.h"

namespace slitage::ui
{
namespace
{
    /** A slot cut into the plate with a row of segments; the selected one (if any) is a pill of
        coloured metal. */
    void drawSegments (juce::Graphics& g, juce::Rectangle<float> area, const juce::StringArray& labels, int selected,
                       juce::Colour accent, bool enabled)
    {
        const auto r = area.reduced (1.0f);
        const float corner = r.getHeight() * 0.5f;

        // Shaded at the top, its lower lip catching the light
        g.setColour (juce::Colours::white.withAlpha (0.6f));
        g.drawRoundedRectangle (r.translated (0.0f, 0.8f).reduced (0.5f), corner, 1.0f);
        g.setColour (Palette::grid);
        g.fillRoundedRectangle (r, corner);
        g.setGradientFill (juce::ColourGradient (juce::Colours::black.withAlpha (0.1f), 0.0f, r.getY(),
                                                 juce::Colours::black.withAlpha (0.0f), 0.0f, r.getY() + 6.0f, false));
        g.fillRoundedRectangle (r, corner);
        g.setColour (Palette::outline);
        g.drawRoundedRectangle (r.reduced (0.5f), corner, 1.0f);

        const float w = r.getWidth() / (float) juce::jmax (1, labels.size());
        const auto font = makeFont (12.0f, true).withExtraKerningFactor (0.04f);

        for (int i = 0; i < labels.size(); ++i)
        {
            const auto seg = juce::Rectangle<float> (r.getX() + w * (float) i, r.getY(), w, r.getHeight());

            if (i == selected)
            {
                const auto pill = seg.reduced (2.0f);
                const float pc = pill.getHeight() * 0.5f;
                const auto c = enabled ? accent : Palette::off;
                g.setGradientFill (metalGradient (c, pill));
                g.fillRoundedRectangle (pill, pc);
                drawSheen (g, pill, pc, 0.3f);
                g.setColour (c.darker (0.6f).withAlpha (0.5f));
                g.drawRoundedRectangle (pill.reduced (0.5f), pc, 1.0f);
            }
            else if (i > 0 && i != selected + 1)
            {
                // thin separators between unselected segments
                g.setColour (Palette::outline.withAlpha (0.7f));
                g.drawVerticalLine (juce::roundToInt (seg.getX()), seg.getY() + 6.0f, seg.getBottom() - 6.0f);
            }

            g.setColour (i == selected ? juce::Colours::white : Palette::textDim);
            g.setFont (font);
            g.drawFittedText (labels[i], seg.reduced (3.0f, 0.0f).toNearestInt(), juce::Justification::centred, 1, 0.8f);
        }
    }
}

Knob::Knob (juce::AudioProcessorValueTreeState& state, const juce::String& paramID, const juce::String& captionText,
            juce::Colour colour, bool bipolar)
    : caption (captionText), accent (colour), param (*state.getParameter (paramID))
{
    slider.setName (paramID);   // gives each knob its own pattern of tarnish
    slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    slider.setRotaryParameters (juce::MathConstants<float>::pi * 1.25f, juce::MathConstants<float>::pi * 2.75f, true);
    slider.setColour (juce::Slider::rotarySliderFillColourId, accent);
    slider.setMouseDragSensitivity (220);
    slider.setVelocityModeParameters (0.6, 1, 0.0, true, juce::ModifierKeys::shiftModifier);
    slider.getProperties().set ("bipolar", bipolar);
    slider.onValueChange = [this] { repaint(); };
    addAndMakeVisible (slider);

    attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (state, paramID, slider);
    slider.setDoubleClickReturnValue (true, param.convertFrom0to1 (param.getDefaultValue()));

    // The field for an exact value lies where the value is shown; the knob paints its well and its rim
    valueEditor.setTitle (param.getName (64));
    valueEditor.setColour (juce::TextEditor::backgroundColourId, juce::Colours::transparentBlack);
    valueEditor.setColour (juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
    valueEditor.setColour (juce::TextEditor::focusedOutlineColourId, juce::Colours::transparentBlack);
    valueEditor.setColour (juce::TextEditor::textColourId, Palette::text);
    valueEditor.setColour (juce::TextEditor::highlightColourId, accent.withAlpha (0.3f));
    valueEditor.setColour (juce::TextEditor::highlightedTextColourId, Palette::text);
    valueEditor.setColour (juce::CaretComponent::caretColourId, accent);
    valueEditor.setFont (makeFont (14.0f, true));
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

void Knob::resized()
{
    auto r = getLocalBounds();
    r.removeFromTop (18);
    r.removeFromBottom (18);
    const int size = juce::jmin (r.getWidth(), r.getHeight());
    slider.setBounds (r.withSizeKeepingCentre (size, size));
    valueEditor.setBounds (fieldArea());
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
    auto r = getLocalBounds();
    const bool enabled = isEnabled();
    // The caption is engraved: a light edge under dark letters
    const auto captionArea = r.removeFromTop (18);
    g.setFont (makeFont (11.5f, true).withExtraKerningFactor (0.1f));
    g.setColour (juce::Colours::white.withAlpha (0.55f));
    g.drawText (caption, captionArea.translated (0, 1), juce::Justification::centred, false);
    g.setColour (enabled ? Palette::textDim : Palette::textFaint);
    g.drawText (caption, captionArea, juce::Justification::centred, false);

    const auto field = fieldArea().toFloat();
    constexpr float corner = 4.0f;

    if (isEditingValue())
    {
        // The open field: a raised well with the section's colour around it (the text is the editor's)
        g.setColour (Palette::raised);
        g.fillRoundedRectangle (field, corner);
        g.setColour (accent);
        g.drawRoundedRectangle (field.reduced (0.75f), corner, 1.5f);
        return;
    }

    if (hot)
    {
        // Under the pointer the value shows that it can be typed
        g.setColour (Palette::raised.withAlpha (0.6f));
        g.fillRoundedRectangle (field, corner);
        g.setColour (Palette::outline.withAlpha (0.6f));
        g.drawRoundedRectangle (field.reduced (0.5f), corner, 1.0f);
    }

    auto text = valueText ? valueText() : juce::String();

    if (text.isEmpty())
        text = param.getCurrentValueAsText();

    g.setColour (! enabled ? Palette::textDim
                           : (hot || slider.isMouseOverOrDragging() ? Palette::text : Palette::text.withAlpha (0.88f)));
    g.setFont (makeFont (14.0f, true));
    g.drawFittedText (text, valueArea(), juce::Justification::centred, 1, 0.85f);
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
    setHot (isEnabled() && ! isEditingValue() && valueArea().contains (e.getPosition()));
}

void Knob::mouseExit (const juce::MouseEvent&)
{
    setHot (false);
}

void Knob::mouseDown (const juce::MouseEvent& e)
{
    if (valueArea().contains (e.getPosition()))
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
    valueEditor.setBounds (fieldArea());
    valueEditor.setVisible (true);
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
SegmentedChoice::SegmentedChoice (juce::RangedAudioParameter& p, juce::StringArray l, juce::Colour a)
    : labels (std::move (l)), accent (a),
      attachment (p, [this] (float v) { selected = juce::roundToInt (v); repaint(); }, nullptr)
{
    attachment.sendInitialUpdate();
}

void SegmentedChoice::paint (juce::Graphics& g)
{
    drawSegments (g, getLocalBounds().toFloat(), labels, selected, accent, isEnabled());
}

void SegmentedChoice::mouseDown (const juce::MouseEvent& e)
{
    const int index = juce::jlimit (0, labels.size() - 1, (int) ((float) e.x / ((float) getWidth() / (float) labels.size())));

    if (index != selected)
        attachment.setValueAsCompleteGesture ((float) index);
}

//==============================================================================
GroupedChoice::GroupedChoice (juce::RangedAudioParameter& p, std::vector<Group> g, juce::Colour a)
    : groups (std::move (g)), accent (a),
      attachment (p, [this] (float v) { selected = juce::roundToInt (v); repaint(); }, nullptr)
{
    attachment.sendInitialUpdate();
}

std::vector<juce::Rectangle<float>> GroupedChoice::slotAreas() const
{
    auto r = getLocalBounds().toFloat();
    r.removeFromTop (captionHeight);
    float total = 0.0f;

    for (const auto& group : groups)
        total += group.weight;

    const float available = r.getWidth() - gap * (float) juce::jmax (0, (int) groups.size() - 1);
    std::vector<juce::Rectangle<float>> slots;

    for (const auto& group : groups)
    {
        slots.push_back (r.removeFromLeft (available * group.weight / juce::jmax (0.001f, total)));
        r.removeFromLeft (gap);
    }

    return slots;
}

void GroupedChoice::paint (juce::Graphics& g)
{
    const auto slots = slotAreas();
    const auto captionFont = makeFont (9.5f, "Demi Bold").withExtraKerningFactor (0.14f);
    int first = 0;

    for (size_t k = 0; k < groups.size(); ++k)
    {
        const auto& group = groups[k];
        const auto slot = slots[k];

        // The group's name, engraved above its slot
        const juce::Rectangle<float> caption (slot.getX(), 0.0f, slot.getWidth(), captionHeight - 2.0f);
        g.setFont (captionFont);
        g.setColour (juce::Colours::white.withAlpha (0.55f));
        g.drawText (group.caption, caption.translated (0.0f, 1.0f), juce::Justification::centred, false);
        g.setColour (isEnabled() ? Palette::textDim : Palette::textFaint);
        g.drawText (group.caption, caption, juce::Justification::centred, false);

        const int local = selected - first;
        drawSegments (g, slot, group.labels, local >= 0 && local < group.labels.size() ? local : -1, accent, isEnabled());
        first += group.labels.size();
    }
}

void GroupedChoice::mouseDown (const juce::MouseEvent& e)
{
    const auto slots = slotAreas();
    int first = 0;

    for (size_t k = 0; k < groups.size(); ++k)
    {
        const auto slot = slots[k];
        const int n = groups[k].labels.size();

        if (e.position.x >= slot.getX() - gap * 0.5f && e.position.x < slot.getRight() + gap * 0.5f && n > 0)
        {
            const int index = first + juce::jlimit (0, n - 1, (int) ((e.position.x - slot.getX()) / (slot.getWidth() / (float) n)));

            if (index != selected)
                attachment.setValueAsCompleteGesture ((float) index);

            return;
        }

        first += n;
    }
}

//==============================================================================
PowerButton::PowerButton (juce::AudioProcessorValueTreeState& state, const juce::String& paramID, const juce::String& name, juce::Colour a)
    : juce::Button (name), accent (a)
{
    setClickingTogglesState (true);
    attachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, paramID, *this);
}

void PowerButton::paintButton (juce::Graphics& g, bool highlighted, bool down)
{
    const float size = (float) juce::jmin (getWidth(), getHeight()) - 2.0f;
    const auto r = getLocalBounds().toFloat().withSizeKeepingCentre (size, size);
    const bool on = getToggleState();
    const auto c = r.getCentre();

    if (on)
    {
        // On: a bright white button, as if lit, with a faint halo on the band
        g.setColour (juce::Colours::white.withAlpha (0.28f));
        g.fillEllipse (r.expanded (1.5f));
        g.setGradientFill (juce::ColourGradient (juce::Colours::white, c.x, r.getY(), juce::Colour (0xffeceef0), c.x, r.getBottom(), false));
        g.fillEllipse (r);

        if (down)
        {
            g.setColour (juce::Colours::black.withAlpha (0.08f));
            g.fillEllipse (r);
        }

        g.setColour (juce::Colours::black.withAlpha (0.16f));
        g.drawEllipse (r.reduced (0.4f), 0.8f);
    }
    else
    {
        // Off: a black button, its rim catching a little light
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff2b2c2e), c.x, r.getY(), juce::Colour (0xff0b0b0c), c.x, r.getBottom(), false));
        g.fillEllipse (r);

        if (highlighted || down)
        {
            g.setColour (juce::Colours::white.withAlpha (down ? 0.04f : 0.09f));
            g.fillEllipse (r);
        }

        g.setColour (juce::Colours::white.withAlpha (0.3f));
        g.drawEllipse (r.reduced (0.4f), 0.8f);
    }

    // The power symbol: an open ring and a bar through the gap
    const float rad = size * 0.24f;
    juce::Path ring;
    ring.addCentredArc (c.x, c.y, rad, rad, 0.0f, 0.75f, juce::MathConstants<float>::twoPi - 0.75f, true);
    juce::Path bar;
    bar.startNewSubPath (c.x, c.y - rad * 1.3f);
    bar.lineTo (c.x, c.y - rad * 0.15f);
    g.setColour (on ? accent.darker (0.2f) : juce::Colour (0xff8b8d90));
    const juce::PathStrokeType stroke (juce::jmax (1.6f, size * 0.09f), juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
    g.strokePath (ring, stroke);
    g.strokePath (bar, stroke);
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
    r.removeFromRight (5.0f);

    // Engraved like the labels around it: a light edge under dark letters, darker while the pointer is on it
    const auto font = makeFont (11.0f, true).withExtraKerningFactor (0.06f);
    g.setFont (font);
    g.setColour (juce::Colours::white.withAlpha (0.55f));
    g.drawText (text, r.translated (0.0f, 1.0f), juce::Justification::centredRight, false);
    g.setColour (hot ? Palette::text : Palette::textDim);
    g.drawText (text, r, juce::Justification::centredRight, false);

    const float cy = r.getCentreY();
    juce::Path v;
    v.startNewSubPath (chevron.getX() + 1.0f, cy - 2.0f);
    v.lineTo (chevron.getCentreX(), cy + 2.0f);
    v.lineTo (chevron.getRight() - 1.0f, cy - 2.0f);
    g.strokePath (v, juce::PathStrokeType (1.3f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

//==============================================================================
IconButton::IconButton (const juce::String& name, Icon i) : juce::Button (name), icon (i) {}

void IconButton::paintButton (juce::Graphics& g, bool highlighted, bool down)
{
    const auto r = getLocalBounds().toFloat().reduced (1.0f);
    drawRaisedButton (g, r, r.getHeight() * 0.5f, highlighted && isEnabled(), down);

    const auto c = r.getCentre();
    const float s = juce::jmin (r.getWidth(), r.getHeight()) * 0.22f;
    g.setColour (isEnabled() ? (highlighted ? Palette::text : Palette::textDim) : Palette::textFaint);
    const juce::PathStrokeType stroke (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
    juce::Path p;

    switch (icon)
    {
        case Icon::Undo:
        case Icon::Redo:
        {
            // A curved arrow over the top that ends pointing down on the left (undo) or, mirrored, on the right (redo).
            const float rad = s * 1.05f;
            const auto cc = c.translated (0.0f, s * 0.2f);
            p.addCentredArc (cc.x, cc.y, rad, rad, 0.0f, 2.1f, -juce::MathConstants<float>::halfPi, true);
            juce::Path head;
            const float tipX = cc.x - rad, tipY = cc.y + s * 0.5f;
            head.startNewSubPath (tipX - s * 0.5f, tipY - s * 0.6f);
            head.lineTo (tipX, tipY);
            head.lineTo (tipX + s * 0.5f, tipY - s * 0.6f);

            if (icon == Icon::Redo)
            {
                const auto mirror = juce::AffineTransform::scale (-1.0f, 1.0f, c.x, c.y);
                p.applyTransform (mirror);
                head.applyTransform (mirror);
            }

            g.strokePath (p, stroke);
            g.strokePath (head, stroke);
            break;
        }

        case Icon::Previous:
        case Icon::Next:
        {
            const float dir = icon == Icon::Next ? 1.0f : -1.0f;
            p.startNewSubPath (c.x - dir * s * 0.45f, c.y - s * 0.9f);
            p.lineTo (c.x + dir * s * 0.45f, c.y);
            p.lineTo (c.x - dir * s * 0.45f, c.y + s * 0.9f);
            g.strokePath (p, stroke);
            break;
        }

        case Icon::Menu:
            for (int i = -1; i <= 1; ++i)
                g.fillEllipse (c.x + (float) i * s * 1.0f - 1.6f, c.y - 1.6f, 3.2f, 3.2f);
            break;
    }
}
} // namespace slitage::ui
