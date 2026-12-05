#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "../dsp/Engine.h"

#include <array>
#include <functional>

class SlitageAudioProcessor;

namespace slitage::ui
{
/** Moves value towards target with time constant tau (seconds). Every moving part of the displays
    goes through this or through the ballistics of a meter, so nothing jumps, blinks or shakes. */
inline float approach (float value, float target, float dt, float tau) noexcept
{
    return value + (target - value) * (1.0f - std::exp (-dt / juce::jmax (1.0e-4f, tau)));
}

/** Something drawn once into an image at the resolution of the screen and reused every frame. */
class CachedLayer
{
public:
    /** scaleStep 0: drawn at exactly the screen's resolution. Above 0: at that resolution rounded up to a
        multiple of scaleStep, so a large layer is not drawn again at every step while the window is resized. */
    explicit CachedLayer (float scaleStep = 0.0f) noexcept : step (scaleStep) {}

    void draw (juce::Graphics&, int width, int height, const std::function<void (juce::Graphics&)>& paintLayer);
    void invalidate() noexcept   { image = {}; }

private:
    juce::Image image;
    float step = 0.0f;
};

//==============================================================================
/** The cassette's display: a compact cassette whose hubs turn while audio plays, the record level of
    each channel, and the tape's and the deck's data.

    - The hubs turn at the speed the tape runs over the head, 4.76 cm/s: the fuller pack slower than
      the emptier one (constant angular speeds, about 2.2 and 3.3 rad/s at the packs drawn). They start
      and stop over a fraction of a second, like a capstan motor, and stand still when no audio comes in.
    - The label names the tape (its type, position and replay equalisation) and the pack is the colour
      of its coating.
    - The record level is the signal going to the tape, 0 dB = the reference level (200 nWb/m at the
      calibration), averaged as a VU meter averages it (99 % of a step in 300 ms, without overshoot), and
      a peak marker that holds for a second. A mark
      on the scale shows the tape's MOL, where the 3rd harmonic of 400 Hz reaches 3 %. */
class CassetteView : public juce::Component,
                     public juce::TooltipClient
{
public:
    explicit CassetteView (SlitageAudioProcessor&);

    void advance (float dt);
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    juce::String getTooltip() override;

    /** How fast the hubs turn, as a share of the play speed (1 = playing). */
    float getSpeed() const noexcept                 { return speed; }

    /** The record level shown, dB re the reference level. */
    float getLevelDb (int channel) const noexcept   { return levelDb[(size_t) juce::jlimit (0, 1, channel)]; }

    // Where things are, in the view's coordinates
    static constexpr float cassetteX = 22.0f, cassetteY = 6.0f, cassetteW = 296.0f, cassetteH = 188.0f;
    static constexpr float meterX = 330.0f, meterY = 20.0f, meterW = 190.0f, meterMinDb = -20.0f, meterMaxDb = 8.0f;

private:
    void paintCassetteUnder (juce::Graphics&) const;   // the shell, the packs, the tape, the label
    void paintCassetteOver (juce::Graphics&) const;    // the gloss and the frame over the hubs
    void paintHub (juce::Graphics&, juce::Point<float> centre, float angle) const;
    float meterX0() const noexcept   { return meterX + 16.0f; }
    float dbToX (float db) const noexcept;

    SlitageAudioProcessor& proc;
    CachedLayer under, over;
    int shownType = -1, shownDeck = -1;
    bool shownOn = true;

    float speed = 0.0f, sinceAudio = 10.0f;
    float angleLeft = 0.0f, angleRight = 0.0f;
    int64_t lastSamples = -1;

    std::array<float, 2> levelLin {};
    std::array<float, 2> levelDb { { -60.0f, -60.0f } }, peakDb { { -60.0f, -60.0f } }, holdTime {};
    juce::Point<float> mouse;
};

//==============================================================================
/** The codec's display: the spectrum of each frame on a logarithmic axis, 25 Hz - 20 kHz.

    - Outlined white bars: the signal as it comes in. Blue bars: what the decoder gets back (the
      quantised coefficients). A white bar with no blue in it is a band the codec left out.
    - Above the codec's lowpass the band is hatched: nothing of it is sent.
    - The bars rise in about 60 ms and fall in about 300 ms, so the picture moves calmly.
    - The bit rate, the stereo coding and the block length are written above; the quality bars show
      the share of lost packets set, so they never flicker. */
class SpectrumView : public juce::Component,
                     public juce::TooltipClient
{
public:
    explicit SpectrumView (SlitageAudioProcessor&);

    void advance (float dt);
    void paint (juce::Graphics&) override;
    void resized() override   { grid.invalidate(); }
    juce::String getTooltip() override;

    static constexpr int numBars = 46;
    static constexpr float minHz = 25.0f, maxHz = 20000.0f, floorDb = -72.0f, topDb = -6.0f;

    /** The level a bar shows, dB re a full-scale sine: what came in, or what the decoder got back. */
    float getShownDb (int bar, bool decoded) const noexcept
    {
        return (decoded ? shownOut : shownIn)[(size_t) juce::jlimit (0, numBars - 1, bar)];
    }

    /** The lower edge of a bar in Hz (bar numBars: the top of the axis). */
    static float barEdgeHz (int bar) noexcept;

private:
    juce::Rectangle<float> plotArea() const noexcept;
    float hzToX (float hz) const noexcept;
    float dbToY (float db) const noexcept;
    void paintGrid (juce::Graphics&) const;

    SlitageAudioProcessor& proc;
    std::array<float, numBars> targetIn {}, targetOut {}, shownIn {}, shownOut {};
    float bandwidthX = -1.0f, sinceFrame = 10.0f;
    float bandwidthHz = 17000.0f;
    juce::String rateText, detailText, stateText;
    int qualityBars = 5;
    float lossPercent = 0.0f;
    bool running = false;
    CachedLayer grid;
};

//==============================================================================
/** The order of the two sections as a signal flow: In, two pills, Out, and a button that swaps them.
    A click on a pill swaps them too. When the order changes, the pills glide to their new places. */
class ChainView : public juce::Component,
                  public juce::SettableTooltipClient
{
public:
    explicit ChainView (SlitageAudioProcessor&);

    void advance (float dt);
    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;

    /** The order shown (an index into dsp::chainOrders). */
    int getChain() const noexcept   { return chain; }

    /** The other order. */
    static int swapped (int chain) noexcept   { return chain == 0 ? 1 : 0; }

    /** Swaps the order, as the button does. */
    void swap();

    juce::Rectangle<float> swapButtonArea() const noexcept;

private:
    float pillWidth (dsp::Section) const;
    std::array<float, 2> targetX() const;   // the pills' left edges, by section

    SlitageAudioProcessor& proc;
    juce::ParameterAttachment attachment;
    int chain = 0;
    int hovered = -1;   // 0, 1: a pill (by section), 2: the button
    std::array<bool, 2> on { { true, true } };
    std::array<float, 2> x { { -1.0f, -1.0f } };
};

//==============================================================================
/** Input and output level: RMS bar and peak marker on a dBFS scale, with calm ballistics. */
class LevelMeters : public juce::Component
{
public:
    explicit LevelMeters (SlitageAudioProcessor&);

    void advance (float dt);
    void paint (juce::Graphics&) override;

private:
    struct Meter
    {
        float rmsDb = -90.0f, peakDb = -90.0f, holdDb = -90.0f, holdTime = 0.0f;
        float maxDb = -90.0f, maxTime = 0.0f, clipTime = 0.0f;
        juce::String text { "-inf" };
    };

    SlitageAudioProcessor& proc;
    std::array<Meter, 2> meters;
    float textTimer = 0.0f;
};
} // namespace slitage::ui
