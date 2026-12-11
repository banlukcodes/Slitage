// Plug-in level tests: the processor as a host sees it (latency, bypass, mix, level matching,
// layouts, sample rates, state, presets, undo, automation) plus screenshots of the editor.
//
//   SlitagePluginTests [outputDir]

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "PluginEditor.h"
#include "PluginProcessor.h"

#include <cmath>
#include <cstdio>
#include <functional>
#include <limits>

namespace
{
int failures = 0;

void check (bool ok, const juce::String& what)
{
    std::printf ("  [%s] %s\n", ok ? "PASS" : "FAIL", what.toRawUTF8());

    if (! ok)
        ++failures;
}

void setParam (SlitageAudioProcessor& p, const juce::String& id, float realValue)
{
    auto* param = p.apvts.getParameter (id);
    param->setValueNotifyingHost (param->convertTo0to1 (realValue));
}

float getParam (SlitageAudioProcessor& p, const juce::String& id)
{
    auto* param = p.apvts.getParameter (id);
    return param->convertFrom0to1 (param->getValue());
}

/** Something that behaves like music: pink noise, a harmonic tone with a slow melody and a kick
    drum every half second, at roughly -18 dBFS RMS. */
struct TestSignal
{
    explicit TestSignal (double sampleRate) : fs (sampleRate) {}

    float next (int channel)
    {
        auto& s = state[(size_t) channel];
        const double w = rng.nextFloat() * 2.0 - 1.0;
        s[0] = 0.99765 * s[0] + w * 0.0990460;
        s[1] = 0.96300 * s[1] + w * 0.2965164;
        s[2] = 0.57000 * s[2] + w * 1.0526913;
        const double pink = (s[0] + s[1] + s[2] + w * 0.1848) * 0.05;

        if (channel == 0)
        {
            ++n;
            const double t = (double) n / fs;
            const double note = 220.0 * std::pow (2.0, std::floor (std::fmod (t * 2.0, 4.0)) * 2.0 / 12.0);
            tonePhase += note / fs;
            const double beat = std::fmod (t, 0.5);
            kickPhase += (50.0 + 120.0 * std::exp (-beat * 40.0)) / fs;
            kick = std::sin (2.0 * juce::MathConstants<double>::pi * kickPhase) * std::exp (-beat * 9.0);
        }

        double tone = 0.0;

        for (int h = 1; h < 16; ++h)
            tone += std::sin (2.0 * juce::MathConstants<double>::pi * h * tonePhase + channel * 0.3 * h) / (h * h * 0.6 + 1.0);

        return (float) (pink * 0.35 + tone * 0.06 + kick * 0.25);
    }

    double fs;
    juce::Random rng { 42 };
    std::array<std::array<double, 3>, 2> state {};
    double tonePhase = 0.0, kickPhase = 0.0, kick = 0.0;
    int64_t n = 0;
};

void processSeconds (SlitageAudioProcessor& p, TestSignal& sig, double seconds, int block, int numChannels,
                     std::function<void (const juce::AudioBuffer<float>&)> onBlock = {})
{
    juce::AudioBuffer<float> buffer (numChannels, block);
    juce::MidiBuffer midi;
    const int total = (int) (seconds * sig.fs);

    for (int pos = 0; pos < total; pos += block)
    {
        for (int i = 0; i < block; ++i)
            for (int c = 0; c < numChannels; ++c)
                buffer.setSample (c, i, sig.next (c));

        p.processBlock (buffer, midi);

        if (onBlock)
            onBlock (buffer);
    }
}

bool allFinite (const juce::AudioBuffer<float>& b)
{
    for (int c = 0; c < b.getNumChannels(); ++c)
        for (int i = 0; i < b.getNumSamples(); ++i)
            if (! std::isfinite (b.getSample (c, i)))
                return false;

    return true;
}

/** Runs an impulse through the processor and returns the output of channel 0. */
std::vector<float> impulseResponse (SlitageAudioProcessor& p, int length)
{
    juce::AudioBuffer<float> buffer (p.getTotalNumInputChannels(), length);
    buffer.clear();

    for (int c = 0; c < buffer.getNumChannels(); ++c)
        buffer.setSample (c, 100, 1.0f);

    juce::MidiBuffer midi;
    p.processBlock (buffer, midi);
    return std::vector<float> (buffer.getReadPointer (0), buffer.getReadPointer (0) + length);
}

/** RMS level (dBFS) of a sine through the processor, measured after it has settled. */
double sineLevelDb (SlitageAudioProcessor& p, double fs, double freq, double inputRmsDb, double seconds = 2.0, int delay = 0)
{
    const int block = 512;
    juce::AudioBuffer<float> buffer (2, block);
    juce::MidiBuffer midi;
    const double amp = std::pow (10.0, inputRmsDb / 20.0) * std::sqrt (2.0);
    const int total = (int) (seconds * fs), skip = total / 2;
    double sum = 0.0;
    int count = 0;

    for (int pos = 0; pos < total; pos += block)
    {
        for (int i = 0; i < block; ++i)
        {
            const int t = pos + i - delay;
            const float x = t < 0 ? 0.0f : (float) (amp * std::sin (2.0 * juce::MathConstants<double>::pi * freq * t / fs));
            buffer.setSample (0, i, x);
            buffer.setSample (1, i, x);
        }

        p.processBlock (buffer, midi);

        if (pos >= skip)
            for (int i = 0; i < block; ++i)
            {
                const double y = buffer.getSample (0, i);
                sum += y * y;
                ++count;
            }
    }

    return 10.0 * std::log10 (sum / juce::jmax (1, count) + 1.0e-30);
}

/** Output level minus input level (dB RMS, both channels) of the music-like test signal, after the first second. */
double musicLevelChangeDb (SlitageAudioProcessor& p, double fs, double seconds = 3.0)
{
    TestSignal sig (fs);
    const int block = 512;
    juce::AudioBuffer<float> buffer (2, block);
    juce::MidiBuffer midi;
    const int total = (int) (seconds * fs), skip = (int) fs;
    double sumIn = 0.0, sumOut = 0.0;

    for (int pos = 0; pos < total; pos += block)
    {
        for (int i = 0; i < block; ++i)
            for (int c = 0; c < 2; ++c)
            {
                const float x = sig.next (c);
                buffer.setSample (c, i, x);

                if (pos >= skip)
                    sumIn += (double) x * x;
            }

        p.processBlock (buffer, midi);

        if (pos >= skip)
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < block; ++i)
                    sumOut += (double) buffer.getSample (c, i) * buffer.getSample (c, i);
    }

    return 10.0 * std::log10 ((sumOut + 1.0e-30) / (sumIn + 1.0e-30));
}

void writePng (const juce::Image& img, const juce::File& file)
{
    file.deleteFile();
    juce::FileOutputStream os (file);
    juce::PNGImageFormat png;
    png.writeImageToStream (img, os);
}

/** The knob of a parameter, anywhere in the editor. */
slitage::ui::Knob* findKnob (juce::Component& c, const juce::String& paramID)
{
    for (auto* child : c.getChildren())
    {
        if (auto* k = dynamic_cast<slitage::ui::Knob*> (child); k != nullptr && k->slider.getName() == paramID)
            return k;

        if (auto* k = findKnob (*child, paramID))
            return k;
    }

    return nullptr;
}

/** A component by its ID or by its name, anywhere in the editor. */
juce::Component* findComponent (juce::Component& c, const juce::String& idOrName)
{
    for (auto* child : c.getChildren())
    {
        if (child->getComponentID() == idOrName || child->getName() == idOrName)
            return child;

        if (auto* found = findComponent (*child, idOrName))
            return found;
    }

    return nullptr;
}

/** The first component of a type, anywhere in the editor. */
template <typename T>
T* findChild (juce::Component& c)
{
    for (auto* child : c.getChildren())
    {
        if (auto* t = dynamic_cast<T*> (child))
            return t;

        if (auto* t = findChild<T> (*child))
            return t;
    }

    return nullptr;
}

bool snapshot (SlitageAudioProcessor& p, TestSignal& sig, int w, int h, const juce::File& file,
               const std::function<void (juce::Component&)>& prepare = {})
{
    std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
    auto* editor = dynamic_cast<SlitageAudioProcessorEditor*> (ed.get());

    if (editor == nullptr)
        return false;

    editor->setSize (w, h);

    if (prepare)
        prepare (*editor);

    // Interleave audio and GUI ticks, like a real host would.
    for (int i = 0; i < 150; ++i)
    {
        processSeconds (p, sig, 1.0 / 60.0, 800, 2);
        editor->settleForSnapshot (1);
    }

    const auto image = editor->createComponentSnapshot (editor->getLocalBounds(), true, 2.0f);
    writePng (image, file);
    std::printf ("  wrote %s (%d x %d)\n", file.getFullPathName().toRawUTF8(), editor->getWidth(), editor->getHeight());
    return image.isValid() && image.getWidth() >= w;
}
} // namespace

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    auto outDir = argc > 1 ? juce::File (juce::String (argv[1])) : juce::File::getCurrentWorkingDirectory().getChildFile ("test-output");
    outDir.createDirectory();
    const double fs = 48000.0;

    std::printf ("Slitage plug-in tests\n\n1. Basics\n");
    {
        SlitageAudioProcessor p;
        check (p.getParameters().size() == 30, "parameters created (" + juce::String (p.getParameters().size()) + ")");
        check (p.getBypassParameter() != nullptr, "host bypass parameter exposed");

        juce::AudioProcessor::BusesLayout mono, stereo, bad;
        mono.inputBuses.add (juce::AudioChannelSet::mono());
        mono.outputBuses.add (juce::AudioChannelSet::mono());
        stereo.inputBuses.add (juce::AudioChannelSet::stereo());
        stereo.outputBuses.add (juce::AudioChannelSet::stereo());
        bad.inputBuses.add (juce::AudioChannelSet::mono());
        bad.outputBuses.add (juce::AudioChannelSet::stereo());
        check (p.checkBusesLayoutSupported (mono) && p.checkBusesLayoutSupported (stereo), "mono and stereo layouts supported");
        check (! p.checkBusesLayoutSupported (bad), "mono-in / stereo-out rejected");

        bool idsUnique = true;
        juce::StringArray ids;

        for (auto* param : p.getParameters())
            if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (param))
            {
                idsUnique &= ! ids.contains (rp->getParameterID());
                ids.add (rp->getParameterID());
            }

        check (idsUnique, "parameter IDs are unique");
    }

    std::printf ("\n2. Signal path (48 kHz, 512-sample blocks)\n");
    {
        SlitageAudioProcessor p;
        p.prepareToPlay (fs, 512);
        const int latency = p.getLatencySamples();
        check (latency == p.getEngine().getLatencySamples() && latency > 0,
               "latency reported to host: " + juce::String (latency) + " samples (" + juce::String (p.getCurrentLatencyMs(), 1) + " ms)");

        TestSignal sig (fs);
        bool finite = true;
        float peak = 0.0f;
        processSeconds (p, sig, 3.0, 512, 2, [&] (const auto& b)
        {
            finite &= allFinite (b);
            peak = juce::jmax (peak, b.getMagnitude (0, b.getNumSamples()));
        });
        check (finite && peak > 0.01f && peak < 2.0f, "default setting processes music cleanly (peak " + juce::String (juce::Decibels::gainToDecibels (peak), 1) + " dBFS)");

        // Bypass: a pure delay of exactly the latency
        setParam (p, "bypass", 1.0f);
        processSeconds (p, sig, 0.2, 512, 2);
        p.getEngine().reset();
        auto ir = impulseResponse (p, latency + 2000);
        double rest = 0.0;

        for (size_t i = 0; i < ir.size(); ++i)
            if (i != (size_t) (100 + latency))
                rest = std::max (rest, (double) std::abs (ir[i]));

        check (std::abs (ir[(size_t) (100 + latency)] - 1.0f) < 1.0e-6f && rest < 1.0e-7, "bypass = clean delay of exactly the latency");
        setParam (p, "bypass", 0.0f);

        // Mix 0: the dry signal, phase aligned
        setParam (p, "mix", 0.0f);
        processSeconds (p, sig, 0.2, 512, 2);
        p.getEngine().reset();
        ir = impulseResponse (p, latency + 2000);
        check (std::abs (ir[(size_t) (100 + latency)] - 1.0f) < 1.0e-6f, "mix 0 % = dry signal, phase aligned");
        setParam (p, "mix", 100.0f);

        // Both sections off: the input, delayed by exactly the latency (bit-exact)
        setParam (p, "tape_on", 0.0f);
        setParam (p, "codec_on", 0.0f);
        processSeconds (p, sig, 0.2, 512, 2);
        p.getEngine().reset();
        ir = impulseResponse (p, latency + 2000);
        double offRest = 0.0;

        for (size_t i = 0; i < ir.size(); ++i)
            if (i != (size_t) (100 + latency))
                offRest += std::abs ((double) ir[i]);

        const float direct = ir[(size_t) (100 + latency)];
        check (direct >= 1.0f && direct <= 1.0f && offRest <= 0.0, "both sections off = the input delayed by exactly the latency, bit-exact");
        setParam (p, "tape_on", 1.0f);
        setParam (p, "codec_on", 1.0f);

        // Oversized and tiny host blocks
        finite = true;
        processSeconds (p, sig, 0.5, 8192, 2, [&] (const auto& b) { finite &= allFinite (b); });
        processSeconds (p, sig, 0.1, 1, 2, [&] (const auto& b) { finite &= allFinite (b); });
        processSeconds (p, sig, 0.2, 37, 2, [&] (const auto& b) { finite &= allFinite (b); });
        check (finite, "block sizes 8192 (larger than prepared), 1 and 37 samples work");

        // Low latency: the host is told the new latency at once, the engine follows (muted while it
        // switches), and every section off is still the input delayed by exactly that latency.
        p.setLowLatency (true);
        const int lowLatency = p.getLatencySamples();
        const double lowMs = p.getCurrentLatencyMs();
        processSeconds (p, sig, 0.2, 512, 2);
        const bool follows = p.getEngine().isLowLatencyApplied() && p.getEngine().getLatencySamples() == lowLatency;
        check (lowLatency == p.getEngine().getLatencySamplesFor (true) && lowLatency < latency / 10 && follows,
               "low latency: the host is told " + juce::String (lowLatency) + " samples (" + juce::String (lowMs, 2) + " ms) at once, and the engine follows");

        setParam (p, "tape_on", 0.0f);
        processSeconds (p, sig, 0.2, 512, 2);
        p.getEngine().reset();
        ir = impulseResponse (p, lowLatency + 2000);
        double lowRest = 0.0;

        for (size_t i = 0; i < ir.size(); ++i)
            if (i != (size_t) (100 + lowLatency))
                lowRest += std::abs ((double) ir[i]);

        const float lowDirect = ir[(size_t) (100 + lowLatency)];
        check (lowDirect >= 1.0f && lowDirect <= 1.0f && lowRest <= 0.0, "low latency, cassette off (codec on, but out of the chain): the input delayed by exactly the latency, bit-exact");
        setParam (p, "tape_on", 1.0f);

        p.setLowLatency (false);
        const bool told = p.getLatencySamples() == latency;
        finite = true;
        processSeconds (p, sig, 0.3, 512, 2, [&] (const auto& b) { finite &= allFinite (b); });
        check (told && finite && ! p.getEngine().isLowLatencyApplied() && p.getEngine().getLatencySamples() == latency,
               "back to the normal mode: " + juce::String (p.getLatencySamples()) + " samples again");
    }

    std::printf ("\n3. Loudness matching (1 kHz at -18 dBFS RMS)\n");
    {
        struct Case { const char* name; std::vector<std::pair<const char*, float>> values; };
        const Case cases[] = {
            { "default (cassette, codec 128 kbit/s)", {} },
            { "cassette only, Type II, rec level +6 dB", { { "codec_on", 0.0f }, { "tape_type", 1.0f }, { "tape_drive", 6.0f } } },
            { "cassette only, Type IV, portable deck, bias -60 %", { { "codec_on", 0.0f }, { "tape_type", 2.0f }, { "tape_deck", 2.0f }, { "tape_bias", -60.0f } } },
            { "cassette only, 3rd generation", { { "codec_on", 0.0f }, { "tape_generation", 2.0f } } },
            { "codec only, 64 kbit/s", { { "tape_on", 0.0f }, { "bitrate", 64.0f } } },
        };

        for (const auto& c : cases)
        {
            SlitageAudioProcessor p;

            for (const auto& [id, v] : c.values)
                setParam (p, id, v);

            p.prepareToPlay (fs, 512);
            const double level = sineLevelDb (p, fs, 1000.0, -18.0);
            check (std::abs (level + 18.0) < 1.0, juce::String (c.name) + ": output " + juce::String (level, 2) + " dBFS RMS");
        }
    }

    std::printf ("\n4. Mono and sample rates\n");
    {
        SlitageAudioProcessor p;
        juce::AudioProcessor::BusesLayout mono;
        mono.inputBuses.add (juce::AudioChannelSet::mono());
        mono.outputBuses.add (juce::AudioChannelSet::mono());
        check (p.setBusesLayout (mono), "switch to mono");
        p.prepareToPlay (fs, 256);
        TestSignal sig (fs);
        bool finite = true;
        processSeconds (p, sig, 1.0, 256, 1, [&] (const auto& b) { finite &= allFinite (b); });
        check (finite && p.getNumProcessedChannels() == 1, "mono processing");

        SlitageAudioProcessor q;
        juce::String rates;
        bool ok = true;

        for (double rate : { 44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0 })
        {
            q.prepareToPlay (rate, 512);
            TestSignal s (rate);
            processSeconds (q, s, 0.3, 512, 2, [&] (const auto& b) { ok &= allFinite (b); });
            ok &= q.getLatencySamples() == q.getEngine().getLatencySamples() && q.getLatencySamples() > 0;
            rates << juce::String (rate / 1000.0, 1) << " kHz: " << juce::String (q.getCurrentLatencyMs(), 1) << " ms ("
                  << q.getEngine().tape.getOversamplingFactor() << "x)  ";
        }

        check (ok, "44.1 to 192 kHz process cleanly, latency reported");
        std::printf ("        %s\n", rates.toRawUTF8());

        // The same in low latency: the host is told the latency the engine runs with
        SlitageAudioProcessor lowQ;
        lowQ.setLowLatency (true);
        juce::String lowRates;
        bool lowOk = true;

        for (double rate : { 44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0 })
        {
            lowQ.prepareToPlay (rate, 512);
            TestSignal s (rate);
            processSeconds (lowQ, s, 0.3, 512, 2, [&] (const auto& b) { lowOk &= allFinite (b); });
            lowOk &= lowQ.getLatencySamples() == lowQ.getEngine().getLatencySamples() && lowQ.getEngine().isLowLatencyApplied()
                     && lowQ.getCurrentLatencyMs() < 5.0;
            lowRates << juce::String (rate / 1000.0, 1) << " kHz: " << juce::String (lowQ.getLatencySamples()) << " samples, "
                     << juce::String (lowQ.getCurrentLatencyMs(), 2) << " ms  ";
        }

        check (lowOk, "low latency at 44.1 to 192 kHz: processes cleanly, latency reported, under 5 ms");
        std::printf ("        %s\n", lowRates.toRawUTF8());
    }

    std::printf ("\n5. State save / restore\n");
    {
        SlitageAudioProcessor a;
        setParam (a, "tape_drive", 17.5f);
        setParam (a, "tape_type", 1.0f);
        setParam (a, "tape_deck", 2.0f);
        setParam (a, "tape_wow", 33.0f);
        setParam (a, "tape_azimuth", -7.5f);
        setParam (a, "tape_generation", 3.0f);
        setParam (a, "bitrate", 48.0f);
        setParam (a, "chain", 1.0f);
        setParam (a, "loss_mode", 1.0f);
        a.editorWidth = 1416;
        juce::MemoryBlock mb;
        a.getStateInformation (mb);

        SlitageAudioProcessor b;
        b.setStateInformation (mb.getData(), (int) mb.getSize());
        bool same = true;

        for (int i = 0; i < a.getParameters().size(); ++i)
            same &= std::abs (a.getParameters()[i]->getValue() - b.getParameters()[i]->getValue()) < 1.0e-6f;

        check (same, "all parameters restored");
        check (b.editorWidth == 1416, "editor size restored");
        check (mb.getSize() < 20000, "state size " + juce::String ((int) mb.getSize()) + " bytes");

        // Every value survives a round trip through the host's normalised range
        bool exact = true;

        for (auto* param : a.getParameters())
            if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (param))
            {
                const float v = rp->convertFrom0to1 (rp->getValue());
                exact &= std::abs (rp->convertFrom0to1 (rp->convertTo0to1 (v)) - v) <= 1.0e-4f * juce::jmax (1.0f, std::abs (v));
            }

        check (exact, "parameter values survive the normalised round trip");

        // Whole values are stored exactly: 0 dB must be a gain of exactly 1, not 0.99999994
        bool onTheStep = true;
        const std::pair<const char*, float> wholeValues[] = { { "input", 0.0f }, { "output", 0.0f }, { "mix", 100.0f }, { "tape_drive", 6.0f },
                                                              { "tape_azimuth", 0.0f }, { "tape_drive", 0.0f }, { "tape_bias", 0.0f },
                                                              { "tape_noise", -62.0f }, { "bitrate", 128.0f }, { "bandwidth", 16000.0f } };

        for (const auto& [pid, v] : wholeValues)
        {
            setParam (a, pid, v);
            onTheStep &= std::equal_to<float>() (a.apvts.getRawParameterValue (pid)->load(), v);
        }

        check (onTheStep, "whole values (0 dB, 6 dB, 100 %, 128 kbit/s ...) are stored exactly");

        // The latency mode belongs to the session: it is saved and restored with the state
        SlitageAudioProcessor c;
        c.setLowLatency (true);
        juce::MemoryBlock lowState;
        c.getStateInformation (lowState);
        SlitageAudioProcessor d;
        d.setStateInformation (lowState.getData(), (int) lowState.getSize());
        const bool restoredLow = d.isLowLatency();
        d.setStateInformation (mb.getData(), (int) mb.getSize());   // a session saved in the normal mode
        check (restoredLow && ! d.isLowLatency(), "the latency mode is saved and restored with the session");

        // So is the calibration; a session saved before the calibration existed was made at -18 dBFS
        SlitageAudioProcessor e;
        e.setCalibration (-14.0);
        juce::MemoryBlock calState;
        e.getStateInformation (calState);
        SlitageAudioProcessor f;
        f.setCalibration (-20.0);
        f.setStateInformation (calState.getData(), (int) calState.getSize());
        const bool restoredCal = std::equal_to<double>() (f.getCalibration(), -14.0);

        auto oldXml = juce::AudioProcessor::getXmlFromBinary (calState.getData(), (int) calState.getSize());
        bool hadProperty = false;

        if (oldXml != nullptr)
            if (auto* extra = oldXml->getChildByName ("SLITAGE_EXTRA"))
            {
                hadProperty = extra->hasAttribute ("calibration");
                extra->removeAttribute ("calibration");
            }

        juce::MemoryBlock oldState;

        if (oldXml != nullptr)
            juce::AudioProcessor::copyXmlToBinary (*oldXml, oldState);

        f.setStateInformation (oldState.getData(), (int) oldState.getSize());
        check (restoredCal && hadProperty && std::equal_to<double>() (f.getCalibration(), -18.0),
               "the calibration is saved with the session, and a session from before it opens at -18 dBFS");

        f.setCalibration (-15.2);
        const double snapped = f.getCalibration();
        f.setCalibration (-60.0);
        const double lowest = f.getCalibration();
        f.setCalibration (std::numeric_limits<double>::quiet_NaN());
        check (std::equal_to<double>() (snapped, -16.0) && std::equal_to<double>() (lowest, -24.0) && std::equal_to<double>() (f.getCalibration(), -18.0),
               "a calibration between the steps snaps to the nearest (-24 ... -8 dBFS); nonsense gives -18");

        // The default for new instances lives in the user's settings file. One saved by 2.0.0, in the folder of the
        // maker's old name, counts until a new one is saved. The test puts both files back as they were.
        {
            struct KeptFile
            {
                explicit KeptFile (const juce::File& toKeep)
                    : file (toKeep), vendorFolder (toKeep.getParentDirectory().getParentDirectory()),
                      fileExisted (toKeep.existsAsFile()), folderExisted (vendorFolder.isDirectory())
                {
                    if (fileExisted)
                        file.loadFileAsData (original);
                }

                ~KeptFile()
                {
                    if (fileExisted)
                        file.replaceWithData (original.getData(), original.getSize());
                    else if (! folderExisted)
                        vendorFolder.deleteRecursively();
                    else
                        file.deleteFile();
                }

                const juce::File file, vendorFolder;
                const bool fileExisted, folderExisted;
                juce::MemoryBlock original;
            };

            const KeptFile settings (SlitageAudioProcessor::getSettingsFile()), oldSettings (SlitageAudioProcessor::getOldSettingsFile());

            const bool written = SlitageAudioProcessor::setDefaultCalibration (-20.0);
            SlitageAudioProcessor g;
            const double newDefault = g.getCalibration();
            settings.file.replaceWithText ("<?xml version=\"1.0\"?>\n<SOMETHING_ELSE calibration=\"-10\"/>\n");
            SlitageAudioProcessor h;
            const double foreignFile = h.getCalibration();

            check (written && std::equal_to<double>() (newDefault, -20.0) && std::equal_to<double>() (foreignFile, -18.0),
                   "new instances start at the default calibration from the menu; a foreign settings file is ignored");

            settings.file.deleteFile();
            const bool oldWritten = oldSettings.file.getParentDirectory().createDirectory()
                                    && oldSettings.file.replaceWithText ("<?xml version=\"1.0\"?>\n<SLITAGE_SETTINGS calibration=\"-12\"/>\n");
            SlitageAudioProcessor fromOld;
            const double oldDefault = fromOld.getCalibration();
            const bool rewritten = SlitageAudioProcessor::setDefaultCalibration (-14.0);
            SlitageAudioProcessor afterNew;
            const double newWins = afterNew.getCalibration();

            check (oldWritten && rewritten && std::equal_to<double>() (oldDefault, -12.0) && std::equal_to<double>() (newWins, -14.0),
                   "a default saved under the maker's old name (Lindra Audio) is used until a new one is saved");
        }

        // A session of Slitage 1.x: three sections in six orders, a tube and five tape speeds. Its order becomes
        // the cassette first or the codec first, the tube and the tape speed are dropped, the rest keeps its values.
        {
            SlitageAudioProcessor current;
            setParam (current, "tape_drive", 5.0f);
            setParam (current, "bitrate", 96.0f);
            juce::MemoryBlock saved;
            current.getStateInformation (saved);
            auto xml = juce::AudioProcessor::getXmlFromBinary (saved.getData(), (int) saved.getSize());
            const bool built = xml != nullptr && xml->getChildByName ("SLITAGE_EXTRA") != nullptr;
            juce::MemoryBlock old;

            if (built)
            {
                // As 1.0 wrote it: its version, Codec > Tube > Tape (the third of its orders) in the session and in
                // the A/B slots, and the tube's controls and the tape speed
                xml->getChildByName ("SLITAGE_EXTRA")->setAttribute ("version", "1.0.0");

                std::function<void (juce::XmlElement&)> oldOrder = [&oldOrder] (juce::XmlElement& e)
                {
                    for (auto* child : e.getChildIterator())
                    {
                        if (child->hasTagName ("PARAM") && child->getStringAttribute ("id") == "chain")
                            child->setAttribute ("value", 2.0);

                        oldOrder (*child);
                    }
                };

                oldOrder (*xml);

                for (const auto& [pid, value] : { std::pair<const char*, double> { "tube_on", 1.0 }, { "tube_type", 3.0 }, { "tube_drive", 12.0 },
                                                  { "tube_bias", 0.0 }, { "tape_speed", 2.0 } })
                {
                    auto* param = xml->createNewChildElement ("PARAM");
                    param->setAttribute ("id", pid);
                    param->setAttribute ("value", value);
                }

                juce::AudioProcessor::copyXmlToBinary (*xml, old);
            }

            SlitageAudioProcessor upgraded;
            upgraded.setStateInformation (old.getData(), (int) old.getSize());
            upgraded.presets.selectSlot (1 - upgraded.presets.getActiveSlot());
            const int otherSlotChain = juce::roundToInt (getParam (upgraded, "chain"));
            upgraded.presets.selectSlot (1 - upgraded.presets.getActiveSlot());

            check (built && juce::roundToInt (getParam (upgraded, "chain")) == 1 && otherSlotChain == 1
                       && std::equal_to<float>() (getParam (upgraded, "tape_drive"), 5.0f) && std::abs (getParam (upgraded, "bitrate") - 96.0f) < 0.05f
                       && upgraded.apvts.getParameter ("tube_drive") == nullptr,
                   "a session of Slitage 1.x opens: Codec > Tube > Tape becomes Codec > Cassette (in both A/B slots), the tube and the "
                   "tape speed are dropped, the rest keeps its values");
        }
    }

    std::printf ("\n6. Presets and A/B\n");
    {
        SlitageAudioProcessor p;
        p.prepareToPlay (fs, 512);
        TestSignal sig (fs);
        bool finite = true;
        const auto& list = slitage::PresetManager::factoryPresets();
        juce::StringArray categories;

        for (int i = 0; i < (int) list.size(); ++i)
        {
            p.presets.loadFactoryPreset (i);
            processSeconds (p, sig, 0.25, 512, 2, [&] (const auto& b) { finite &= allFinite (b); });
            categories.addIfNotAlreadyThere (list[(size_t) i].category);
        }

        check (finite, juce::String ((int) list.size()) + " factory presets in " + juce::String (categories.size())
                           + " categories load and process cleanly (" + categories.joinIntoString (", ") + ")");

        bool described = true, unique = true;
        juce::StringArray names;

        for (const auto& f : list)
        {
            described &= f.description.isNotEmpty() && f.description.length() <= 100 && f.description.endsWithChar ('.');
            unique &= ! names.contains (f.name);
            names.add (f.name);
        }

        check (described && unique, "every factory preset has a unique name and a one-line note (at most 100 characters)");

        // Every preset keeps the level of the 0 VU tone, so presets compare at equal loudness. Lost
        // frames played as gaps take their share of the energy with them. Below 9 kbit/s the codec is
        // starved: how much of a steady tone survives depends on where it falls in the frames, so there
        // the level is the mean over a whole period of the tone, and its spread is shown.
        juce::String levels;
        double worst = 0.0;

        for (int i = 0; i < (int) list.size(); ++i)
        {
            SlitageAudioProcessor q;
            q.prepareToPlay (fs, 512);
            q.presets.loadFactoryPreset (i);
            double level = sineLevelDb (q, fs, 1000.0, -18.0);
            const bool gaps = getParam (q, "packet_loss") > 0.0f && getParam (q, "loss_mode") < 0.5f;
            const bool starved = getParam (q, "codec_on") > 0.5f && getParam (q, "bitrate") < 9.0f;
            juce::String note = gaps ? "  (gaps)" : "";

            if (starved)
            {
                const int period = juce::roundToInt (fs / 1000.0);
                double power = 0.0, lowest = 1.0e9, highest = -1.0e9;

                for (int k = 0; k < period; ++k)
                {
                    SlitageAudioProcessor s;
                    s.prepareToPlay (fs, 512);
                    s.presets.loadFactoryPreset (i);
                    const double l = sineLevelDb (s, fs, 1000.0, -18.0, 2.0, k) + 18.0;
                    power += std::pow (10.0, l / 10.0) / period;
                    lowest = std::min (lowest, l);
                    highest = std::max (highest, l);
                }

                level = 10.0 * std::log10 (power) - 18.0;
                note << "  (starved codec: mean over the tone's position in the frames, "
                     << juce::String (lowest, 2) << " to " << juce::String (highest, 2) << " dB)";
            }

            if (! gaps)
                worst = std::max (worst, std::abs (level + 18.0));

            SlitageAudioProcessor m;
            m.prepareToPlay (fs, 512);
            m.presets.loadFactoryPreset (i);
            const double music = musicLevelChangeDb (m, fs);
            levels << "\n          " << list[(size_t) i].name.paddedRight (' ', 26) << juce::String (level + 18.0, 2).paddedLeft (' ', 7)
                   << juce::String (music, 2).paddedLeft (' ', 8) << note;
        }

        std::printf ("        level change in dB of the 0 VU tone and of music:%s\n", levels.toRawUTF8());
        // The manual promises 0.2 dB (chapter 9).
        check (worst < 0.2, "every factory preset keeps the 0 VU tone (1 kHz, -18 dBFS) within 0.2 dB (worst "
                              + juce::String (worst, 2) + " dB)");

        p.presets.loadFactoryPreset (0);
        const float driveA = getParam (p, "tape_drive");
        p.presets.selectSlot (1);
        setParam (p, "tape_drive", 20.0f);
        p.presets.selectSlot (0);
        const bool backToA = std::abs (getParam (p, "tape_drive") - driveA) < 0.01f;
        p.presets.selectSlot (1);
        const bool backToB = std::abs (getParam (p, "tape_drive") - 20.0f) < 0.01f;
        check (backToA && backToB, "A/B slots keep separate settings");

        const auto name = juce::String ("Slitage Test Preset ") + juce::String (juce::Random::getSystemRandom().nextInt (100000));
        check (p.presets.saveUserPreset (name), "user preset saved");
        setParam (p, "tape_drive", 1.0f);
        const auto file = p.presets.getUserPresetFolder().getChildFile (name + ".slitagepreset");
        check (p.presets.loadUserPreset (file) && std::abs (getParam (p, "tape_drive") - 20.0f) < 0.01f, "user preset loaded back");
        file.deleteFile();

        // A preset file saved by Slitage 1.x: version 1, its last order (Tape > Codec > Tube), the tube's controls and
        // the tape speed. It opens with the cassette first; the tube and the tape speed are dropped, the rest keeps
        // its values. (Without the upgrade the order 5 would land on the codec first.)
        {
            setParam (p, "tape_drive", 7.0f);
            setParam (p, "bitrate", 96.0f);
            const auto oldName = name + " 1.0";
            const bool saved = p.presets.saveUserPreset (oldName);
            const auto oldFile = p.presets.getUserPresetFolder().getChildFile (oldName + ".slitagepreset");
            bool rewritten = false;

            if (auto xml = juce::XmlDocument::parse (oldFile); saved && xml != nullptr)
            {
                xml->setAttribute ("version", 1);

                for (auto* child : xml->getChildIterator())
                    if (child->hasTagName ("PARAM") && child->getStringAttribute ("id") == "chain")
                        child->setAttribute ("value", 5.0);

                for (const auto& [pid, value] : { std::pair<const char*, double> { "tube_on", 1.0 }, { "tube_type", 3.0 }, { "tube_drive", 12.0 },
                                                  { "tube_bias", 0.0 }, { "tape_speed", 2.0 } })
                {
                    auto* param = xml->createNewChildElement ("PARAM");
                    param->setAttribute ("id", pid);
                    param->setAttribute ("value", value);
                }

                rewritten = xml->writeTo (oldFile);
            }

            setParam (p, "tape_drive", 1.0f);
            setParam (p, "bitrate", 128.0f);
            setParam (p, "chain", 1.0f);
            const bool loaded = rewritten && p.presets.loadUserPreset (oldFile);
            check (loaded && juce::roundToInt (getParam (p, "chain")) == 0 && std::abs (getParam (p, "tape_drive") - 7.0f) < 0.01f
                       && std::abs (getParam (p, "bitrate") - 96.0f) < 0.05f,
                   "a preset file of Slitage 1.x opens: Tape > Codec > Tube becomes Cassette > Codec, the tube and the tape speed "
                   "are dropped, the rest keeps its values");
            oldFile.deleteFile();
        }

        // The latency mode and the calibration are not part of a sound: presets, A/B and undo leave them alone
        p.setLowLatency (true);
        p.setCalibration (-14.0);
        p.presets.loadFactoryPreset (1);
        p.presets.copyActiveToOther();
        p.presets.selectSlot (0);
        p.presets.selectSlot (1);
        p.undoHistory.undo();
        processSeconds (p, sig, 0.1, 512, 2);
        check (p.isLowLatency() && p.getEngine().isLowLatencyApplied() && std::equal_to<double>() (p.getCalibration(), -14.0),
               "presets, A/B and undo leave the latency mode and the calibration alone");
        p.setCalibration (-18.0);

        // Presets a host saved in the folder of the maker's old name move to the new one. The test works in a
        // temporary folder, not in ~/Library/Audio/Presets.
        {
            const auto root = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("SlitageHostPresets", "");
            const auto oldFolder = root.getChildFile ("Lindra Audio").getChildFile ("Slitage");
            const auto newFolder = root.getChildFile ("Kompass").getChildFile ("Slitage");
            const auto otherPlugin = root.getChildFile ("Lindra Audio").getChildFile ("Lindra").getChildFile ("Theirs.aupreset");
            const bool made = oldFolder.createDirectory() && newFolder.createDirectory() && otherPlugin.create()
                              && oldFolder.getChildFile ("Mine.aupreset").replaceWithText ("mine")
                              && oldFolder.getChildFile ("Taken.vstpreset").replaceWithText ("old")
                              && newFolder.getChildFile ("Taken.vstpreset").replaceWithText ("new");

            SlitageAudioProcessor::moveHostPresetsToNewMakerName (root);
            const bool moved = newFolder.getChildFile ("Mine.aupreset").loadFileAsString() == "mine"
                               && ! oldFolder.getChildFile ("Mine.aupreset").exists();
            const bool takenKept = newFolder.getChildFile ("Taken.vstpreset").loadFileAsString() == "new"
                                   && oldFolder.getChildFile ("Taken.vstpreset").loadFileAsString() == "old";

            oldFolder.getChildFile ("Taken.vstpreset").deleteFile();
            SlitageAudioProcessor::moveHostPresetsToNewMakerName (root);
            const bool emptyGone = ! oldFolder.exists() && otherPlugin.existsAsFile();
            root.deleteRecursively();

            check (made && moved && takenKept && emptyGone,
                   "presets a host saved under the maker's old name (Lindra Audio) move to Kompass; a taken name and "
                   "another plug-in's presets stay");
        }
    }

    std::printf ("\n7. Undo / redo, typed values\n");
    {
        SlitageAudioProcessor p;
        p.undoHistory.beginEdit();
        setParam (p, "tape_drive", 11.0f);
        p.undoHistory.poll (false);
        p.undoHistory.undo();
        const bool undone = std::abs (getParam (p, "tape_drive")) < 0.01f;
        p.undoHistory.redo();
        check (undone && std::abs (getParam (p, "tape_drive") - 11.0f) < 0.01f, "undo and redo of a knob change");
    }
    {
        // A switch changes its parameter in its own mouse-down, before the editor's listener for that click
        // begins the edit: the edit is undone to the values of the last poll before it
        SlitageAudioProcessor p;
        p.undoHistory.poll (false);
        setParam (p, "tape_type", 2.0f);
        p.undoHistory.beginEdit();
        p.undoHistory.poll (false);
        const bool recorded = p.undoHistory.canUndo();
        p.undoHistory.undo();
        check (recorded && std::abs (getParam (p, "tape_type")) < 0.01f, "undo of a switch that changes on mouse-down");
    }
    {
        // What a typed value becomes: the parameters read a minus sign or a dash, a decimal comma, the unit or
        // none, a k for thousands, and a bitrate in bit/s; a value beyond the range is its end
        SlitageAudioProcessor p;
        const auto utf8 = [] (const char* s) { return juce::String (juce::CharPointer_UTF8 (s)); };
        struct Case { const char* id; juce::String text; float expected; };
        const Case cases[] = {
            { "tape_drive", "-6 dB", -6.0f },
            { "tape_drive", utf8 ("\xe2\x88\x92" "6 dB"), -6.0f },   // minus sign
            { "tape_drive", utf8 ("\xe2\x80\x93" "6"), -6.0f },      // en dash
            { "tape_drive", "+6", 6.0f },
            { "tape_drive", "6,5 dB", 6.5f },
            { "tape_drive", "99", 24.0f },
            { "emph_high_freq", "4k", 4000.0f },
            { "emph_high_freq", "4 kHz", 4000.0f },
            { "emph_high_freq", "4,5 kHz", 4500.0f },
            { "emph_high_freq", "4000", 4000.0f },
            { "emph_low_freq", "200 Hz", 200.0f },
            { "bandwidth", "16k", 16000.0f },
            { "bitrate", "128k", 128.0f },
            { "bitrate", "128 kbit/s", 128.0f },
            { "bitrate", "128000", 128.0f },
            { "bitrate", "96", 96.0f },
            { "bitrate", "8,5", 8.5f },
            { "mix", "50 %", 50.0f },
            { "tape_bias", "+20 %", 20.0f },
            { "tape_bias", "-35", -35.0f },
            { "tape_azimuth", utf8 ("+6\xe2\x80\xb2"), 6.0f },     // with the prime the knob shows
            { "tape_azimuth", "-12,5", -12.5f },
            { "tape_generation", "3", 2.0f },
            { "tape_generation", "3rd", 2.0f },
            { "tape_generation", "3rd gen", 2.0f },
            { "tape_generation", "9", 4.0f },
            { "tape_noise", "-60 dBFS", -60.0f },
            { "tape_noise", "Off", slitage::params::noiseOffDb },
        };
        juce::String wrong;

        for (const auto& c : cases)
        {
            auto* param = p.apvts.getParameter (c.id);
            const float got = param->convertFrom0to1 (param->getValueForText (c.text));

            if (std::abs (got - c.expected) > 1.0e-3f * std::max (1.0f, std::abs (c.expected)))
                wrong << " " << c.id << " \"" << c.text << "\" = " << got << ";";
        }

        check (wrong.isEmpty(), "typed values read as meant (" + juce::String ((int) std::size (cases)) + " cases)" + wrong);
    }
    {
        // The field under a knob: it opens with the value selected; Enter sets the typed value as one undo step,
        // Escape and text that is no value leave it alone, and a press elsewhere sets it as a step of its own
        SlitageAudioProcessor p;
        std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
        auto* drive = findKnob (*ed, "tape_drive");
        auto* bias = findKnob (*ed, "tape_bias");
        auto* noise = findKnob (*ed, "tape_noise");
        auto* bandwidth = findKnob (*ed, "bandwidth");
        const auto near = [&] (const char* id, float v) { return std::abs (getParam (p, id) - v) < 0.01f; };

        if (drive == nullptr || bias == nullptr || noise == nullptr || bandwidth == nullptr)
        {
            check (false, "the knobs are found in the editor");
        }
        else
        {
            auto& field = drive->getValueEditor();
            p.undoHistory.poll (false);
            drive->showValueEditor();
            const bool opened = drive->isEditingValue() && field.getText() == p.apvts.getParameter ("tape_drive")->getCurrentValueAsText()
                                && field.getHighlightedText() == field.getText();
            field.setText ("-6 dB");
            drive->closeValueEditor (true);
            const bool set = ! drive->isEditingValue() && near ("tape_drive", -6.0f);
            p.undoHistory.undo();
            check (opened && set && near ("tape_drive", 0.0f), "a value typed under a knob is set with Enter and undone in one step");

            drive->showValueEditor();
            field.setText ("12");
            drive->closeValueEditor (false);
            const bool escaped = near ("tape_drive", 0.0f);
            drive->showValueEditor();
            field.setText ("loud");
            drive->closeValueEditor (true);
            check (escaped && near ("tape_drive", 0.0f) && ! p.undoHistory.canUndo(), "Escape, and text that is no value, change nothing");

            // A press in the field keeps it open; a press on another knob sets the value first, then the
            // editor begins the step of that knob's drag
            p.undoHistory.poll (false);
            p.undoHistory.beginEdit();   // the press on the value that opened the field
            drive->showValueEditor();
            field.setText ("-3");
            drive->pressedWhileEditing (field);
            const bool stayed = drive->isEditingValue();
            drive->pressedWhileEditing (bias->slider);
            const bool typed = ! drive->isEditingValue() && near ("tape_drive", -3.0f);
            p.undoHistory.beginEdit();
            setParam (p, "tape_bias", 40.0f);
            p.undoHistory.poll (false);
            p.undoHistory.undo();
            const bool dragUndone = near ("tape_bias", 0.0f) && near ("tape_drive", -3.0f);
            p.undoHistory.undo();
            check (stayed && typed && dragUndone && near ("tape_drive", 0.0f),
                   "a press elsewhere sets the typed value as an undo step of its own");

            noise->setValueFromText ("-60");
            const bool db = near ("tape_noise", -60.0f);
            check (db && noise->setValueFromText ("off") && near ("tape_noise", slitage::params::noiseOffDb),
                   "the word the parameter shows (Off) is a value too");

            setParam (p, "bandwidth_auto", 1.0f);
            bandwidth->showValueEditor();
            check (! bandwidth->isEnabled() && ! bandwidth->isEditingValue(), "no field under a knob that is switched off");
        }
    }

    std::printf ("\n8. Automation of every parameter while playing\n");
    {
        SlitageAudioProcessor p;
        p.prepareToPlay (fs, 256);
        TestSignal sig (fs);
        juce::Random rng (7);
        bool finite = true;
        float peak = 0.0f;
        int block = 0;

        processSeconds (p, sig, 6.0, 256, 2, [&] (const auto& b)
        {
            finite &= allFinite (b);
            peak = juce::jmax (peak, b.getMagnitude (0, b.getNumSamples()));

            if (++block % 3 == 0)
            {
                auto* param = p.getParameters()[rng.nextInt (p.getParameters().size())];

                if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (param); rp != nullptr && rp->getParameterID() != "bypass")
                    rp->setValueNotifyingHost (rng.nextFloat());
            }
        });

        check (finite && peak < 8.0f, "random automation every 16 ms for 6 s: finite, peak " + juce::String (juce::Decibels::gainToDecibels (peak), 1) + " dBFS");
    }

    std::printf ("\n9. Editor screenshots\n");
    {
        // A new editor opens at 1180 x 760, and later at the size it was left at
        SlitageAudioProcessor q;
        std::unique_ptr<juce::AudioProcessorEditor> first (q.createEditor());
        const bool firstSize = first->getWidth() == 1180 && first->getHeight() == 760;
        first->setSize (1416, 912);
        first.reset();
        std::unique_ptr<juce::AudioProcessorEditor> second (q.createEditor());
        check (firstSize && second->getWidth() == 1416 && second->getHeight() == 912,
               "the editor opens at 1180 x 760, then at the size it was left at (" + juce::String (second->getWidth()) + " x "
                   + juce::String (second->getHeight()) + ")");
    }
    {
        // The signal chain: Swap order (or a click on a section) swaps the cassette and the codec
        SlitageAudioProcessor q;
        q.prepareToPlay (fs, 512);
        std::unique_ptr<juce::AudioProcessorEditor> ed (q.createEditor());
        auto* editor = dynamic_cast<SlitageAudioProcessorEditor*> (ed.get());
        auto* chain = findChild<slitage::ui::ChainView> (*ed);
        bool swaps = editor != nullptr && chain != nullptr && chain->getChain() == 0;

        if (swaps)
        {
            chain->swap();
            editor->settleForSnapshot (1);
            swaps &= juce::roundToInt (getParam (q, "chain")) == 1 && chain->getChain() == 1;
            chain->swap();
            editor->settleForSnapshot (1);
            swaps &= juce::roundToInt (getParam (q, "chain")) == 0 && chain->getChain() == 0;
        }

        swaps &= slitage::ui::ChainView::swapped (0) == 1 && slitage::ui::ChainView::swapped (1) == 0;
        check (swaps, "Swap order swaps the cassette and the codec in the signal chain, and back");
    }
    {
        // AUTO off: the manual bandwidth starts where the automatic one was (64 kbit/s in stereo: 11 kHz)
        SlitageAudioProcessor q;
        setParam (q, "bitrate", 64.0f);
        q.prepareToPlay (fs, 512);
        std::unique_ptr<juce::AudioProcessorEditor> ed (q.createEditor());
        juce::TextButton* autoButton = nullptr;

        std::function<void (juce::Component&)> find = [&] (juce::Component& c)
        {
            for (auto* child : c.getChildren())
            {
                if (auto* b = dynamic_cast<juce::TextButton*> (child); b != nullptr && b->getButtonText() == "Auto")
                    autoButton = b;

                find (*child);
            }
        };

        find (*ed);
        const float autoBefore = getParam (q, "bandwidth_auto");

        if (autoButton != nullptr && autoButton->onClick)
            autoButton->onClick();

        const float expected = (float) slitage::dsp::autoBandwidthHz (64.0, 2);
        check (autoButton != nullptr && autoBefore > 0.5f && getParam (q, "bandwidth_auto") < 0.5f
                   && std::abs (getParam (q, "bandwidth") - expected) < 1.0f && std::abs (expected - 11000.0f) < 1.0f,
               "AUTO off keeps the lowpass where it was: " + juce::String (getParam (q, "bandwidth") / 1000.0f, 2) + " kHz at 64 kbit/s");
    }
    {
        // The cassette's display: the hubs turn while audio plays and stand still when it stops; the record
        // meter reads the calibration tone at 0 dB and follows the record level
        SlitageAudioProcessor q;
        setParam (q, "codec_on", 0.0f);
        q.prepareToPlay (fs, 800);
        std::unique_ptr<juce::AudioProcessorEditor> ed (q.createEditor());
        auto* editor = dynamic_cast<SlitageAudioProcessorEditor*> (ed.get());
        auto* cassette = findChild<slitage::ui::CassetteView> (*ed);

        if (editor == nullptr || cassette == nullptr)
        {
            check (false, "the cassette's display is found in the editor");
        }
        else
        {
            int64_t n = 0;
            auto playTone = [&] (int ticks, std::vector<float>* trace = nullptr)
            {
                // A tick of the display per 800 samples: 60 a second at 48 kHz
                const double amp = std::pow (10.0, -18.0 / 20.0) * std::sqrt (2.0);
                juce::AudioBuffer<float> buffer (2, 800);
                juce::MidiBuffer midi;

                for (int t = 0; t < ticks; ++t)
                {
                    for (int i = 0; i < 800; ++i, ++n)
                    {
                        const float x = (float) (amp * std::sin (2.0 * juce::MathConstants<double>::pi * 1000.0 * (double) n / fs));
                        buffer.setSample (0, i, x);
                        buffer.setSample (1, i, x);
                    }

                    q.processBlock (buffer, midi);
                    editor->settleForSnapshot (1);

                    if (trace != nullptr)
                        trace->push_back (cassette->getLevelDb (0));
                }
            };

            const float still = cassette->getSpeed();
            std::vector<float> rise;
            playTone (120, &rise);
            const float playing = cassette->getSpeed();
            const float atReference = cassette->getLevelDb (0);

            // How the record meter rises when the tone starts: the time to 99 % of its reading, and how far
            // it goes past it (a tick is 1/60 s)
            int ticksTo99 = -1;
            float highest = -100.0f;

            for (size_t t = 0; t < rise.size(); ++t)
            {
                if (ticksTo99 < 0 && std::pow (10.0f, (rise[t] - atReference) / 20.0f) >= 0.99f)
                    ticksTo99 = (int) t + 1;

                highest = juce::jmax (highest, rise[t]);
            }

            const double riseSeconds = ticksTo99 / 60.0;
            setParam (q, "tape_drive", 6.0f);
            playTone (120);
            const float atPlus6 = cassette->getLevelDb (1);
            editor->settleForSnapshot (120);   // the host stops sending audio
            const float stopped = cassette->getSpeed();
            check (still <= 0.0f && playing > 0.99f && stopped <= 0.0f,
                   "the hubs turn while audio plays and stand still when it stops (speed " + juce::String (still, 2) + ", "
                       + juce::String (playing, 3) + ", " + juce::String (stopped, 2) + ")");
            check (std::abs (atReference) < 0.3f && std::abs (atPlus6 - 6.0f) < 0.3f,
                   "the record meter reads the calibration tone at 0 dB (" + juce::String (atReference, 2) + " dB), and at "
                       + juce::String (atPlus6, 2) + " dB with the record level at +6 dB");
            check (riseSeconds > 0.27 && riseSeconds < 0.33 && highest - atReference < 0.02f,
                   "the record meter rises as a VU meter: 99 % of the reading after " + juce::String (1000.0 * riseSeconds, 0)
                       + " ms (IEC 60268-17: 300 ms +- 10 %), without overshoot (" + juce::String (highest - atReference, 3) + " dB)");
        }
    }
    {
        // The codec's display: above the codec's lowpass nothing is decoded; below it the blue bars carry
        // the music as the white ones do
        SlitageAudioProcessor q;
        setParam (q, "tape_on", 0.0f);
        setParam (q, "bitrate", 64.0f);
        q.prepareToPlay (fs, 800);
        std::unique_ptr<juce::AudioProcessorEditor> ed (q.createEditor());
        auto* editor = dynamic_cast<SlitageAudioProcessorEditor*> (ed.get());
        auto* spectrum = findChild<slitage::ui::SpectrumView> (*ed);

        if (editor == nullptr || spectrum == nullptr)
        {
            check (false, "the codec's display is found in the editor");
        }
        else
        {
            TestSignal sig (fs);

            for (int t = 0; t < 120; ++t)
            {
                processSeconds (q, sig, 1.0 / 60.0, 800, 2);
                editor->settleForSnapshot (1);
            }

            using View = slitage::ui::SpectrumView;
            const double lowpass = slitage::dsp::autoBandwidthHz (64.0, 2);
            float above = -200.0f, inputAbove = -200.0f;
            double powerIn = 0.0, powerOut = 0.0;

            for (int b = 0; b < View::numBars; ++b)
            {
                const double lo = View::barEdgeHz (b), hi = View::barEdgeHz (b + 1);

                if (lo > 1.05 * lowpass)
                {
                    above = std::max (above, spectrum->getShownDb (b, true));
                    inputAbove = std::max (inputAbove, spectrum->getShownDb (b, false));
                }
                else if (lo >= 200.0 && hi <= 4000.0)
                {
                    powerIn += std::pow (10.0, spectrum->getShownDb (b, false) / 10.0);
                    powerOut += std::pow (10.0, spectrum->getShownDb (b, true) / 10.0);
                }
            }

            const double inBand = 10.0 * std::log10 ((powerOut + 1.0e-30) / (powerIn + 1.0e-30));
            check (above < View::floorDb && inputAbove > View::floorDb + 12.0f && std::abs (inBand) < 1.5,
                   "the spectrum shows nothing decoded above the lowpass (" + juce::String (lowpass / 1000.0, 1) + " kHz: at most "
                       + juce::String (above, 1) + " dB, the input up to " + juce::String (inputAbove, 1)
                       + " dB), and 200 Hz - 4 kHz decoded within " + juce::String (inBand, 2) + " dB of the input");
        }
    }
    {
        // The Update button: hidden until there is a new version, then a green pill right after the name that
        // keeps its place and size whatever it says (nothing in the header moves while it counts)
        SlitageAudioProcessor q;
        std::unique_ptr<juce::AudioProcessorEditor> ed (q.createEditor());
        auto* editor = dynamic_cast<SlitageAudioProcessorEditor*> (ed.get());
        auto* pill = dynamic_cast<juce::TextButton*> (findComponent (*ed, "update"));
        auto* previous = findComponent (*ed, "Previous preset");

        if (editor == nullptr || pill == nullptr || previous == nullptr)
        {
            check (false, "the Update button and the preset strip are found in the editor");
        }
        else
        {
            using State = slitage::update::Service::State;
            slitage::update::Service::Status status;
            status.release.version = "2.2.0";
            juce::StringArray shown;
            juce::Rectangle<int> place;
            bool samePlace = true;

            for (const auto& [state, progress] : { std::pair<State, float> { State::idle, 0.0f }, { State::available, 0.0f },
                                                   { State::downloading, 0.45f }, { State::installing, 1.0f }, { State::installed, 0.0f } })
            {
                status.state = state;
                status.progress = progress;
                editor->showUpdateForSnapshot (status);
                shown.add (pill->isVisible() ? pill->getButtonText() : juce::String ("(hidden)"));

                if (pill->isVisible())
                {
                    samePlace = samePlace && (place.isEmpty() || place == pill->getBounds());
                    place = pill->getBounds();
                }
            }

            const auto name = slitage::ui::MainView::wordmarkBounds();
            const bool clear = (float) place.getX() >= name.getRight() + 12.0f && place.getRight() + 12 <= previous->getX()
                               && place.getY() >= 0 && place.getBottom() <= 58;
            // Every text it can show fits on it as it is drawn (curtailed, without dots, if it did not)
            const auto font = pill->getLookAndFeel().getTextButtonFont (*pill, pill->getHeight());
            const float room = (float) pill->getWidth() - 12.0f;
            float widest = 0.0f;
            juce::String widestText;

            for (const auto* t : { "Update 2.10.1", "Updating 100 %", "Installing", "Restart DAW" })
            {
                if (const float w = juce::GlyphArrangement::getStringWidth (font, t); w > widest)
                {
                    widest = w;
                    widestText = t;
                }
            }

            check (widest <= room, "the widest text on the Update button, \"" + widestText + "\", fits: "
                                       + juce::String (widest, 1) + " of " + juce::String (room, 1) + " px");

            check (shown.joinIntoString (" | ") == "(hidden) | Update 2.2 | Updating 45 % | Installing | Restart DAW" && samePlace && clear,
                   "the Update button reads " + shown.joinIntoString (" | ") + "; it stays at x " + juce::String (place.getX()) + " - "
                       + juce::String (place.getRight()) + " in the header, between the name (to " + juce::String (name.getRight(), 1)
                       + ") and the presets (from " + juce::String (previous->getX()) + ")");
        }
    }
    {
        SlitageAudioProcessor p;
        p.prepareToPlay (fs, 800);
        TestSignal sig (fs);
        bool ok = true;

        ok &= snapshot (p, sig, 1180, 760, outDir.getChildFile ("editor_default.png"));
        ok &= snapshot (p, sig, 1000, 644, outDir.getChildFile ("editor_small.png"));
        ok &= snapshot (p, sig, 1770, 1140, outDir.getChildFile ("editor_large.png"));

        const auto& list = slitage::PresetManager::factoryPresets();
        auto load = [&] (const juce::String& name)
        {
            bool found = false;

            for (int i = 0; i < (int) list.size(); ++i)
                if (list[(size_t) i].name == name)
                {
                    p.presets.loadFactoryPreset (i);
                    found = true;
                }

            ok &= found;
        };

        load ("Chrome on a Studio Deck");
        ok &= snapshot (p, sig, 1180, 760, outDir.getChildFile ("editor_chrome.png"));
        load ("Metal Headroom");
        ok &= snapshot (p, sig, 1180, 760, outDir.getChildFile ("editor_typed_value.png"),
                        [] (juce::Component& editor)
                        {
                            // The field for an exact value, open under the record level with the value selected
                            if (auto* k = findKnob (editor, "tape_drive"))
                                k->showValueEditor();
                        });
        load ("Portable Player");
        ok &= snapshot (p, sig, 1180, 760, outDir.getChildFile ("editor_portable.png"));
        load ("Video Call Dropouts");
        ok &= snapshot (p, sig, 1180, 760, outDir.getChildFile ("editor_dropouts.png"));
        load ("Worn Cassette");
        ok &= snapshot (p, sig, 1180, 760, outDir.getChildFile ("editor_worn_cassette.png"));
        load ("Underwater Robot");
        ok &= snapshot (p, sig, 1180, 760, outDir.getChildFile ("editor_underwater_robot.png"));
        load ("Codec Only");
        setParam (p, "hear_removed", 1.0f);
        ok &= snapshot (p, sig, 1180, 760, outDir.getChildFile ("editor_removed.png"));
        load ("MP3 Dubbed to Cassette");
        ok &= snapshot (p, sig, 1180, 760, outDir.getChildFile ("editor_codec_first.png"));

        p.presets.copyActiveToOther();
        p.presets.selectSlot (1);
        ok &= snapshot (p, sig, 1180, 760, outDir.getChildFile ("editor_slot_b.png"));
        p.setLowLatency (true);
        ok &= snapshot (p, sig, 1180, 760, outDir.getChildFile ("editor_low_latency.png"));

        slitage::update::Service::Status update;   // the header when a new version is out
        update.state = slitage::update::Service::State::available;
        update.release.version = "2.2.0";
        const auto showUpdate = [&update] (juce::Component& c)
        {
            if (auto* e = dynamic_cast<SlitageAudioProcessorEditor*> (&c))
                e->showUpdateForSnapshot (update);
        };
        ok &= snapshot (p, sig, 1180, 760, outDir.getChildFile ("editor_update.png"), showUpdate);
        ok &= snapshot (p, sig, 1000, 644, outDir.getChildFile ("editor_update_small.png"), showUpdate);
        check (ok && p.presets.getActiveSlot() == 1,
               "editor opens and renders at three sizes, with presets, in slot B, in low latency and with the Update button");
    }

    std::printf ("\n%s (%d failure%s)\n", failures == 0 ? "ALL TESTS PASSED" : "SOME TESTS FAILED", failures, failures == 1 ? "" : "s");
    return failures == 0 ? 0 : 1;
}
