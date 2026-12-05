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
    constexpr int cassetteVersion = 3;   // the cassette's own controls, 2.0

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
    const char* sectionNames[] = { "Cassette", "Codec" };

    for (const auto& order : dsp::chainOrders)
        names.add (juce::String (sectionNames[(int) order[0]]) + " > " + sectionNames[(int) order[1]]);

    return names;
}

juce::StringArray tapeTypeChoices()
{
    juce::StringArray names;

    for (int t = 0; t < dsp::numTapeTypes; ++t)
        names.add (dsp::tapeTypeSpec ((dsp::TapeType) t).name);

    return names;
}

juce::StringArray deckChoices()
{
    juce::StringArray names;

    for (int d = 0; d < dsp::numDecks; ++d)
        names.add (dsp::deckSpec ((dsp::Deck) d).name);

    return names;
}

juce::StringArray generationChoices()   { return { "1st", "2nd", "3rd", "4th", "5th" }; }
juce::StringArray blockChoices()        { return { "1.3 ms", "2.7 ms", "5.3 ms", "10.7 ms", "21.3 ms" }; }
juce::StringArray lossModeChoices()     { return { "Gap", "Repeat" }; }

float chainFromVersion1 (float oldIndex) noexcept
{
    // 1.x: tube > tape > codec, tape > tube > codec, codec > tube > tape, codec > tape > tube,
    // tube > codec > tape, tape > codec > tube
    constexpr int cassetteFirst = 0, codecFirst = 1;
    constexpr int map[] = { cassetteFirst, cassetteFirst, codecFirst, codecFirst, codecFirst, cassetteFirst };
    return (float) map[juce::jlimit (0, 5, juce::roundToInt (oldIndex))];
}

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

    // ---- emphasis around the cassette
    auto emphasisId = [] (const juce::String& s) { return juce::ParameterID { s, emphasisVersion }; };
    layout.add (std::make_unique<Float> (emphasisId (emphLow), "Emphasis Low", linearRange (-12.0f, 12.0f, 0.1), 0.0f, dbAttr (true)));
    layout.add (std::make_unique<Float> (emphasisId (emphLowFreq), "Emphasis Low Freq", logRange (30.0f, 500.0f, 1.0), 120.0f, hzAttr()));
    layout.add (std::make_unique<Float> (emphasisId (emphHigh), "Emphasis High", linearRange (-12.0f, 12.0f, 0.1), 0.0f, dbAttr (true)));
    layout.add (std::make_unique<Float> (emphasisId (emphHighFreq), "Emphasis High Freq", logRange (1000.0f, 12000.0f, 10.0), 4000.0f, hzAttr()));

    // ---- cassette
    auto cassetteId = [] (const juce::String& s) { return juce::ParameterID { s, cassetteVersion }; };
    layout.add (std::make_unique<Bool> (id (tapeOn), "Cassette On", true));
    layout.add (std::make_unique<Choice> (cassetteId (tapeType), "Tape Type", tapeTypeChoices(), (int) dsp::TapeType::typeI));
    layout.add (std::make_unique<Choice> (cassetteId (tapeDeck), "Deck", deckChoices(), (int) dsp::Deck::home));
    layout.add (std::make_unique<Float> (id (tapeDrive), "Rec Level", linearRange (-12.0f, 24.0f, 0.01), 0.0f, dbAttr (true)));
    layout.add (std::make_unique<Float> (id (tapeBias), "Bias", linearRange (-100.0f, 100.0f, 0.1), 0.0f, biasAttr()));
    layout.add (std::make_unique<Float> (id (tapeWow), "Wow", linearRange (0.0f, 100.0f, 0.1), 0.0f, pctAttr()));
    layout.add (std::make_unique<Float> (id (tapeFlutter), "Flutter", linearRange (0.0f, 100.0f, 0.1), 0.0f, pctAttr()));
    layout.add (std::make_unique<Float> (cassetteId (tapeWear), "Wear", linearRange (0.0f, 100.0f, 0.1), 0.0f, pctAttr()));
    layout.add (std::make_unique<Float> (cassetteId (tapeAzimuth), "Azimuth", linearRange (-30.0f, 30.0f, 0.1), 0.0f,
                                         FloatAttr().withLabel ("arcmin")
                                                    .withStringFromValueFunction ([] (float v, int) { return formatArcmin (v); })
                                                    .withValueFromStringFunction ([] (const juce::String& s) { return parseNumber (s); })));
    layout.add (std::make_unique<Float> (id (tapeNoise), "Hiss", linearRange (noiseOffDb, -40.0f, 0.1), defaultHissDb,
                                         FloatAttr().withLabel ("dBFS")
                                                    .withStringFromValueFunction ([] (float v, int) { return formatHiss (v); })
                                                    .withValueFromStringFunction ([] (const juce::String& s)
                                                    {
                                                        return s.trim().equalsIgnoreCase ("off") ? noiseOffDb : parseNumber (s);
                                                    })));
    layout.add (std::make_unique<Choice> (cassetteId (tapeGeneration), "Generation", generationChoices(), 0,
                                          juce::AudioParameterChoiceAttributes().withValueFromStringFunction ([] (const juce::String& s)
                                          {
                                              // "3", "3rd" or "3rd gen" (as the knob shows it): the third generation
                                              const auto names = generationChoices();

                                              if (const int i = names.indexOf (s.trim(), true); i >= 0)
                                                  return i;

                                              return hasNumber (s) ? juce::jlimit (0, names.size() - 1, juce::roundToInt (parseNumber (s)) - 1) : 0;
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
    tapeOn = get (params::tapeOn);           tapeType = get (params::tapeType);
    tapeDeck = get (params::tapeDeck);       tapeDrive = get (params::tapeDrive);
    tapeBias = get (params::tapeBias);       tapeWow = get (params::tapeWow);
    tapeFlutter = get (params::tapeFlutter); tapeWear = get (params::tapeWear);
    tapeAzimuth = get (params::tapeAzimuth); tapeNoise = get (params::tapeNoise);
    tapeGeneration = get (params::tapeGeneration);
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

    e.tapeOn = on (tapeOn);
    e.tape.type = (dsp::TapeType) idx (tapeType, dsp::numTapeTypes);
    e.tape.deck = (dsp::Deck) idx (tapeDeck, dsp::numDecks);
    e.tape.driveDb = val (tapeDrive);
    e.tape.bias = val (tapeBias) * 0.01;
    e.tape.wow = val (tapeWow) * 0.01;
    e.tape.flutter = val (tapeFlutter) * 0.01;
    e.tape.wear = val (tapeWear) * 0.01;
    e.tape.azimuthArcmin = val (tapeAzimuth);
    e.tape.hissDb = val (tapeNoise) <= noiseOffDb + 0.5 ? -120.0 : val (tapeNoise);
    e.tape.generations = idx (tapeGeneration, dsp::TapeStage::maxGenerations) + 1;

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

namespace
{
    /** A value to a tenth, without the decimal when it is whole: "6", "-2.5". */
    juce::String tenths (float v)
    {
        const float t = std::round (v * 10.0f) / 10.0f;
        return std::abs (t - std::round (t)) < 0.05f ? juce::String (juce::roundToInt (t)) : juce::String (t, 1);
    }
}

juce::String formatArcmin (float arcmin)
{
    return (std::round (arcmin * 10.0f) > 0.0f ? "+" : "") + tenths (arcmin) + juce::String::fromUTF8 ("\xe2\x80\xb2");
}

juce::String formatHiss (float dbfs)
{
    return dbfs <= noiseOffDb + 0.5f ? juce::String ("Off") : tenths (dbfs) + " dBFS";
}
} // namespace slitage::params
