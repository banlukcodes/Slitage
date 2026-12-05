#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace slitage::ui
{
/** Unpolished silver: plates of polished, cool grey metal clouded by tarnish, lying on crumpled foil,
    with knobs of the same silver. Each section has a colour taken from the colours silver itself takes
    on as it tarnishes (a thin film of silver sulfide shows interference colours as it grows: gold,
    copper, violet, blue). Nothing blinks or shakes; everything that moves is smoothed. */
namespace Palette
{
    // Surfaces
    inline const juce::Colour background  { 0xffc3c7cb };   // the foil behind the plates, on average
    inline const juce::Colour panel       { 0xffdcdfe1 };   // the silver of the plates, on average
    inline const juce::Colour raised      { 0xffeef0f1 };   // buttons and switches
    inline const juce::Colour grid        { 0xffc8ccd0 };   // separators and tracks
    inline const juce::Colour outline     { 0xff979ca1 };
    inline const juce::Colour text        { 0xff222428 };
    inline const juce::Colour textDim     { 0xff40444a };
    inline const juce::Colour textFaint   { 0xff878c92 };
    inline const juce::Colour off         { 0xff9a9fa4 };   // a section that is switched off

    // Sections: tarnish colours
    inline const juce::Colour tube   { 0xffa27a3b };   // gold, the first tarnish
    inline const juce::Colour tape   { 0xff4a6d84 };   // blue
    inline const juce::Colour codec  { 0xff725889 };   // violet
    inline const juce::Colour global { 0xff8f5643 };   // copper: input, output, mix
    inline const juce::Colour warn   { 0xffae3b2d };   // bypass, clipping

    // Instruments
    inline const juce::Colour meterInk   { 0xff222428 };   // printed on the enamel dials
    inline const juce::Colour meterRed   { 0xffb2352b };
    inline const juce::Colour metalLight { 0xfff4f5f6 };
    inline const juce::Colour metalDark  { 0xff383b40 };
}

/** Text with characters beyond ASCII (·, ×, μ ...) written directly in the source (UTF-8). */
inline juce::String utf8 (const char* text)   { return juce::String::fromUTF8 (text); }

juce::Font makeFont (float height, bool bold = false);
juce::Font makeFont (float height, const char* style);   // "Regular", "Medium", "Demi Bold", "Bold", "Heavy"

/** The cat silhouette from Lindra (eyes cut out), drawn with its top-left corner at area's origin and
    scaled to area's height. catLogoWidth() gives the width that goes with a height. */
void drawCatLogo (juce::Graphics&, juce::Rectangle<float> area);
float catLogoWidth (float height);

/** The "Slitage" wordmark in Lindra's lettering (Mukta Mahee ExtraBold, drawn as a path with a thin stroke
    for weight). Left-aligned; the letters from baseline to ascender are inkHeight tall and centred in area.
    Returns the right edge of the ink. */
float drawWordmark (juce::Graphics&, const juce::String& text, juce::Rectangle<float> area, float inkHeight);

/** Tarnished metal in a colour: lighter at the top, deeper at the bottom. */
juce::ColourGradient metalGradient (juce::Colour tint, juce::Rectangle<float> area);

/** A thin highlight along the top edge of a rounded shape, where light catches the metal. */
void drawSheen (juce::Graphics&, juce::Rectangle<float> area, float cornerSize, float strength = 0.35f);

/** A knob of polished silver with patches of tarnish (seed: which patches, so each knob has its own). */
void drawSilverKnob (juce::Graphics&, juce::Rectangle<float> area, bool enabled, uint32_t seed = 0);

/** A key or switch of satin silver that is not switched on. */
void drawRaisedButton (juce::Graphics&, juce::Rectangle<float> area, float cornerSize, bool highlighted, bool down);

class SlitageLookAndFeel : public juce::LookAndFeel_V4
{
public:
    SlitageLookAndFeel();

    void drawRotarySlider (juce::Graphics&, int x, int y, int width, int height, float sliderPos,
                           float rotaryStartAngle, float rotaryEndAngle, juce::Slider&) override;

    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour& backgroundColour,
                               bool shouldDrawButtonAsHighlighted, bool shouldDrawButtonAsDown) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool shouldDrawButtonAsHighlighted, bool shouldDrawButtonAsDown) override;
    juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override;

    juce::Font getPopupMenuFont() override;
    void drawPopupMenuBackground (juce::Graphics&, int width, int height) override;

    void drawTooltip (juce::Graphics&, const juce::String& text, int width, int height) override;
    juce::Rectangle<int> getTooltipBounds (const juce::String& tipText, juce::Point<int> screenPos,
                                           juce::Rectangle<int> parentArea) override;
};
} // namespace slitage::ui
