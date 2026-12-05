#include "Parameters.h"

namespace slitage::params
{
namespace
{
    using Float = juce::AudioParameterFloat;
    using Choice = juce::AudioParameterChoice;
    using Bool = juce::AudioParameterBool;
    using FloatAttr = juce::AudioParameterFloatAttributes;

    constexpr int version = 1;
    constexpr int emphasisVersion = 2;   // added after the first parameters (hosts keep the order of the older ones)

    /** Snaps a value to a whole number of decimal steps from zero. It is worked out in double precision
        and rounded to float once, so 0 dB stays exactly 0 dB (a gain of exactly 1) and 6 dB exactly 6 dB.
        JUCE's own snapping, start + interval * n in float, may be fused into one multiply-add by the
        compiler; 0 dB then comes out as -0.000000536 dB, and "every section off" is no longer bit exact. */
    float snapToStep (float start, float end, float v, double step) noexcept
    {
        return juce::jlimit (start, end, (float) (std::round ((double) v / step) * step));
    }

    /** Linear range with a decimal step (see snapToStep). */
    juce::NormalisableRange<float> linearRange (float minValue, float maxValue, double step)
    {
        auto snap = [step] (float start, float end, float v)   { return snapToStep (start, end, v, step); };

        return { minValue, maxValue,
                 [snap] (float start, float end, float t)   { return snap (start, end, (float) (start + ((double) end - start) * t)); },
                 [] (float start, float end, float v)       { return (float) (((double) v - start) / ((double) end - start)); },
                 snap };
    }

    /** Logarithmic range. Values are snapped to `precision` so that a value always survives
        a round trip through the normalised 0..1 range exactly (hosts check this). */
    juce::NormalisableRange<float> logRange (float minValue, float maxValue, double precision)
    {
        auto snap = [precision] (float start, float end, float v)   { return snapToStep (start, end, v, precision); };

        return { minValue, maxValue,
                 [snap] (float start, float end, float t)   { return snap (start, end, start * std::pow (end / start, t)); },
                 [] (float start, float end, float v)       { return std::log (v / start) / std::log (end / start); },
                 snap };
    }

    FloatAttr dbAttr (bool sign)
    {
        return FloatAttr().withLabel ("dB")
                          .withStringFromValueFunction ([sign] (float v, int) { return formatDb (v, sign); })
                          .withValueFromStringFunction ([] (const juce::String& s) { return parseNumber (s); });
    }

    FloatAttr hzAttr()
    {
        return FloatAttr().withLabel ("Hz")
                          .withStringFromValueFunction ([] (float v, int) { return formatHz (v); })
                          .withValueFromStringFunction ([] (const juce::String& s) { return parseHz (s); });
    }

    FloatAttr pctAttr()
    {
        return FloatAttr().withLabel ("%")
                          .withStringFromValueFunction ([] (float v, int) { return formatPercent (v); })
                          .withValueFromStringFunction ([] (const juce::String& s) { return parseNumber (s); });
    }

    FloatAttr biasAttr()
    {
        // -100 % = cold / under-biased, +100 % = hot / over-biased
        return FloatAttr().withLabel ("%")
                          .withStringFromValueFunction ([] (float v, int)
                          {
                              const int r = juce::roundToInt (v);
                              return r == 0 ? juce::String ("0 %") : (r > 0 ? "+" : "") + juce::String (r) + " %";
                          })
                          .withValueFromStringFunction ([] (const juce::String& s) { return parseNumber (s); });
    }
}

juce::StringArray chainChoices()
{
    // One name per entry of dsp::chainOrders, in the same order
    juce::StringArray names;
    const char* sectionNames[] = { "Tube", "Tape", "Codec" };

    for (const auto& order : dsp::chainOrders)
        names.add (juce::String (sectionNames[(int) order[0]]) + " > " + sectionNames[(int) order[1]] + " > " + sectionNames[(int) order[2]]);

    return names;
}

juce::StringArray tubeTypeChoices()   { return { "12AX7", "12AT7", "12AU7", "6L6GC", "EL34" }; }
juce::StringArray tapeSpeedChoices()  { return { "1 7/8 ips", "3 3/4 ips", "7 1/2 ips", "15 ips", "30 ips" }; }
juce::StringArray blockChoices()      { return { "1.3 ms", "2.7 ms", "5.3 ms", "10.7 ms", "21.3 ms" }; }
juce::StringArray lossModeChoices()   { return { "Gap", "Repeat" }; }

juce::AudioProcessorValueTreeState::ParameterLayout createLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    auto id = [] (const juce::String& s) { return juce::ParameterID { s, version }; };

    // ---- global
    layout.add (std::make_unique<Float> (id (input), "Input", linearRange (-24.0f, 24.0f, 0.01), 0.0f, dbAttr (true)));
    layout.add (std::make_unique<Float> (id (output), "Output", linearRange (-24.0f, 24.0f, 0.01), 0.0f, dbAttr (true)));
    layout.add (std::make_unique<Float> (id (mix), "Mix", linearRange (0.0f, 100.0f, 0.1), 100.0f, pctAttr()));
    layout.add (std::make_unique<Bool> (id (bypass), "Bypass", false));
    layout.add (std::make_unique<Choice> (id (chain), "Signal Chain", chainChoices(), 0));

    // ---- emphasis around the tube and the tape
    auto emphasisId = [] (const juce::String& s) { return juce::ParameterID { s, emphasisVersion }; };
    layout.add (std::make_unique<Float> (emphasisId (emphLow), "Emphasis Low", linearRange (-12.0f, 12.0f, 0.1), 0.0f, dbAttr (true)));
    layout.add (std::make_unique<Float> (emphasisId (emphLowFreq), "Emphasis Low Freq", logRange (30.0f, 500.0f, 1.0), 120.0f, hzAttr()));
    layout.add (std::make_unique<Float> (emphasisId (emphHigh), "Emphasis High", linearRange (-12.0f, 12.0f, 0.1), 0.0f, dbAttr (true)));
    layout.add (std::make_unique<Float> (emphasisId (emphHighFreq), "Emphasis High Freq", logRange (1000.0f, 12000.0f, 10.0), 4000.0f, hzAttr()));

    // ---- tube
    layout.add (std::make_unique<Bool> (id (tubeOn), "Tube On", true));
    layout.add (std::make_unique<Choice> (id (tubeType), "Tube Type", tubeTypeChoices(), 0));
    layout.add (std::make_unique<Float> (id (tubeDrive), "Tube Drive", linearRange (-12.0f, 36.0f, 0.01), 6.0f, dbAttr (true)));
    layout.add (std::make_unique<Float> (id (tubeBias), "Tube Bias", linearRange (-100.0f, 100.0f, 0.1), 0.0f, biasAttr()));

    // ---- tape
    auto noiseRange = linearRange (noiseOffDb, -40.0f, 0.1);
    layout.add (std::make_unique<Bool> (id (tapeOn), "Tape On", true));
    layout.add (std::make_unique<Choice> (id (tapeSpeed), "Tape Speed", tapeSpeedChoices(), 3));
    layout.add (std::make_unique<Float> (id (tapeDrive), "Tape Drive", linearRange (-12.0f, 24.0f, 0.01), 0.0f, dbAttr (true)));
    layout.add (std::make_unique<Float> (id (tapeBias), "Tape Bias", linearRange (-100.0f, 100.0f, 0.1), 0.0f, biasAttr()));
    layout.add (std::make_unique<Float> (id (tapeWow), "Wow", linearRange (0.0f, 100.0f, 0.1), 0.0f, pctAttr()));
    layout.add (std::make_unique<Float> (id (tapeFlutter), "Flutter", linearRange (0.0f, 100.0f, 0.1), 0.0f, pctAttr()));
    layout.add (std::make_unique<Float> (id (tapeNoise), "Tape Noise", noiseRange, noiseOffDb,
                                         FloatAttr().withLabel ("dBFS")
                                                    .withStringFromValueFunction ([] (float v, int)
                                                    {
                                                        return v <= noiseOffDb + 0.5f ? juce::String ("Off") : juce::String (v, 1) + " dBFS";
                                                    })
                                                    .withValueFromStringFunction ([] (const juce::String& s)
                                                    {
                                                        return s.trim().equalsIgnoreCase ("off") ? noiseOffDb : parseNumber (s);
                                                    })));

    // ---- codec
    layout.add (std::make_unique<Bool> (id (codecOn), "Codec On", true));
    layout.add (std::make_unique<Float> (id (bitrate), "Bitrate", logRange (8.0f, 320.0f, 0.1), 128.0f,
                                         FloatAttr().withLabel ("kbit/s")
                                                    .withStringFromValueFunction ([] (float v, int) { return formatKbps (v); })
                                                    .withValueFromStringFunction ([] (const juce::String& s) { return parseKbps (s); })));
    layout.add (std::make_unique<Choice> (id (block), "Block Size", blockChoices(), dsp::numCodecBlocks - 1));
    layout.add (std::make_unique<Bool> (id (autoBandwidth), "Auto Bandwidth", true));
    layout.add (std::make_unique<Float> (id (bandwidth), "Bandwidth", logRange (1000.0f, 20000.0f, 1.0), 16000.0f, hzAttr()));
    layout.add (std::make_unique<Bool> (id (jointStereo), "Joint Stereo", true));
    layout.add (std::make_unique<Float> (id (jitter), "Jitter", linearRange (0.0f, 100.0f, 0.1), 0.0f, pctAttr()));
    layout.add (std::make_unique<Float> (id (packetLoss), "Packet Loss", linearRange (0.0f, 90.0f, 0.1), 0.0f, pctAttr()));
    layout.add (std::make_unique<Choice> (id (lossMode), "Loss Mode", lossModeChoices(), 0));
    layout.add (std::make_unique<Bool> (id (removed), "Hear Removed", false));

    return layout;
}

//==============================================================================
void Pointers::init (juce::AudioProcessorValueTreeState& s)
{
    auto get = [&s] (const juce::String& pid)
    {
        auto* p = s.getRawParameterValue (pid);
        jassert (p != nullptr);
        return p;
    };

    input = get (params::input);             output = get (params::output);
    mix = get (params::mix);                 bypass = get (params::bypass);
    chain = get (params::chain);
    emphLow = get (params::emphLow);         emphLowFreq = get (params::emphLowFreq);
    emphHigh = get (params::emphHigh);       emphHighFreq = get (params::emphHighFreq);
    tubeOn = get (params::tubeOn);           tubeType = get (params::tubeType);
    tubeDrive = get (params::tubeDrive);     tubeBias = get (params::tubeBias);
    tapeOn = get (params::tapeOn);           tapeSpeed = get (params::tapeSpeed);
    tapeDrive = get (params::tapeDrive);     tapeBias = get (params::tapeBias);
    tapeWow = get (params::tapeWow);         tapeFlutter = get (params::tapeFlutter);
    tapeNoise = get (params::tapeNoise);
    codecOn = get (params::codecOn);         bitrate = get (params::bitrate);
    block = get (params::block);             autoBandwidth = get (params::autoBandwidth);
    bandwidth = get (params::bandwidth);     jointStereo = get (params::jointStereo);
    jitter = get (params::jitter);           packetLoss = get (params::packetLoss);
    lossMode = get (params::lossMode);       removed = get (params::removed);
}

dsp::EngineParams Pointers::read() const noexcept
{
    auto on = [] (const std::atomic<float>* p) { return p->load (std::memory_order_relaxed) > 0.5f; };
    auto val = [] (const std::atomic<float>* p) { return (double) p->load (std::memory_order_relaxed); };
    auto idx = [] (const std::atomic<float>* p, int count) { return juce::jlimit (0, count - 1, juce::roundToInt (p->load (std::memory_order_relaxed))); };

    dsp::EngineParams e;
    e.inputDb = val (input);
    e.outputDb = val (output);
    e.mix = val (mix) * 0.01;
    e.bypass = on (bypass);
    e.chain = idx (chain, dsp::numChainOrders);

    e.emphasis.lowDb = val (emphLow);
    e.emphasis.lowHz = val (emphLowFreq);
    e.emphasis.highDb = val (emphHigh);
    e.emphasis.highHz = val (emphHighFreq);

    e.tubeOn = on (tubeOn);
    e.tube.type = (dsp::TubeType) idx (tubeType, dsp::numTubeTypes);
    e.tube.driveDb = val (tubeDrive);
    e.tube.bias = val (tubeBias) * 0.01;

    e.tapeOn = on (tapeOn);
    e.tape.speed = (dsp::TapeSpeed) idx (tapeSpeed, dsp::numTapeSpeeds);
    e.tape.driveDb = val (tapeDrive);
    e.tape.bias = val (tapeBias) * 0.01;
    e.tape.wow = val (tapeWow) * 0.01;
    e.tape.flutter = val (tapeFlutter) * 0.01;
    e.tape.hissDb = val (tapeNoise) <= noiseOffDb + 0.5 ? -120.0 : val (tapeNoise);

    e.codecOn = on (codecOn);
    e.codec.bitrateKbps = val (bitrate);
    e.codec.blockIndex = idx (block, dsp::numCodecBlocks);
    e.codec.autoBandwidth = on (autoBandwidth);
    e.codec.bandwidthHz = val (bandwidth);
    e.codec.jointStereo = on (jointStereo);
    e.codec.jitter = val (jitter) * 0.01;
    e.codec.packetLoss = val (packetLoss) * 0.01;
    e.codec.packetRepeat = idx (lossMode, 2) == 1;
    e.codec.listenRemoved = on (removed);
    return e;
}

//==============================================================================
juce::String numberIn (const juce::String& text)
{
    // A minus sign, an en dash or an em dash typed for minus; a decimal comma
    auto t = text.trim().toLowerCase();

    for (const juce::juce_wchar dash : { (juce::juce_wchar) 0x2212, (juce::juce_wchar) 0x2013, (juce::juce_wchar) 0x2014 })
        t = t.replaceCharacter (dash, '-');

    t = t.replaceCharacter (',', '.');

    // From the first sign or digit: the number, and what follows it
    const int start = t.indexOfAnyOf ("+-.0123456789");
    return start < 0 ? juce::String() : t.substring (start);
}

bool hasNumber (const juce::String& text)
{
    return numberIn (text).containsAnyOf ("0123456789");
}

float parseNumber (const juce::String& text)
{
    return numberIn (text).getFloatValue();
}

float parseHz (const juce::String& text)
{
    // "4k", "4 kHz", "4,5 kHz" and "4000" are all 4 or 4.5 kHz
    const auto t = numberIn (text);
    return t.getFloatValue() * (t.containsChar ('k') ? 1000.0f : 1.0f);
}

float parseKbps (const juce::String& text)
{
    // "128", "128k", "128 kbit/s" and "128 kbps" are kbit/s; a number in the thousands without a k is bit/s
    const auto t = numberIn (text);
    const float v = t.getFloatValue();
    return v >= 1000.0f && ! t.containsChar ('k') ? v / 1000.0f : v;
}

juce::String formatHz (float hz)
{
    if (hz >= 10000.0f) return juce::String (hz / 1000.0f, 1) + " kHz";
    if (hz >= 1000.0f)  return juce::String (hz / 1000.0f, 2) + " kHz";
    return juce::String (juce::roundToInt (hz)) + " Hz";
}

juce::String formatDb (float db, bool withSign)
{
    const auto s = juce::String (std::abs (db) < 0.005f ? 0.0f : db, 1);
    return (withSign && db >= 0.005f ? "+" : "") + s + " dB";
}

juce::String formatKbps (float kbps)
{
    return (kbps < 20.0f ? juce::String (kbps, 1) : juce::String (juce::roundToInt (kbps))) + " kbit/s";
}

juce::String formatPercent (float pct)
{
    return juce::String (juce::roundToInt (pct)) + " %";
}
} // namespace slitage::params
