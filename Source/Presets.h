#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>
#include <vector>

namespace slitage
{
/** Factory presets, user presets (XML files in ~/Music/Slitage/Presets) and A/B slots. */
class PresetManager : private juce::AudioProcessorParameter::Listener
{
public:
    struct Factory
    {
        juce::String name, category;
        std::vector<std::pair<juce::String, float>> values;   // real (denormalised) values
        juce::String description;                              // what it does, in one line (shown in the GUI)
    };

    explicit PresetManager (juce::AudioProcessorValueTreeState& state);
    ~PresetManager() override;

    static const std::vector<Factory>& factoryPresets();

    void resetToDefault();
    void loadFactoryPreset (int index);
    bool loadUserPreset (const juce::File& file);
    bool saveUserPreset (const juce::String& name);
    void step (int delta);

    juce::File getUserPresetFolder() const;
    juce::Array<juce::File> getUserPresetFiles() const;

    juce::String getCurrentName() const;

    /** The note of the current factory preset (empty for user presets). */
    juce::String getCurrentDescription() const;
    bool isModified() const noexcept        { return modified.load(); }

    // A/B comparison
    int getActiveSlot() const noexcept      { return activeSlot; }
    void selectSlot (int slot);
    void copyActiveToOther();

    // Saved with the plug-in state
    void writeState (juce::ValueTree& extra) const;
    void readState (const juce::ValueTree& extra);

    static bool isPresetParameter (const juce::String& paramID);

    /** Values saved by Slitage 1.x (a session, an A/B slot or a preset file): the Signal Chain is
        mapped to the order of the cassette and the codec, and the tube's controls and the tape speed,
        which are gone, are removed. */
    static void upgradeFromVersion1 (juce::ValueTree& values);

private:
    void parameterValueChanged (int, float) override;
    void parameterGestureChanged (int, bool) override {}

    juce::ValueTree capture() const;
    void apply (const juce::ValueTree& values);
    void applyFactoryValues (const Factory& preset);
    void setName (const juce::String& name, int listIndex);

    juce::AudioProcessorValueTreeState& state;
    juce::String currentName { "Default" };
    int currentIndex = 0;                       // position in factory + user list
    std::atomic<bool> modified { false };
    std::atomic<int> applying { 0 };
    juce::ValueTree slots[2];
    juce::String slotNames[2];
    int activeSlot = 0;
};
} // namespace slitage
