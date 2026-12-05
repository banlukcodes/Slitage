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
    constexpr float ax7 = 0, at7 = 1, au7 = 2, l6 = 3, el34 = 4;
    constexpr float ips1 = 0, ips3 = 1, ips7 = 2, ips15 = 3, ips30 = 4;
    constexpr float blk1 = 0, blk2 = 1, blk5 = 2, blk10 = 3, blk21 = 4;
    constexpr float tubeTapeCodec = 0, tapeTubeCodec = 1, codecTubeTape = 2, codecTapeTube = 3, tubeCodecTape = 4, tapeCodecTube = 5;
    constexpr float gap = 0, repeat = 1;
}

const std::vector<PresetManager::Factory>& PresetManager::factoryPresets()
{
    using namespace params;
    static const std::vector<Factory> list
    {
        // ---- Starting points: one section at a time, gentle settings
        { "Default", "Starting Points", {}, "Tube, tape and codec together, all gently." },
        { "Tube Only", "Starting Points", V { { tapeOn, 0 }, { codecOn, 0 }, { tubeDrive, 8 } },
          "One 12AX7 stage at +8 dB: mostly second harmonic, softer peaks." },
        { "Tape Only", "Starting Points", V { { tubeOn, 0 }, { codecOn, 0 }, { tapeDrive, 4 } },
          "15 ips, 4 dB over the operating level: soft compression of peaks, a small head bump." },
        { "Codec Only", "Starting Points", V { { tubeOn, 0 }, { tapeOn, 0 }, { bitrate, 128 } },
          "Perceptual coding at 128 kbit/s with long blocks." },

        // ---- Drums
        { "Drum Bus Tape", "Drums", V { { codecOn, 0 }, { tubeType, au7 }, { tubeDrive, 6 }, { tapeDrive, 6 }, { mix, 70 } },
          "Tape compression on the transients, blended at 70 %." },
        { "Snare and Toms", "Drums", V { { codecOn, 0 }, { tubeDrive, 16 }, { tapeDrive, 8 } },
          "The hits push the tube into grid current; the tape rounds what is left." },
        { "Room Mics Crushed", "Drums", V { { codecOn, 0 }, { tubeDrive, 26 }, { tubeBias, -20 }, { tapeSpeed, ips7 }, { tapeDrive, 10 } },
          "Heavy saturation for room mics: the hits flatten and the room comes forward." },
        { "Dusty Break", "Drums", V { { tubeDrive, 10 }, { tapeSpeed, ips3 }, { tapeDrive, 6 }, { tapeWow, 12 }, { tapeFlutter, 20 },
                                      { tapeNoise, -66 }, { bitrate, 96 } },
          "3 3/4 ips tape and a 96 kbit/s codec: a sampled break." },

        // ---- Bass
        { "Bass Weight", "Bass", V { { codecOn, 0 }, { tubeType, au7 }, { tubeDrive, 10 }, { tapeSpeed, ips15 }, { tapeDrive, 5 } },
          "The 15 ips head bump around 50 Hz and harmonics that carry the bass on small speakers." },
        { "Bass Grit", "Bass", V { { tapeOn, 0 }, { codecOn, 0 }, { tubeDrive, 22 }, { tubeBias, -30 }, { mix, 60 } },
          "A cold, driven tube blended at 60 %: upper harmonics for definition, the low end intact." },
        { "Bass Power Amp", "Bass", V { { tapeOn, 0 }, { codecOn, 0 }, { tubeType, l6 }, { tubeDrive, 18 } },
          "A 6L6GC output stage: mild second harmonic at 0 VU; louder notes reach full power and compress." },

        // ---- Vocals
        { "Vocal Warmth", "Vocals", V { { codecOn, 0 }, { tubeType, at7 }, { tubeDrive, 8 }, { tapeSpeed, ips30 }, { tapeDrive, 2 } },
          "Low-order harmonics and the gentle top of 30 ips tape." },
        { "Vocal Density", "Vocals", V { { codecOn, 0 }, { tubeType, at7 }, { tubeDrive, 12 }, { tapeDrive, 7 }, { tapeBias, -10 } },
          "Tape compression of the peaks, slightly under-biased: a denser, steadier voice." },

        // ---- Keys and guitars
        { "Electric Piano 7.5 ips", "Keys and Guitars", V { { codecOn, 0 }, { tubeType, at7 }, { tubeDrive, 8 }, { tapeSpeed, ips7 },
                                                            { tapeDrive, 5 }, { tapeWow, 8 }, { tapeFlutter, 12 } },
          "7 1/2 ips with a trace of wow: the slow movement of an older recording." },
        { "Pad Drift", "Keys and Guitars", V { { tubeOn, 0 }, { codecOn, 0 }, { tapeSpeed, ips3 }, { tapeDrive, 2 }, { tapeWow, 35 },
                                               { tapeFlutter, 10 } },
          "Slow pitch drift for pads and sustained chords." },
        { "Guitar Push", "Keys and Guitars", V { { codecOn, 0 }, { tubeDrive, 20 }, { tubeBias, 20 }, { tapeDrive, 4 } },
          "A hot-biased 12AX7 at the edge of grid current: soft limiting for clean and crunch parts." },
        { "Power Amp Crunch", "Keys and Guitars", V { { tapeOn, 0 }, { codecOn, 0 }, { tubeType, el34 }, { tubeDrive, 24 } },
          "An EL34 pair driven past full power: odd harmonics, and the loudest chords compress hard." },

        // ---- Mix bus and master
        { "Mix Bus Glue", "Mix Bus and Master", V { { codecOn, 0 }, { tubeType, au7 }, { tubeDrive, 4 }, { tapeDrive, 4 }, { tapeWow, 3 },
                                                    { tapeFlutter, 5 } },
          "Tube and tape at moderate levels: density without obvious distortion." },
        { "Mix Bus Output Stage", "Mix Bus and Master", V { { tapeOn, 0 }, { codecOn, 0 }, { tubeType, l6 }, { tubeDrive, 12 } },
          "A 6L6GC output stage below full power: second harmonic at 0 VU, odd ones only on the peaks." },
        { "Mix Bus 15 ips", "Mix Bus and Master", V { { tubeOn, 0 }, { codecOn, 0 }, { tapeDrive, 2 }, { tapeFlutter, 6 } },
          "A 15 ips machine at a conservative level: a tighter low end and rounded peaks." },
        { "Master Tape 30 ips", "Mix Bus and Master", V { { tubeOn, 0 }, { codecOn, 0 }, { tapeSpeed, ips30 }, { tapeDrive, 3 }, { tapeBias, 20 } },
          "Wide bandwidth and low distortion: the cleanest machine, slightly over-biased." },

        // ---- Lo-fi and texture
        { "Worn Cassette", "Lo-Fi and Texture", V { { codecOn, 0 }, { tubeDrive, 8 }, { tapeSpeed, ips1 }, { tapeDrive, 6 }, { tapeBias, -30 },
                                                    { tapeWow, 25 }, { tapeFlutter, 30 }, { tapeNoise, -62 } },
          "Cassette speed, a little under-biased: dull treble, warble, hiss." },
        { "MP3 Dubbed to Cassette", "Lo-Fi and Texture", V { { chain, codecTapeTube }, { tubeDrive, 8 }, { tapeSpeed, ips1 }, { tapeDrive, 4 },
                                                             { tapeWow, 15 }, { tapeFlutter, 20 }, { tapeNoise, -64 }, { bitrate, 48 } },
          "A 48 kbit/s file dubbed to cassette: the tape softens the codec's artifacts." },
        { "Old MP3", "Lo-Fi and Texture", V { { tubeOn, 0 }, { tapeOn, 0 }, { bitrate, 96 } },
          "96 kbit/s: the lowpass at about 15 kHz and a slightly 'swirly' treble." },
        { "Internet Radio 2003", "Lo-Fi and Texture", V { { tubeDrive, 3 }, { tapeOn, 0 }, { bitrate, 48 } },
          "48 kbit/s stream: 7.5 kHz bandwidth, watery cymbals." },
        { "Tape Warble", "Lo-Fi and Texture", V { { tubeOn, 0 }, { codecOn, 0 }, { tapeSpeed, ips7 }, { tapeDrive, 4 }, { tapeWow, 60 },
                                                  { tapeFlutter, 40 } },
          "Strong speed variations: the pitch drifts slowly and roughens quickly." },
        { "Crushed Tube", "Lo-Fi and Texture", V { { codecOn, 0 }, { tubeDrive, 30 }, { tubeBias, -60 }, { tapeDrive, 6 } },
          "A cold, overdriven tube: one side clips hard, dense with harmonics." },
        { "Cold Output Stage", "Lo-Fi and Texture", V { { tapeOn, 0 }, { codecOn, 0 }, { tubeType, l6 }, { tubeDrive, 12 }, { tubeBias, -100 } },
          "Output tubes biased cold: the gain rises with the level, and the third harmonic is strong." },
        // No wow in a parallel blend: a moving delay against the original combs like a flanger
        { "Lo-Fi Parallel", "Lo-Fi and Texture", V { { tubeDrive, 18 }, { tapeSpeed, ips3 }, { tapeDrive, 8 }, { bitrate, 24 }, { mix, 35 } },
          "Everything at once, blended under the original." },
        // At 8 kbit/s the codec is starved: of a steady tone it keeps 7 to 10 dB less, by where the tone
        // falls in the frames, 8.3 dB on average, which the output makes up
        { "Underwater Robot", "Lo-Fi and Texture", V { { tubeOn, 0 }, { tapeOn, 0 }, { bitrate, 8 }, { output, 8.32f } },
          "8 kbit/s: only the strongest partials survive." },

        // ---- Network
        { "Phone Call", "Network", V { { tubeType, au7 }, { tubeDrive, 14 }, { tapeOn, 0 }, { bitrate, 16 }, { block, blk10 }, { jitter, 20 } },
          "Narrow band, distorted and smeared: a voice on a bad line." },
        { "Video Call Dropouts", "Network", V { { tubeOn, 0 }, { tapeOn, 0 }, { bitrate, 48 }, { block, blk10 }, { packetLoss, 8 },
                                                { lossMode, repeat }, { jitter, 30 } },
          "Lost packets concealed by repeating the last one: the typical stutter." },
        { "Bad Connection", "Network", V { { tubeOn, 0 }, { tapeOn, 0 }, { bitrate, 32 }, { packetLoss, 20 }, { jitter, 60 } },
          "Every fifth packet lost, with gaps." },
    };

    juce::ignoreUnused (ax7, ips15, blk1, blk2, blk5, blk21, tubeTapeCodec, tapeTubeCodec, codecTubeTape, tubeCodecTape, tapeCodecTube, gap, repeat);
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

    apply (juce::ValueTree::fromXml (*xml));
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
    tree.setProperty ("version", 1, nullptr);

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
