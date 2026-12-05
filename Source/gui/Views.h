#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "../dsp/Engine.h"

#include <array>
#include <functional>
#include <vector>

class SlitageAudioProcessor;

namespace slitage::ui
{
/** Moves value towards target with time constant tau (seconds). Every moving part of the displays
    goes through this or through the physics of a VU needle, so nothing jumps, blinks or shakes. */
inline float approach (float value, float target, float dt, float tau) noexcept
{
    return value + (target - value) * (1.0f - std::exp (-dt / juce::jmax (1.0e-4f, tau)));
}

/** Something drawn once into an image at the resolution of the screen and reused every frame: the face
    of a meter, the graticule of the scope. */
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

/** A display set into a section's plate. It paints the plate behind itself, so it can be opaque and the
    window does not repaint behind it every frame. */
class PlateDisplay : public juce::Component,
                     public juce::SettableTooltipClient
{
public:
    PlateDisplay()   { setOpaque (true); }

    /** Paints the plate the display is set into, in the parent's coordinates. */
    std::function<void (juce::Graphics&)> paintPlate;

protected:
    void fillPlate (juce::Graphics&) const;
};

//==============================================================================
/** The tube's VU meter (IEC 60268-17): the level at the grid. 0 VU is a sine whose peaks just reach the
    grid-current point at the tube's nominal bias, where the stage begins to compress.

    The needle is a second-order system (300 ms to 99 %, 1.25 % overshoot) moved at the frame rate by
    the mean rectified signal since the last frame. With stereo it reads the louder channel.

    Drawn as an instrument: an enamel dial behind glass in a frame of the plates' silver, a mirror along
    the scale (the needle is read where it covers its reflection, which takes out the parallax) and a
    needle of blued steel under a silver washer. */
class VuMeterView : public PlateDisplay
{
public:
    explicit VuMeterView (SlitageAudioProcessor&);

    void advance (float dt);
    void paint (juce::Graphics&) override;
    void resized() override   { face.invalidate(); }

    /** The needle's deflection (1 = 0 VU). */
    double getDeflection() const noexcept   { return needle.deflection(); }

    struct Geometry
    {
        juce::Rectangle<float> bezel, face;
        juce::Point<float> pivot;
        float radius = 100.0f, capRadius = 20.0f, faceCorner = 4.0f;

        juce::Point<float> at (float angle, float r) const noexcept
        {
            return { pivot.x + r * std::sin (angle), pivot.y - r * std::cos (angle) };
        }
    };

private:
    Geometry geometry() const;
    void paintFace (juce::Graphics&, const Geometry&) const;

    SlitageAudioProcessor& proc;
    dsp::VuBallistics needle;
    double input = 0.0;
    float sinceAudio = 1.0f, dim = 0.0f;
    float paintedAngle = -10.0f, paintedDim = -1.0f;
    CachedLayer face;
};

//==============================================================================
/** An oscilloscope on the tape: its input and output, lined up in time (the tape's delay taken out), on an
    enamel dial behind glass with a finely printed graticule. The traces are ink: the input pale silver grey,
    the output blue-black.

    - The trace starts at a rising zero crossing of the (lowpassed) input. Of the crossings in the last
      25 ms it takes the one whose waveform is most like the previous picture, at a fraction of a sample,
      so a steady tone stands still.
    - Each column shows the lowest and highest value in its time slice, so fine detail (and what the
      codec removes) shows as thickness instead of being skipped.
    - The picture is smoothed over about 60 ms, like the afterglow of a phosphor screen. The height
      follows the level in 1-2-5 steps (like a volts/div switch): at once when the music gets louder,
      after a while when it gets quieter, and the change itself is smooth. */
class ScopeView : public PlateDisplay
{
public:
    explicit ScopeView (SlitageAudioProcessor&);

    void advance (float dt);
    void paint (juce::Graphics&) override;
    void resized() override   { screen.invalidate(); }

    static constexpr int columns = 240, divisionsX = 10, divisionsY = 8;
    static constexpr double secondsPerDivision = 0.002;

private:
    struct Trace
    {
        std::array<float, columns> lo {}, hi {};
    };

    /** Takes a new picture from the codec; returns its peak, or a negative value if no audio came in. */
    float capture();
    juce::Rectangle<float> screenArea() const;
    void paintScreen (juce::Graphics&) const;

    SlitageAudioProcessor& proc;
    std::vector<float> in, out, lowpassed;
    int window = 960, search = 1200;
    double rate = 0.0;
    int64_t lastWritten = -1;

    static constexpr int signatureLength = 48;
    std::array<float, signatureLength> signature {};
    bool hasSignature = false;

    Trace targetIn, targetOut, shownIn, shownOut;
    bool hasFrame = false;

    float recentPeak = 0.0f, lowerFor = 0.0f, sinceCapture = 0.0f, logPerDivision = -4.0f;
    int step = 4;
    float traceAlpha = 1.0f;
    bool needsPaint = true;
    CachedLayer screen;
};

//==============================================================================
/** A goniometer on the codec: left against right, turned 45 degrees, for its input (pale grey ink) and
    output (deep violet ink), on a round enamel dial in a ring of silver, like a watch: the directions
    engraved in the ring and a graduation every 5 degrees.

    - Mono stands upright (M), a signal in one channel only leans to its side (L, R), the wider the
      stereo the rounder the figure, and the two channels out of phase lie flat (S).
    - Every sample leaves a point that fades over about a fifth of a second, like the phosphor of a
      real one, so the figure moves calmly.
    - The size follows the level smoothly: quickly when the music gets louder, slowly when it gets
      quieter. */
class GoniometerView : public PlateDisplay
{
public:
    explicit GoniometerView (SlitageAudioProcessor&);

    void advance (float dt);
    void paint (juce::Graphics&) override;
    void resized() override   { screen.invalidate(); }

    static constexpr int gridSize = 220;   // cells across the figure

private:
    juce::Rectangle<float> dialArea() const;     // the ring and the dial inside it
    juce::Rectangle<float> screenArea() const;   // the enamel
    juce::Rectangle<float> figureArea() const;   // full scale
    void paintScreen (juce::Graphics&) const;

    /** Adds a point of light at (x, y) in units of the figure's radius. */
    static void splat (std::vector<float>& density, float x, float y, float weight) noexcept;

    SlitageAudioProcessor& proc;
    int64_t readPosition = -1;
    std::vector<float> inL, inR, outL, outR;
    std::vector<float> densityIn, densityOut;
    juce::Image picture;
    float scale = 4.0f, recentPeak = 0.0f, traceAlpha = 1.0f;
    bool needsPaint = true, lowLatencyLabel = false;
    CachedLayer screen;
};

//==============================================================================
/** The order of the three sections as a signal flow: IN, three boxes, OUT. Clicking a box chooses which
    section goes there; it swaps places with the section that was there. */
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

    /** The order after choosing a section for a box: the section that was in that box takes the
        chosen one's old place. */
    static int orderWith (int chain, int slot, dsp::Section) noexcept;

private:
    std::array<juce::Rectangle<float>, 3> slotAreas() const;
    int slotAt (juce::Point<float>) const;
    void choose (int slot, dsp::Section);

    SlitageAudioProcessor& proc;
    juce::ParameterAttachment attachment;
    int chain = 0, hovered = -1, menuSlot = -1;
    std::array<bool, 3> on { { true, true, true } };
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
