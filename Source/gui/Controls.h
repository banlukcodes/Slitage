#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "LookAndFeel.h"

#include <functional>

namespace slitage::ui
{
/** Rotary knob of clear glass with a caption above and the current value in a small field below. A click
    on the value opens it for an exact value: Enter or a click elsewhere sets what was typed, Escape
    leaves the value as it was. */
class Knob : public juce::Component,
             public juce::TooltipClient
{
public:
    Knob (juce::AudioProcessorValueTreeState& state, const juce::String& paramID, const juce::String& caption,
          const Accent& accent, bool bipolar = false);
    ~Knob() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void enablementChanged() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    juce::String getTooltip() override;

    /** Shows this text under the knob instead of the parameter's own value (empty: use the value). */
    void setValueText (std::function<juce::String()> f)   { valueText = std::move (f); repaint(); }

    /** Opens the field for typing a value, as a click on the value does. */
    void showValueEditor();

    /** Closes the field; with apply, sets the value typed in it (if it is one). */
    void closeValueEditor (bool apply);

    /** A press anywhere while the field is open (the knob listens to them all then): outside the field it
        sets the value typed so far, before the editor's listener for that press begins a new undo step. */
    void pressedWhileEditing (juce::Component& target);

    bool isEditingValue() const noexcept           { return valueEditor.isVisible(); }
    juce::TextEditor& getValueEditor() noexcept    { return valueEditor; }

    /** Sets the parameter from typed text as one gesture: a number, with or without its unit ("-6", "4,5 kHz",
        "128k"), or a word the parameter shows itself ("Off"). Anything else is false and changes nothing. */
    bool setValueFromText (const juce::String& text);

    /** Called just before and just after a typed value is set: the editor makes it an undo step of its own. */
    std::function<void()> onBeginEdit, onEndEdit;

    /** The space a knob of diameter d takes: its caption above, its value below. */
    static constexpr int captionHeight = 20, valueHeight = 23;
    static int heightFor (int diameter) noexcept   { return captionHeight + diameter + valueHeight; }

    juce::Slider slider;

private:
    // While the field is open, a press anywhere outside it sets the value typed so far
    struct OutsideClick : juce::MouseListener
    {
        explicit OutsideClick (Knob& k) : knob (k) {}
        void mouseDown (const juce::MouseEvent&) override;
        Knob& knob;
    };

    juce::String shownText() const;
    juce::Rectangle<int> valueArea() const;   // the field the value is shown in
    void setHot (bool);

    juce::String caption;
    const Accent& accent;
    juce::RangedAudioParameter& param;
    std::function<juce::String()> valueText;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
    juce::TextEditor valueEditor;
    OutsideClick outsideClick { *this };
    bool hot = false;   // the pointer is on the value
};

/** A row of segments for a choice or on/off parameter (e.g. Gap | Repeat): white gel, the selected
    segment in the section's colour. */
class SegmentedChoice : public juce::Component,
                        public juce::SettableTooltipClient
{
public:
    SegmentedChoice (juce::RangedAudioParameter& param, juce::StringArray labels, const Accent& accent);

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;

    int getSelected() const noexcept   { return selected; }

private:
    juce::StringArray labels;
    const Accent& accent;
    int selected = 0;
    juce::ParameterAttachment attachment;
};

/** A section's on/off switch: a round glass button with the power symbol, green while the section is on. */
class PowerButton : public juce::Button
{
public:
    PowerButton (juce::AudioProcessorValueTreeState& state, const juce::String& paramID, const juce::String& name);
    void paintButton (juce::Graphics&, bool highlighted, bool down) override;

private:
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> attachment;
};

/** Text with a small triangle: a click opens a menu (e.g. the calibration). */
class MenuLabel : public juce::Component,
                  public juce::SettableTooltipClient
{
public:
    void setText (const juce::String&);
    const juce::String& getText() const noexcept   { return text; }

    std::function<void()> onClick;

    void paint (juce::Graphics&) override;
    void mouseEnter (const juce::MouseEvent&) override   { setHot (true); }
    void mouseExit (const juce::MouseEvent&) override    { setHot (false); }
    void mouseDown (const juce::MouseEvent&) override;

private:
    void setHot (bool);

    juce::String text;
    bool hot = false;
};

/** A round key of white gel with an icon, in the header bar. */
class IconButton : public juce::Button
{
public:
    enum class Icon { Undo, Redo, Previous, Next, Menu };

    IconButton (const juce::String& name, Icon icon);
    void paintButton (juce::Graphics&, bool highlighted, bool down) override;

private:
    Icon icon;
};

/** The preset's name in a sunken field with a small triangle: a click opens the preset menu. While a
    name is typed for saving, the field stays and the editor lies over it. */
class PresetField : public juce::Button
{
public:
    PresetField() : juce::Button ("Presets") {}

    void setEditing (bool shouldBeEditing)   { editing = shouldBeEditing; repaint(); }
    void paintButton (juce::Graphics&, bool highlighted, bool down) override;

private:
    bool editing = false;
};
} // namespace slitage::ui
