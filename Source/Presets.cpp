#include "Presets.h"

#include "Parameters.h"

namespace slitage
{
namespace
{
    const juce::Identifier presetTag ("SlitagePreset");
    const juce::Identifier paramTag ("PARAM");
    const juce::Identifier idAttr ("id");
    const juce::Identifier valueAttr ("value");
    const juce::Identifier nameAttr ("name");
    constexpr const char* presetExtension = ".slitagepreset";

    using V = std::vector<std::pair<juce::String, float>>;

    // Choice indices
    constexpr float typeI = 0, typeII = 1, typeIV = 2;
    constexpr float studio = 0, home = 1, portable = 2;
    constexpr float blk10 = 3;
    constexpr float codecFirst = 1;
    constexpr float repeat = 1;

    // The hiss of each tape, from the middle of its measured signal-to-noise ratios (dB(A) re the
    // reference level, without noise reduction): Type I 54 - 60, Type II 60 - 63 (and its 70 us replay
    // equalisation), Type IV 63 - 66. -72 dBFS is a ferric tape, the default.
    constexpr float hissII = -76, hissIV = -79;
}

const std::vector<PresetManager::Factory>& PresetManager::factoryPresets()
{
    using namespace params;
    static const std::vector<Factory> list
    {
        // ---- Starting points
        { "Default", "Starting Points", {}, "Ferric tape on a home deck, then a 128 kbit/s codec." },
        { "Cassette Only", "Starting Points", V { { codecOn, 0 } },
          "Ferric tape on a home deck: 30 Hz - 15 kHz and 0.06 % wow and flutter." },
        { "Codec Only", "Starting Points", V { { tapeOn, 0 } },
          "Perceptual coding at 128 kbit/s: long blocks and a 17 kHz bandwidth." },

        // ---- The cassette: tapes, decks, copies and faults
        { "Chrome on a Studio Deck", "Cassette", V { { codecOn, 0 }, { tapeType, typeII }, { tapeDeck, studio }, { tapeNoise, hissII } },
          "Type II tape on a three-head deck: 20 Hz - 20 kHz and 0.035 % wow and flutter." },
        { "Ferric Pushed", "Cassette", V { { codecOn, 0 }, { tapeDrive, 6 } },
          "Ferric tape 6 dB over the reference, past its 3 % distortion point at +4.6 dB." },
        { "Metal Headroom", "Cassette", V { { codecOn, 0 }, { tapeType, typeIV }, { tapeDeck, studio }, { tapeDrive, 8 }, { tapeNoise, hissIV } },
          "Metal tape 8 dB over the reference, still below its 3 % distortion point at +9.7 dB." },
        { "Portable Player", "Cassette", V { { codecOn, 0 }, { tapeDeck, portable } },
          "A personal player: 40 Hz - 11 kHz and 0.3 % wow and flutter." },
        { "Third Generation", "Cassette", V { { codecOn, 0 }, { tapeGeneration, 2 } },
          "Copied twice on a home deck: about 9 dB less at 15 kHz and 3.5 dB more hiss." },
        { "Head Out of Line", "Cassette", V { { codecOn, 0 }, { tapeAzimuth, 12 } },
          "The replay head turned 12 arcmin: about 3 dB less at 10 kHz, a notch near 7.6 kHz in mono." },
        { "Worn Tape", "Cassette", V { { codecOn, 0 }, { tapeWear, 60 } },
          "A worn tape: the treble dulls and short dropouts come and go." },

        // ---- Drums
        // Blends use the studio deck: the speed variations of the others against the original comb
        { "Drum Bus Cassette", "Drums", V { { codecOn, 0 }, { tapeType, typeII }, { tapeDeck, studio }, { tapeDrive, 6 },
                                           { tapeNoise, hissII }, { mix, 70 } },
          "Chrome tape 6 dB over the reference on a three-head deck, blended at 70 %." },
        { "Drum Room Squash", "Drums", V { { codecOn, 0 }, { tapeDrive, 14 }, { tapeBias, -30 } },
          "Ferric tape 14 dB over the reference and under-biased: the hits flatten." },
        { "Kick Into Tape", "Drums", V { { codecOn, 0 }, { emphLow, 6 }, { emphLowFreq, 100 }, { tapeDrive, 4 } },
          "6 dB more low end into the tape and 6 dB less after it: the kick saturates first." },
        { "Dusty Break", "Drums", V { { tapeDeck, portable }, { tapeDrive, 6 }, { tapeWear, 30 }, { tapeNoise, -66 }, { bitrate, 96 } },
          "A worn cassette on a personal player, then a 96 kbit/s file: a sampled break." },

        // ---- Bass
        { "Bass Cassette", "Bass", V { { codecOn, 0 }, { tapeType, typeII }, { tapeDrive, 4 }, { tapeNoise, hissII } },
          "Chrome tape 4 dB over the reference: the head bump around 70 Hz and rounded peaks." },
        { "Bass Grit Blend", "Bass", V { { codecOn, 0 }, { tapeDeck, studio }, { tapeDrive, 16 }, { tapeBias, -40 }, { mix, 50 } },
          "Ferric tape 16 dB over the reference and under-biased, blended at 50 %." },

        // ---- Vocals
        { "Vocal Chrome", "Vocals", V { { codecOn, 0 }, { tapeType, typeII }, { tapeDeck, studio }, { tapeDrive, 3 }, { tapeNoise, hissII } },
          "Chrome tape 3 dB over the reference on a three-head deck: softer peaks, little hiss." },
        { "Sibilance Into Tape", "Vocals", V { { codecOn, 0 }, { tapeType, typeII }, { tapeDeck, studio }, { emphHigh, 6 }, { emphHighFreq, 4000 },
                                             { tapeDrive, 2 }, { tapeNoise, hissII } },
          "6 dB more treble into the tape and 6 dB less after it: the sibilants saturate first." },
        { "Answering Machine", "Vocals", V { { codecOn, 0 }, { tapeDeck, portable }, { tapeDrive, 8 }, { tapeWear, 20 }, { tapeNoise, -62 } },
          "A personal player recorded 8 dB hot: 40 Hz - 11 kHz, hiss and wow." },

        // ---- Keys and guitars
        { "Electric Piano Wobble", "Keys and Guitars", V { { codecOn, 0 }, { tapeWow, 20 }, { tapeFlutter, 10 } },
          "A slow wobble on top of the home deck's own speed variations." },
        { "Pad Drift", "Keys and Guitars", V { { codecOn, 0 }, { tapeType, typeII }, { tapeWow, 40 }, { tapeFlutter, 5 }, { tapeNoise, hissII } },
          "Slow pitch drift for pads and sustained chords." },
        { "Clean Guitar Tape", "Keys and Guitars", V { { codecOn, 0 }, { tapeType, typeII }, { tapeDrive, 5 }, { tapeFlutter, 8 },
                                                       { tapeNoise, hissII } },
          "Chrome tape 5 dB over the reference with a little flutter, for clean parts." },

        // ---- Mix bus and master
        { "Mix Bus Chrome", "Mix Bus and Master", V { { codecOn, 0 }, { tapeType, typeII }, { tapeDeck, studio }, { tapeDrive, 2 },
                                                      { tapeNoise, -80 } },
          "Chrome tape on a three-head deck at a moderate level, with little hiss." },
        { "Master to Metal", "Mix Bus and Master", V { { codecOn, 0 }, { tapeType, typeIV }, { tapeDeck, studio }, { tapeDrive, 4 },
                                                       { tapeNoise, -82 } },
          "Metal tape on a three-head deck: the most headroom of the three types." },

        // ---- Lo-fi and texture
        { "Worn Cassette", "Lo-Fi and Texture", V { { codecOn, 0 }, { tapeDeck, portable }, { tapeDrive, 6 }, { tapeBias, -30 }, { tapeWow, 25 },
                                                    { tapeFlutter, 30 }, { tapeWear, 50 }, { tapeNoise, -62 } },
          "A worn ferric tape on a personal player: dull treble, warble and hiss." },
        { "MP3 Dubbed to Cassette", "Lo-Fi and Texture", V { { chain, codecFirst }, { bitrate, 48 }, { tapeDrive, 4 }, { tapeWow, 15 },
                                                             { tapeFlutter, 20 }, { tapeNoise, -64 } },
          "A 48 kbit/s file, 7.5 kHz wide, dubbed to a ferric cassette." },
        { "Old MP3", "Lo-Fi and Texture", V { { tapeOn, 0 }, { bitrate, 96 } },
          "96 kbit/s: a 15 kHz bandwidth and a slightly swirly treble." },
        { "Internet Radio 2003", "Lo-Fi and Texture", V { { tapeOn, 0 }, { bitrate, 48 } },
          "48 kbit/s stream: 7.5 kHz bandwidth, watery cymbals." },
        { "Tape Warble", "Lo-Fi and Texture", V { { codecOn, 0 }, { tapeDeck, portable }, { tapeWow, 60 }, { tapeFlutter, 40 } },
          "Strong speed variations: the pitch drifts slowly and roughens quickly." },
        // Each copy is aligned for a clean tone, but takes the last one's rounded peaks: after five passes the
        // reference tone is 0.2 dB louder, which the output takes back
        { "Fifth Generation", "Lo-Fi and Texture", V { { codecOn, 0 }, { tapeGeneration, 4 }, { tapeWear, 20 }, { output, -0.2f } },
          "Copied four times on a home deck: each copy takes treble and adds hiss and wow." },
        { "Lo-Fi Parallel", "Lo-Fi and Texture", V { { tapeDeck, studio }, { tapeDrive, 12 }, { bitrate, 24 }, { mix, 35 } },
          "Ferric tape 12 dB hot and a 24 kbit/s codec, blended under the original." },
        // At 8 kbit/s the codec is starved: of a steady tone it keeps 7 to 10 dB less, by where the tone
        // falls in the frames, 8.3 dB on average, which the output makes up
        { "Underwater Robot", "Lo-Fi and Texture", V { { tapeOn, 0 }, { bitrate, 8 }, { output, 8.32f } },
          "8 kbit/s: only the strongest partials survive." },

        // ---- Network
        { "Phone Call", "Network", V { { tapeOn, 0 }, { bitrate, 16 }, { block, blk10 }, { jitter, 20 } },
          "16 kbit/s, 3.7 kHz wide, short blocks and jitter: a voice on a bad line." },
        { "Video Call Dropouts", "Network", V { { tapeOn, 0 }, { bitrate, 48 }, { block, blk10 }, { packetLoss, 8 },
                                                { lossMode, repeat }, { jitter, 30 } },
          "Lost packets concealed by repeating the last one: the typical stutter." },
        { "Bad Connection", "Network", V { { tapeOn, 0 }, { bitrate, 32 }, { packetLoss, 20 }, { jitter, 60 } },
          "Every fifth packet lost, with gaps." },
        { "Call Taped Off the Line", "Network", V { { chain, codecFirst }, { bitrate, 16 }, { block, blk10 }, { tapeDeck, portable },
                                                    { tapeDrive, 6 }, { tapeNoise, -64 } },
          "A 16 kbit/s call recorded on a personal player." },
    };

    juce::ignoreUnused (typeI, home);
    return list;
}

//==============================================================================
PresetManager::PresetManager (juce::AudioProcessorValueTreeState& s) : state (s)
{
    for (auto* p : state.processor.getParameters())
        p->addListener (this);

    slots[0] = capture();
    slots[1] = capture();
    slotNames[0] = slotNames[1] = currentName;
}

PresetManager::~PresetManager()
{
    for (auto* p : state.processor.getParameters())
        p->removeListener (this);
}

bool PresetManager::isPresetParameter (const juce::String& paramID)
{
    return paramID != params::bypass;
}

void PresetManager::upgradeFromVersion1 (juce::ValueTree& values)
{
    const juce::StringArray removed { "tube_on", "tube_type", "tube_drive", "tube_bias", "tape_speed" };

    for (int i = values.getNumChildren(); --i >= 0;)
    {
        auto child = values.getChild (i);

        if (! child.hasType (paramTag))
            continue;

        const auto pid = child.getProperty (idAttr).toString();

        if (removed.contains (pid))
            values.removeChild (i, nullptr);
        else if (pid == params::chain)
            child.setProperty (valueAttr, params::chainFromVersion1 ((float) child.getProperty (valueAttr)), nullptr);
    }
}

void PresetManager::parameterValueChanged (int, float)
{
    if (applying.load() == 0)
        modified = true;
}

juce::ValueTree PresetManager::capture() const
{
    juce::ValueTree t (presetTag);

    for (auto* p : state.processor.getParameters())
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (p))
            if (isPresetParameter (rp->getParameterID()))
                t.appendChild (juce::ValueTree (paramTag, { { idAttr, rp->getParameterID() },
                                                            { valueAttr, rp->convertFrom0to1 (rp->getValue()) } }), nullptr);

    return t;
}

void PresetManager::apply (const juce::ValueTree& values)
{
    ++applying;

    for (auto* p : state.processor.getParameters())
    {
        auto* rp = dynamic_cast<juce::RangedAudioParameter*> (p);

        if (rp == nullptr || ! isPresetParameter (rp->getParameterID()))
            continue;

        const auto child = values.getChildWithProperty (idAttr, rp->getParameterID());
        const float normalised = child.isValid() ? rp->convertTo0to1 ((float) child.getProperty (valueAttr))
                                                 : rp->getDefaultValue();

        if (std::abs (normalised - rp->getValue()) > 1.0e-6f)
        {
            rp->beginChangeGesture();
            rp->setValueNotifyingHost (normalised);
            rp->endChangeGesture();
        }
    }

    --applying;
    modified = false;
}

void PresetManager::applyFactoryValues (const Factory& preset)
{
    juce::ValueTree t (presetTag);

    for (const auto& [pid, value] : preset.values)
        t.appendChild (juce::ValueTree (paramTag, { { idAttr, pid }, { valueAttr, value } }), nullptr);

    apply (t);
}

void PresetManager::setName (const juce::String& name, int listIndex)
{
    currentName = name;
    currentIndex = listIndex;
    slotNames[activeSlot] = name;
    modified = false;
}

void PresetManager::resetToDefault()
{
    applyFactoryValues (factoryPresets().front());
    setName ("Default", 0);
}

void PresetManager::loadFactoryPreset (int index)
{
    const auto& list = factoryPresets();

    if (! juce::isPositiveAndBelow (index, (int) list.size()))
        return;

    applyFactoryValues (list[(size_t) index]);
    setName (list[(size_t) index].name, index);
}

juce::File PresetManager::getUserPresetFolder() const
{
    return juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("Slitage").getChildFile ("Presets");
}

juce::Array<juce::File> PresetManager::getUserPresetFiles() const
{
    auto files = getUserPresetFolder().findChildFiles (juce::File::findFiles, false, juce::String ("*") + presetExtension);
    files.sort();
    return files;
}

bool PresetManager::loadUserPreset (const juce::File& file)
{
    auto xml = juce::XmlDocument::parse (file);

    if (xml == nullptr || ! xml->hasTagName (presetTag.toString()))
        return false;

    auto values = juce::ValueTree::fromXml (*xml);

    if ((int) values.getProperty ("version", 1) < 2)
        upgradeFromVersion1 (values);

    apply (values);
    const auto files = getUserPresetFiles();
    setName (file.getFileNameWithoutExtension(), (int) factoryPresets().size() + juce::jmax (0, files.indexOf (file)));
    return true;
}

bool PresetManager::saveUserPreset (const juce::String& rawName)
{
    const auto name = juce::File::createLegalFileName (rawName.trim());

    if (name.isEmpty())
        return false;

    auto folder = getUserPresetFolder();

    if (! folder.createDirectory())
        return false;

    auto tree = capture();
    tree.setProperty (nameAttr, name, nullptr);
    tree.setProperty ("version", 2, nullptr);

    const auto file = folder.getChildFile (name + presetExtension);

    if (auto xml = tree.createXml(); xml == nullptr || ! xml->writeTo (file))
        return false;

    const auto files = getUserPresetFiles();
    setName (name, (int) factoryPresets().size() + juce::jmax (0, files.indexOf (file)));
    return true;
}

void PresetManager::step (int delta)
{
    const auto& factory = factoryPresets();
    const auto user = getUserPresetFiles();
    const int total = (int) factory.size() + user.size();

    if (total == 0)
        return;

    const int next = ((currentIndex + delta) % total + total) % total;

    if (next < (int) factory.size())
        loadFactoryPreset (next);
    else
        loadUserPreset (user[next - (int) factory.size()]);
}

juce::String PresetManager::getCurrentName() const
{
    return currentName;
}

juce::String PresetManager::getCurrentDescription() const
{
    const auto& list = factoryPresets();

    if (juce::isPositiveAndBelow (currentIndex, (int) list.size()) && list[(size_t) currentIndex].name == currentName)
        return list[(size_t) currentIndex].description;

    return {};
}

//==============================================================================
void PresetManager::selectSlot (int slot)
{
    slot = juce::jlimit (0, 1, slot);

    if (slot == activeSlot)
        return;

    slots[activeSlot] = capture();
    slotNames[activeSlot] = currentName;
    activeSlot = slot;
    apply (slots[activeSlot]);
    currentName = slotNames[activeSlot];
}

void PresetManager::copyActiveToOther()
{
    slots[1 - activeSlot] = capture();
    slotNames[1 - activeSlot] = currentName;
}

void PresetManager::writeState (juce::ValueTree& extra) const
{
    extra.setProperty ("presetName", currentName, nullptr);
    extra.setProperty ("presetIndex", currentIndex, nullptr);
    extra.setProperty ("presetModified", modified.load(), nullptr);
    extra.setProperty ("abSlot", activeSlot, nullptr);

    for (int i = 0; i < 2; ++i)
    {
        juce::ValueTree slot ("ABSLOT");
        slot.setProperty ("index", i, nullptr);
        slot.setProperty (nameAttr, slotNames[i], nullptr);
        slot.appendChild (i == activeSlot ? capture() : slots[i].createCopy(), nullptr);
        extra.appendChild (slot, nullptr);
    }
}

void PresetManager::readState (const juce::ValueTree& extra)
{
    currentName = extra.getProperty ("presetName", "Default").toString();
    currentIndex = (int) extra.getProperty ("presetIndex", 0);
    activeSlot = juce::jlimit (0, 1, (int) extra.getProperty ("abSlot", 0));

    for (const auto& slot : extra)
    {
        if (! slot.hasType ("ABSLOT"))
            continue;

        const int i = juce::jlimit (0, 1, (int) slot.getProperty ("index", 0));
        slotNames[i] = slot.getProperty (nameAttr, currentName).toString();

        if (slot.getNumChildren() > 0)
            slots[i] = slot.getChild (0).createCopy();
    }

    modified = (bool) extra.getProperty ("presetModified", false);
}
} // namespace slitage
