#pragma once

#include "Emphasis.h"
#include "Metering.h"
#include "PowerTube.h"
#include "TapeModel.h"
#include "TubeModel.h"

#include <juce_dsp/juce_dsp.h>

#include <memory>

namespace slitage::dsp
{
/** What the tube and the tape section share: the stage runs oversampled (4x at 44.1/48 kHz, 2x at
    88.2/96 kHz, none above) between linear-phase half-band filters with an integer latency, and the
    input is kept, delayed by exactly the section's latency.

    - The section's latency does not change when it is switched on or off. It changes only with the
      latency mode (the tape's wow/flutter delay), which the engine switches while it is muted.
    - Switching the section on or off fades it over 10 ms. A structural change (tube type, tape speed)
      fades it out, changes, and fades it back in, like a relay with a soft mute.
    - When the section is off, the output is the delayed input (bit-exact), so the oversampling
      filters leave no trace either.
    - The emphasis sits around the stage at the base rate: pre-emphasis before the oversampling, the
      exact de-emphasis after it, matched to the latency in between (see Emphasis).

    Each section has its own oversampling, so the two can sit anywhere in the chain, also with the
    codec between them. */
class OversampledSection
{
public:
    /** Constant latency in base-rate samples: the oversampling filters plus the stage's own delay. */
    int getLatencySamples() const noexcept       { return latency; }
    int getOversamplingFactor() const noexcept   { return factor; }

    /** The emphasis around the stage (the same for the tube and the tape). */
    void setEmphasis (const EmphasisSettings& s) noexcept   { emphasis.setSettings (s); }
    bool isEmphasisActive() const noexcept                  { return emphasis.isActive(); }

protected:
    /** Returns the oversampled rate. */
    double prepareOversampling (double sampleRate, int maxBlockSize, int numChannels);

    /** Call after prepareOversampling(), with the stage's own delay in base-rate samples: the longest
        it can be, and what it is now. */
    void prepareAlignment (int maxStageDelaySamples, int stageDelaySamples);

    /** A new stage delay (at most the one prepared for). Clears the aligned input. */
    void setStageDelay (int stageDelaySamples) noexcept;

    void resetOversampling (bool audible) noexcept;

    /** Follows the section's wet ramp: the oversampled path is heard while the stage is, or is becoming, audible. */
    void updateActive (const Ramp& wet) noexcept;

    /** Copies the dry input, applies the pre-emphasis, shows the result to atStageInput (data,
        numChannels, numSamples), runs stage (os, numChannels, numOsSamples) on the oversampled signal,
        applies the de-emphasis and blends the result with the aligned input. */
    template <typename StageFn, typename InputFn>
    void processOversampled (float* const* data, int numChannels, int numSamples, StageFn&& stage, InputFn&& atStageInput) noexcept
    {
        for (int c = 0; c < numChannels; ++c)
            std::copy (data[c], data[c] + numSamples, scratch[(size_t) c].begin());

        emphasis.pre (data, numChannels, numSamples);
        atStageInput (static_cast<const float* const*> (data), numChannels, numSamples);

        juce::dsp::AudioBlock<float> block (data, (size_t) numChannels, (size_t) numSamples);
        auto up = oversampling->processSamplesUp (block);
        float* os[2] = { up.getChannelPointer (0), up.getChannelPointer (numChannels > 1 ? 1 : 0) };
        stage (os, numChannels, (int) up.getNumSamples());
        oversampling->processSamplesDown (block);
        emphasis.de (data, numChannels, numSamples);

        // The input delayed by the latency (none at 176.4/192 kHz without a stage delay: the input itself)
        const int L = ringLength;

        for (int i = 0; i < numSamples; ++i)
        {
            const double a = active.next();

            for (int c = 0; c < numChannels; ++c)
            {
                const float in = scratch[(size_t) c][(size_t) i];
                float delayed = in;

                if (latency > 0)
                {
                    auto& ring = dryDelay[(size_t) c];
                    delayed = ring[(size_t) dryWrite];
                    ring[(size_t) dryWrite] = in;
                }

                if (a < 1.0)
                    data[c][i] = (float) (delayed + a * ((double) data[c][i] - delayed));
            }

            if (++dryWrite >= L)
                dryWrite = 0;
        }
    }

    std::unique_ptr<juce::dsp::Oversampling<float>> oversampling;
    Emphasis emphasis;
    double fs = 48000.0, osRate = 192000.0;
    int factor = 4, latency = 0, osLatency = 0, maxBlock = 512, numCh = 2, fadeSamples = 480;
    Ramp active;
    std::vector<float> wetRamp;
    std::array<std::vector<float>, 2> dryDelay, scratch;
    int dryWrite = 0, ringLength = 1;
};

//==============================================================================
/** The tube as a section of the chain: a triode stage or a push-pull pair of output tubes, by the tube
    type. Its VU meter reads the drive at the grid.

    The output tubes take PowerStage::delaySamples at the oversampled rate (their own oversampling);
    the triodes, and the input while the tube is skipped, pass a delay line just as long, so the
    latency does not depend on the tube type. The same line keeps the input for the output tubes'
    wet/dry fade, so nothing jumps when the stage starts or stops. */
class TubeSection : public OversampledSection
{
public:
    void prepare (double sampleRate, int maxBlockSize, int numChannels);
    void reset();

    void setSettings (bool on, const TubeSettings&) noexcept;
    void process (float* const* data, int numChannels, int numSamples) noexcept;

    /** The settings the stage runs with (the type changes only while the section is silent). */
    const TubeSettings& getApplied() const noexcept   { return applied; }

    TubeStage stage;    // the preamp triodes
    PowerStage power;   // the output tubes

    /** Grid level: 0 VU = a sine whose peaks just reach the grid-current point at the nominal bias. */
    VuTap vu;

private:
    void updateTargets() noexcept;
    void applySettings() noexcept;

    bool wantedOn = true;
    TubeSettings wanted, applied;
    Ramp wet;
    bool running = false;
    std::array<std::vector<float>, 2> align, powerOut;   // the delay line (oversampled rate), the output tubes' output
    int alignPos = 0;
};

//==============================================================================
/** The tape machine as a section of the chain. */
class TapeSection : public OversampledSection
{
public:
    void prepare (double sampleRate, int maxBlockSize, int numChannels);
    void reset();

    void setSettings (bool on, const TapeSettings&) noexcept;
    void process (float* const* data, int numChannels, int numSamples) noexcept;

    /** Low latency: a short wow/flutter delay (see TapeStage::setLowLatency). Can be called before
        prepare(); after it, the delays are cleared, so the caller mutes first. */
    void setLowLatency (bool) noexcept;

    /** The section's latency in either mode (valid after prepare()). */
    int getLatencySamplesFor (bool low) const noexcept   { return osLatency + stage.getDelaySamplesFor (low) / factor; }

    const TapeSettings& getApplied() const noexcept   { return applied; }

    TapeStage stage;

private:
    void updateTargets() noexcept;

    bool lowLatency = false;
    bool wantedOn = true;
    TapeSettings wanted, applied;
    Ramp wet;
};
} // namespace slitage::dsp
