#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace slitage::ui
{
/** Glossy, airy and bright: a sky with soft clouds behind panes of frosted glass, buttons and bands of
    coloured gel with a horizon of light across their middle, and round knobs of clear glass. Each
    section has its colour: the cassette orange, the codec blue, the global controls teal. Nothing
    blinks or shakes; everything that moves is smoothed. */
namespace Palette
{
    inline const juce::Colour ink      { 0xff0e436b };   // text and values
    inline const juce::Colour ink2     { 0xff2b6792 };   // captions
    inline const juce::Colour ink3     { 0xff6c99bb };   // scales and quiet labels
    inline const juce::Colour inkOff   { 0xffa3bfd3 };   // controls that are disabled
    inline const juce::Colour hairline { 0x4d0055a0 };   // outlines of gel and fields
    inline const juce::Colour good     { 0xff4cc23a };   // quality bars
    inline const juce::Colour goodText { 0xff2f8f22 };
    inline const juce::Colour amber    { 0xffff9a2e };   // peak markers, a few lost packets
    inline const juce::Colour warn     { 0xffe5401f };   // clipping, many lost packets
}

/** Gel: a gradient with four stops down a button, band or pill (at 0, 46, 54 and 100 % of its height):
    the light's horizon runs across the middle. */
struct Gel
{
    juce::Colour top, upper, lower, bottom;

    juce::ColourGradient gradient (juce::Rectangle<float> area) const;
};

/** A section's colours. */
struct Accent
{
    juce::Colour light, deep;   // a knob's arc runs from light to deep; its dot is deep
    Gel band;                   // the band with the section's name, the pills of the signal chain
    Gel selected;               // a selected segment, a switched-on toggle
    juce::Colour shadow;        // the coloured shadow under the band and the pills
    juce::Colour textShadow;    // under white text on the gel
};

namespace Accents
{
    inline const Accent cassette { juce::Colour (0xffffc46e), juce::Colour (0xfff2870c),
                                   { juce::Colour (0xffffe2ab), juce::Colour (0xffffb650), juce::Colour (0xfff6900c), juce::Colour (0xffffa92f) },
                                   { juce::Colour (0xffffd896), juce::Colour (0xffffae42), juce::Colour (0xfff18a09), juce::Colour (0xffffa22a) },
                                   juce::Colour (0x59cd6900), juce::Colour (0x66823700) };
    inline const Accent codec { juce::Colour (0xff79d8ff), juce::Colour (0xff0b86d4),
                                { juce::Colour (0xffb2eaff), juce::Colour (0xff4fc2f6), juce::Colour (0xff0f9be4), juce::Colour (0xff26adee) },
                                { juce::Colour (0xffa9e7ff), juce::Colour (0xff3cb8f3), juce::Colour (0xff0b93df), juce::Colour (0xff22a8ec) },
                                juce::Colour (0x59006ebe), juce::Colour (0x66003c78) };
    inline const Accent global { juce::Colour (0xff7fe3c6), juce::Colour (0xff14a07c),
                                 { juce::Colour (0xffb4f5e3), juce::Colour (0xff4fd9b2), juce::Colour (0xff13a780), juce::Colour (0xff2fc297) },
                                 { juce::Colour (0xffa8f2dc), juce::Colour (0xff3fd0a6), juce::Colour (0xff12a87f), juce::Colour (0xff2dbf95) },
                                 juce::Colour (0x5900966e), juce::Colour (0x6600503c) };
    /** The header's selected keys (the active A/B slot). */
    inline const Accent header { juce::Colour (0xff79d8ff), juce::Colour (0xff0c56a4),
                                 { juce::Colour (0xff63b2ec), juce::Colour (0xff1f72c2), juce::Colour (0xff0c56a4), juce::Colour (0xff1b67b6) },
                                 { juce::Colour (0xff63b2ec), juce::Colour (0xff1f72c2), juce::Colour (0xff0c56a4), juce::Colour (0xff1b67b6) },
                                 juce::Colour (0x59004a96), juce::Colour (0x661e1e50) };
    /** Bypass while it is on. */
    inline const Accent bypass { juce::Colour (0xffffb09a), juce::Colour (0xffd9381a),
                                 { juce::Colour (0xffffc7b6), juce::Colour (0xffff7d5e), juce::Colour (0xffe0421f), juce::Colour (0xfff2603e) },
                                 { juce::Colour (0xffffc7b6), juce::Colour (0xffff7d5e), juce::Colour (0xffe0421f), juce::Colour (0xfff2603e) },
                                 juce::Colour (0x59b42800), juce::Colour (0x66641400) };

    /** The Update button in the header: green gel, like everything that is on. */
    inline const Accent update { juce::Colour (0xffa6ec8a), juce::Colour (0xff2f9619),
                                 { juce::Colour (0xffc8f6b0), juce::Colour (0xff76d652), juce::Colour (0xff35a01e), juce::Colour (0xff4fb636) },
                                 { juce::Colour (0xffbdf3a2), juce::Colour (0xff6ccf47), juce::Colour (0xff2f9619), juce::Colour (0xff47ad2e) },
                                 juce::Colour (0x59207a10), juce::Colour (0x66124a00) };

    /** The accent whose deep colour this is (the header's otherwise): toggles carry it as their
        TextButton::buttonOnColourId. */
    const Accent& byDeepColour (juce::Colour) noexcept;
}

namespace Gels
{
    inline const Gel header  { juce::Colour (0xff9ee2ff), juce::Colour (0xff4dbaf1), juce::Colour (0xff1a95dd), juce::Colour (0xff2aa6e8) };
    inline const Gel key     { juce::Colour (0xffffffff), juce::Colour (0xffedf8ff), juce::Colour (0xffd2ecfb), juce::Colour (0xffe8f6fe) };   // header keys
    inline const Gel segment { juce::Colour (0xffffffff), juce::Colour (0xfff1f9ff), juce::Colour (0xffe1f0fa), juce::Colour (0xffeef7fd) };   // in the panels
    inline const Gel off     { juce::Colour (0xffeef2f5), juce::Colour (0xffc9d3da), juce::Colour (0xffaab6bf), juce::Colour (0xffbcc6ce) };   // a section switched off
}

/** Text with characters beyond ASCII (·, ×, µ ...) written directly in the source (UTF-8). */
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

/** The right edge of the ink drawWordmark() would draw, without drawing it. */
float wordmarkRight (const juce::String& text, juce::Rectangle<float> area, float inkHeight);

//==============================================================================
// The surfaces

/** The sky behind everything: a gradient from deep blue to almost white, the glow of a sun in the upper
    left, soft clouds and a green and teal swoosh of light near the bottom. */
void drawSky (juce::Graphics&, juce::Rectangle<float> area);

/** The bar along the top of the window. */
void drawHeaderBar (juce::Graphics&, juce::Rectangle<float> area);

/** A pane of frosted glass with a soft shadow. */
void drawGlassPanel (juce::Graphics&, juce::Rectangle<float> area, float corner = 16.0f);

/** A section's band (its colour, or grey when the section is off). */
void drawBand (juce::Graphics&, juce::Rectangle<float> area, const Accent&, bool on);

/** A pill or button of gel. outline: the hairline around it (in the panels), shadow: how dark the shadow
    under it is. */
void drawGel (juce::Graphics&, juce::Rectangle<float> area, const Gel&, float corner, bool outline, float shadow,
              bool highlighted = false, bool down = false);

/** The recessed well a display sits in, and the shine that lies over its contents. */
void drawWell (juce::Graphics&, juce::Rectangle<float> area, float corner = 13.0f);
void drawWellShine (juce::Graphics&, juce::Rectangle<float> area, float corner = 13.0f);

/** A sunken white field: a knob's value, the preset name, the track of a level meter. */
void drawField (juce::Graphics&, juce::Rectangle<float> area, float corner, bool highlighted = false);

/** An engraved line between groups in a panel. */
void drawDivider (juce::Graphics&, float x, float top, float bottom);

/** White text on gel, with a soft shadow under it. */
void drawTextOnGel (juce::Graphics&, const juce::String&, juce::Rectangle<float> area, juce::Justification, juce::Colour shadow,
                    float alpha = 1.0f);

/** A knob of clear glass on a coloured arc. value 0..1; bipolar: the arc starts at the top. */
void drawGlassKnob (juce::Graphics&, juce::Rectangle<float> area, float value, const Accent&, bool bipolar, bool hover);

// Icons, drawn in a colour into the given area (kept in proportion)
void drawCassetteIcon (juce::Graphics&, juce::Rectangle<float> area, juce::Colour);
void drawCodecIcon (juce::Graphics&, juce::Rectangle<float> area, juce::Colour);
void drawSwapIcon (juce::Graphics&, juce::Rectangle<float> area, juce::Colour);
void drawChevronDown (juce::Graphics&, juce::Rectangle<float> area, juce::Colour);

//==============================================================================
class SlitageLookAndFeel : public juce::LookAndFeel_V4
{
public:
    SlitageLookAndFeel();

    void drawRotarySlider (juce::Graphics&, int x, int y, int width, int height, float sliderPos,
                           float rotaryStartAngle, float rotaryEndAngle, juce::Slider&) override;

    /** Toggles show their accent (TextButton::buttonOnColourId, one of the accents' deep colours) while on.
        A button with the property "header" is a key in the header bar. */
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
