#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <vector>

namespace slitage::ui
{
/** Rotary knob with a caption above and the current value below. A click on the value opens a field for an
    exact value: Enter or a click elsewhere sets what was typed, Escape leaves the value as it was. */
class Knob : public juce::Component,
             public juce::TooltipClient
{
public:
    Knob (juce::AudioProcessorValueTreeState& state, const juce::String& paramID, const juce::String& caption,
          juce::Colour accent, bool bipolar = false);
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

    juce::Slider slider;

private:
    // While the field is open, a press anywhere outside it sets the value typed so far
    struct OutsideClick : juce::MouseListener
    {
        explicit OutsideClick (Knob& k) : knob (k) {}
        void mouseDown (const juce::MouseEvent&) override;
        Knob& knob;
    };

    juce::Rectangle<int> valueArea() const   { return getLocalBounds().withTop (getHeight() - 18); }
    juce::Rectangle<int> fieldArea() const   { return valueArea().withSizeKeepingCentre (juce::jmin (getWidth() - 4, 84), 18); }
    void setHot (bool);

    juce::String caption;
    juce::Colour accent;
    juce::RangedAudioParameter& param;
    std::function<juce::String()> valueText;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
    juce::TextEditor valueEditor;
    OutsideClick outsideClick { *this };
    bool hot = false;   // the pointer is on the value
};

/** Segmented switch for a choice or on/off parameter (e.g. GAP | REPEAT). */
class SegmentedChoice : public juce::Component,
                        public juce::SettableTooltipClient
{
public:
    SegmentedChoice (juce::RangedAudioParameter& param, juce::StringArray labels, juce::Colour accent);

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;

    int getSelected() const noexcept   { return selected; }

private:
    juce::StringArray labels;
    juce::Colour accent;
    int selected = 0;
    juce::ParameterAttachment attachment;
};

/** A segmented switch whose segments stand in labelled groups, such as the tape speeds: cassette, and the
    speeds of reel-to-reel machines. The parameter's choices run through the groups in order. */
class GroupedChoice : public juce::Component,
                      public juce::SettableTooltipClient
{
public:
    struct Group
    {
        juce::String caption;
        juce::StringArray labels;
        float weight = 1.0f;   // its share of the width
    };

    GroupedChoice (juce::RangedAudioParameter& param, std::vector<Group> groups, juce::Colour accent);

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;

    int getSelected() const noexcept   { return selected; }

    static constexpr float captionHeight = 14.0f, gap = 12.0f;

private:
    std::vector<juce::Rectangle<float>> slotAreas() const;

    std::vector<Group> groups;
    juce::Colour accent;
    int selected = 0;
    juce::ParameterAttachment attachment;
};

/** Round on/off switch with a power symbol, drawn on a section's coloured band: white when on, black when off. */
class PowerButton : public juce::Button
{
public:
    PowerButton (juce::AudioProcessorValueTreeState& state, const juce::String& paramID, const juce::String& name, juce::Colour accent);
    void paintButton (juce::Graphics&, bool highlighted, bool down) override;

private:
    juce::Colour accent;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> attachment;
};

/** Text engraved in the plate with a small chevron: a click opens a menu (e.g. the calibration). */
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

/** Small button that draws a vector icon. */
class IconButton : public juce::Button
{
public:
    enum class Icon { Undo, Redo, Previous, Next, Menu };

    IconButton (const juce::String& name, Icon icon);
    void paintButton (juce::Graphics&, bool highlighted, bool down) override;

private:
    Icon icon;
};
} // namespace slitage::ui
