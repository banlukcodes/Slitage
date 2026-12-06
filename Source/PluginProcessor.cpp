#include "PluginProcessor.h"

#include "PluginEditor.h"

namespace
{
    const juce::Identifier extraTag ("SLITAGE_EXTRA");
    const juce::Identifier settingsTag ("SLITAGE_SETTINGS");
}

SlitageAudioProcessor::SlitageAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "SLITAGE", slitage::params::createLayout())
{
    p.init (apvts);
    bypassParam = dynamic_cast<juce::AudioParameterBool*> (apvts.getParameter (slitage::params::bypass));
    calibration.store (getDefaultCalibration());

    // Cheap when there is nothing to move: it only looks for the old folder.
    moveHostPresetsToNewMakerName (juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile ("Library/Audio/Presets"));
}

void SlitageAudioProcessor::moveHostPresetsToNewMakerName (const juce::File& presetsFolder)
{
    const auto oldMaker = presetsFolder.getChildFile ("Lindra Audio");
    const auto oldFolder = oldMaker.getChildFile ("Slitage");

    if (! oldFolder.isDirectory())
        return;

    const auto newFolder = presetsFolder.getChildFile ("Kompass").getChildFile ("Slitage");

    if (! newFolder.createDirectory())
        return;

    for (const auto& item : oldFolder.findChildFiles (juce::File::findFilesAndDirectories, false))
        if (const auto target = newFolder.getChildFile (item.getFileName()); ! target.exists())
            item.moveFileTo (target);

    // A folder only goes if it is empty now, so a taken name or another plug-in's presets keep theirs.
    oldFolder.deleteFile();
    oldMaker.deleteFile();
}

//==============================================================================
const std::vector<double>& SlitageAudioProcessor::calibrationChoices()
{
    static const std::vector<double> choices { -24.0, -22.0, -20.0, -18.0, -16.0, -14.0, -12.0, -10.0, -8.0 };
    return choices;
}

double SlitageAudioProcessor::nearestCalibration (double dbfs)
{
    const auto& choices = calibrationChoices();

    if (! std::isfinite (dbfs))
        return slitage::dsp::alignmentRmsDbfs;

    return *std::min_element (choices.begin(), choices.end(),
                              [dbfs] (double a, double b) { return std::abs (a - dbfs) < std::abs (b - dbfs); });
}

void SlitageAudioProcessor::setCalibration (double dbfs)
{
    // The engine smooths the change, so it is safe while playing.
    calibration.store (nearestCalibration (dbfs));
}

juce::File SlitageAudioProcessor::getSettingsFile()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
               .getChildFile ("Application Support").getChildFile ("Kompass").getChildFile ("Slitage").getChildFile ("Settings.xml");
}

juce::File SlitageAudioProcessor::getOldSettingsFile()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
               .getChildFile ("Application Support").getChildFile ("Lindra Audio").getChildFile ("Slitage").getChildFile ("Settings.xml");
}

double SlitageAudioProcessor::getDefaultCalibration()
{
    // A default saved while the maker was called Lindra Audio counts until a new one is saved.
    const auto file = getSettingsFile().existsAsFile() ? getSettingsFile() : getOldSettingsFile();

    if (auto xml = juce::XmlDocument::parse (file); xml != nullptr && xml->hasTagName (settingsTag.toString()))
        return nearestCalibration (xml->getDoubleAttribute ("calibration", slitage::dsp::alignmentRmsDbfs));

    return slitage::dsp::alignmentRmsDbfs;
}

bool SlitageAudioProcessor::setDefaultCalibration (double dbfs)
{
    const auto file = getSettingsFile();
    std::unique_ptr<juce::XmlElement> xml = juce::XmlDocument::parse (file);

    if (xml == nullptr || ! xml->hasTagName (settingsTag.toString()))
        xml = std::make_unique<juce::XmlElement> (settingsTag);

    xml->setAttribute ("calibration", nearestCalibration (dbfs));
    return file.getParentDirectory().createDirectory() && xml->writeTo (file);
}

//==============================================================================
bool SlitageAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in = layouts.getMainInputChannelSet();
    const auto out = layouts.getMainOutputChannelSet();
    return in == out && (in == juce::AudioChannelSet::mono() || in == juce::AudioChannelSet::stereo());
}

void SlitageAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    preparedSampleRate = sampleRate;
    preparedChannels = juce::jlimit (1, 2, getMainBusNumInputChannels());

    auto e = p.read();
    e.bypass = p.bypass->load() > 0.5f;
    e.lowLatency = isLowLatency();
    e.calibrationDbfs = getCalibration();
    engine.setParams (e);
    engine.prepare (sampleRate, juce::jlimit (64, 4096, samplesPerBlock), preparedChannels);
    latencyByMode[0].store (engine.getLatencySamplesFor (false));
    latencyByMode[1].store (engine.getLatencySamplesFor (true));
    setLatencySamples (engine.getLatencySamples());
    prepared = true;
}

void SlitageAudioProcessor::setLowLatency (bool low)
{
    if (lowLatency.exchange (low) == low)
        return;

    // The host is told at once; the engine follows at its next block, muted while it switches.
    if (prepared)
        setLatencySamples (latencyByMode[low ? 1 : 0].load());
}

void SlitageAudioProcessor::releaseResources()
{
    if (prepared)
        engine.reset();
}

double SlitageAudioProcessor::getCurrentLatencyMs() const noexcept
{
    return preparedSampleRate > 0.0 ? 1000.0 * getLatencySamples() / preparedSampleRate : 0.0;
}

//==============================================================================
void SlitageAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    process (buffer, false);
}

void SlitageAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    // Keep the latency constant while the host bypasses us, so nothing jumps in time.
    process (buffer, true);
}

void SlitageAudioProcessor::process (juce::AudioBuffer<float>& buffer, bool forceBypass)
{
    juce::ScopedNoDenormals noDenormals;
    const int numSamples = buffer.getNumSamples();

    for (int ch = getTotalNumInputChannels(); ch < getTotalNumOutputChannels(); ++ch)
        buffer.clear (ch, 0, numSamples);

    auto mainBus = getBusBuffer (buffer, true, 0);
    const int numMain = juce::jmin (mainBus.getNumChannels(), 2);

    if (! prepared || numMain == 0 || numSamples == 0 || numMain > preparedChannels)
        return;   // layout changed without prepareToPlay: pass the audio through untouched

    auto e = p.read();
    e.bypass = forceBypass || p.bypass->load() > 0.5f;
    e.lowLatency = isLowLatency();
    e.calibrationDbfs = getCalibration();
    engine.setParams (e);

    float* io[2] = { mainBus.getWritePointer (0), mainBus.getWritePointer (numMain > 1 ? 1 : 0) };
    engine.process (io, numMain, numSamples);
}

//==============================================================================
juce::AudioProcessorParameter* SlitageAudioProcessor::getBypassParameter() const
{
    return bypassParam;
}

juce::AudioProcessorEditor* SlitageAudioProcessor::createEditor()
{
    return new SlitageAudioProcessorEditor (*this);
}

void SlitageAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    state.removeChild (state.getChildWithName (extraTag), nullptr);

    juce::ValueTree extra (extraTag);
    extra.setProperty ("version", slitage::params::versionString, nullptr);
    extra.setProperty ("editorWidth", editorWidth, nullptr);
    extra.setProperty ("editorHeight", editorHeight, nullptr);
    extra.setProperty ("lowLatency", isLowLatency(), nullptr);
    extra.setProperty ("calibration", getCalibration(), nullptr);
    presets.writeState (extra);
    state.appendChild (extra, nullptr);

    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, destData);
}

void SlitageAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    auto xml = getXmlFromBinary (data, sizeInBytes);

    if (xml == nullptr || ! xml->hasTagName (apvts.state.getType()))
        return;

    auto tree = juce::ValueTree::fromXml (*xml);
    auto extra = tree.getChildWithName (extraTag);

    // A session of Slitage 1.x: its signal chain had three sections, and its tube and tape speed are gone
    if (! extra.isValid() || extra.getProperty ("version", "1.0.0").toString().getIntValue() < 2)
    {
        slitage::PresetManager::upgradeFromVersion1 (tree);

        for (auto slot : extra)
            if (slot.hasType ("ABSLOT") && slot.getNumChildren() > 0)
            {
                auto values = slot.getChild (0);
                slitage::PresetManager::upgradeFromVersion1 (values);
            }
    }

    if (extra.isValid())
    {
        editorWidth = juce::jlimit (980, 2400, (int) extra.getProperty ("editorWidth", editorWidth));
        editorHeight = juce::jlimit (640, 1500, (int) extra.getProperty ("editorHeight", editorHeight));
        tree.removeChild (extra, nullptr);
    }

    setLowLatency (extra.isValid() && (bool) extra.getProperty ("lowLatency", false));

    // A session from before calibration existed was made at -18 dBFS, whatever the default is now.
    setCalibration (extra.isValid() ? (double) extra.getProperty ("calibration", slitage::dsp::alignmentRmsDbfs)
                                    : slitage::dsp::alignmentRmsDbfs);

    apvts.replaceState (tree);

    if (extra.isValid())
        presets.readState (extra);
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new SlitageAudioProcessor();
}
