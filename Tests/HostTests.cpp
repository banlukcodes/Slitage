// Loads the installed Slitage AU and VST3 the same way a DAW does and checks that they behave:
// instantiation, latency, processing, loudness matching, bypass, parameters, state and the editor.
//
//   SlitageHostTests

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>

#include <cmath>
#include <cstdio>

namespace
{
int failures = 0;

void check (bool ok, const juce::String& what)
{
    std::printf ("  [%s] %s\n", ok ? "PASS" : "FAIL", what.toRawUTF8());

    if (! ok)
        ++failures;
}

juce::AudioProcessorParameter* findParameter (juce::AudioPluginInstance& plugin, const juce::String& name)
{
    for (auto* p : plugin.getParameters())
        if (p->getName (64) == name)
            return p;

    return nullptr;
}

/** Runs a 1 kHz sine at -18 dBFS RMS through the plug-in; returns the output RMS (dBFS) of the second half. */
double sineLevelDb (juce::AudioPluginInstance& plugin, double fs, int block, bool& finite)
{
    const int numChannels = juce::jmax (plugin.getTotalNumInputChannels(), plugin.getTotalNumOutputChannels(), 2);
    juce::AudioBuffer<float> buffer (numChannels, block);
    juce::MidiBuffer midi;
    const double amp = std::pow (10.0, -18.0 / 20.0) * std::sqrt (2.0);
    const int total = (int) fs * 3;
    double sum = 0.0;
    int count = 0;

    for (int pos = 0; pos + block <= total; pos += block)
    {
        buffer.clear();

        for (int i = 0; i < block; ++i)
        {
            const float x = (float) (amp * std::sin (2.0 * juce::MathConstants<double>::pi * 1000.0 * (pos + i) / fs));
            buffer.setSample (0, i, x);
            buffer.setSample (1, i, x);
        }

        plugin.processBlock (buffer, midi);

        for (int i = 0; i < block; ++i)
        {
            const float y = buffer.getSample (0, i);
            finite &= std::isfinite (y);

            if (pos >= total / 2)
            {
                sum += (double) y * y;
                ++count;
            }
        }
    }

    return 10.0 * std::log10 (sum / juce::jmax (1, count) + 1.0e-30);
}

int testInstance (juce::AudioPluginFormatManager& fm, const juce::PluginDescription& desc)
{
    const double fs = 48000.0;
    const int block = 512;
    juce::String error;
    auto plugin = fm.createPluginInstance (desc, fs, block, error);
    check (plugin != nullptr, desc.pluginFormatName + ": instantiated " + desc.name + (error.isNotEmpty() ? " (" + error + ")" : juce::String()));

    if (plugin == nullptr)
        return -1;

    plugin->setPlayConfigDetails (2, 2, fs, block);
    plugin->prepareToPlay (fs, block);
    const int latency = plugin->getLatencySamples();
    check (latency > 0, desc.pluginFormatName + ": reports latency " + juce::String (latency) + " samples ("
                            + juce::String (1000.0 * latency / fs, 1) + " ms)");
    check (plugin->getParameters().size() >= 26, desc.pluginFormatName + ": " + juce::String (plugin->getParameters().size()) + " parameters visible to the host");

    bool finite = true;
    const double level = sineLevelDb (*plugin, fs, block, finite);
    check (finite, desc.pluginFormatName + ": output is finite");
    check (std::abs (level + 18.0) < 1.0, desc.pluginFormatName + ": a 0 VU tone keeps its level through the default setting ("
                                             + juce::String (level, 2) + " dBFS RMS)");

    // Bypass through the plug-in's own parameter: an impulse comes out exactly `latency` samples later.
    if (auto* bypass = plugin->getBypassParameter())
    {
        bypass->setValue (1.0f);
        bool f = true;
        sineLevelDb (*plugin, fs, block, f);   // let the bypass fade settle

        const int length = latency + 4 * block;
        juce::AudioBuffer<float> buffer (juce::jmax (2, plugin->getTotalNumInputChannels()), block);
        juce::MidiBuffer midi;
        std::vector<float> out ((size_t) length);

        for (int pos = 0; pos < length; pos += block)
        {
            buffer.clear();

            if (pos == 0)
            {
                buffer.setSample (0, 100, 1.0f);
                buffer.setSample (1, 100, 1.0f);
            }

            plugin->processBlock (buffer, midi);

            for (int i = 0; i < block && pos + i < length; ++i)
                out[(size_t) (pos + i)] = buffer.getSample (0, i);
        }

        // The tail of the 1 kHz tone is still in the delay line; only the impulse position matters here.
        const float atLatency = out[(size_t) (100 + latency)];
        check (std::abs (atLatency - 1.0f) < 0.02f, desc.pluginFormatName + ": bypass keeps the latency (impulse "
                                                        + juce::String (atLatency, 3) + " at " + juce::String (latency) + " samples)");
        bypass->setValue (0.0f);
    }
    else
    {
        check (false, desc.pluginFormatName + ": bypass parameter exposed");
    }

    // Parameters reachable by name, as a DAW's automation lanes show them
    bool named = true;

    for (const char* n : { "Input", "Output", "Mix", "Signal Chain", "Cassette On", "Tape Type", "Deck", "Rec Level", "Bias", "Wow",
                           "Flutter", "Wear", "Azimuth", "Hiss", "Generation", "Codec On", "Bitrate", "Block Size", "Packet Loss",
                           "Jitter", "Hear Removed" })
        named &= findParameter (*plugin, n) != nullptr;

    check (named, desc.pluginFormatName + ": parameters carry their names");

    // State round trip through the host interface
    if (auto* drive = findParameter (*plugin, "Rec Level"))
        drive->setValue (0.8f);

    juce::MemoryBlock state;
    plugin->getStateInformation (state);
    auto second = fm.createPluginInstance (desc, fs, block, error);

    if (second != nullptr)
    {
        second->setStateInformation (state.getData(), (int) state.getSize());
        bool same = true;

        for (int i = 0; i < plugin->getParameters().size(); ++i)
            same &= std::abs (plugin->getParameters()[i]->getValue() - second->getParameters()[i]->getValue()) < 1.0e-5f;

        check (same, desc.pluginFormatName + ": state restores in a new instance");
    }

    // Editor
    if (plugin->hasEditor())
    {
        std::unique_ptr<juce::AudioProcessorEditor> editor (plugin->createEditorAndMakeActive());
        check (editor != nullptr && editor->getWidth() > 500, desc.pluginFormatName + ": editor opens ("
                                                              + juce::String (editor != nullptr ? editor->getWidth() : 0) + " x "
                                                              + juce::String (editor != nullptr ? editor->getHeight() : 0) + ")");
        editor.reset();
    }

    plugin->releaseResources();
    return latency;
}
} // namespace

int main()
{
    juce::ScopedJuceInitialiser_GUI gui;
    juce::AudioPluginFormatManager fm;
    juce::addDefaultFormatsToManager (fm);

    std::printf ("Slitage host tests\n\n");
    const auto home = juce::File::getSpecialLocation (juce::File::userHomeDirectory);
    std::vector<int> latencies;

    for (auto* format : fm.getFormats())
    {
        juce::OwnedArray<juce::PluginDescription> found;
        const auto name = format->getName();

        if (name == "VST3")
            format->findAllTypesForFile (found, home.getChildFile ("Library/Audio/Plug-Ins/VST3/Slitage.vst3").getFullPathName());
        else if (name == "AudioUnit")
            format->findAllTypesForFile (found, "AudioUnit:Effects/aufx,Sltg,Lnda");
        else
            continue;

        check (! found.isEmpty(), name + ": plug-in found");

        for (auto* d : found)
        {
            check (d->manufacturerName == "Kompass", name + ": listed under the maker " + d->manufacturerName.quoted());
            latencies.push_back (testInstance (fm, *d));
        }

        std::printf ("\n");
    }

    check (latencies.size() >= 2 && std::all_of (latencies.begin(), latencies.end(), [&] (int l) { return l == latencies.front() && l > 0; }),
           "AU and VST3 report the same latency");

    std::printf ("\n%s (%d failure%s)\n", failures == 0 ? "ALL TESTS PASSED" : "SOME TESTS FAILED", failures, failures == 1 ? "" : "s");
    return failures == 0 ? 0 : 1;
}
