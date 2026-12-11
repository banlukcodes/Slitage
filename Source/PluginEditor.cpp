#include "PluginEditor.h"

#include <BinaryData.h>

using namespace slitage;
using namespace slitage::ui;

namespace
{
    constexpr const char* codecPowerTip = "Codec on/off (crossfade).";

    float raw (SlitageAudioProcessor& p, const char* id)
    {
        return p.apvts.getRawParameterValue (id)->load (std::memory_order_relaxed);
    }

    juce::RangedAudioParameter& param (SlitageAudioProcessor& p, const char* id)
    {
        return *p.apvts.getParameter (id);
    }

    juce::String autoBandwidthText (SlitageAudioProcessor& p)
    {
        if (raw (p, params::autoBandwidth) < 0.5f)
            return {};

        return "Auto " + params::formatHz ((float) dsp::autoBandwidthHz (raw (p, params::bitrate), p.getNumProcessedChannels()));
    }

    /** A whole number with a real minus sign, as the displays write it. */
    juce::String signedWhole (int v)
    {
        return v < 0 ? utf8 ("\xe2\x88\x92") + juce::String (-v) : juce::String (v);
    }

    /** "2.1.0" -> "2.1"; "2.0.1" stays as it is. */
    juce::String shortVersion (const juce::String& version)
    {
        return version.endsWith (".0") && version.retainCharacters (".").length() == 2 ? version.dropLastCharacters (2) : version;
    }

    // ---- where things are, in the window's logical coordinates (MainView::logicalWidth x logicalHeight)
    constexpr int headerHeight = 58;
    const juce::Rectangle<float> wordmarkArea { 62.0f, 3.0f, 220.0f, 48.0f };   // "Slitage" in the header bar
    constexpr float wordmarkInk = 24.0f;                                       // its letters' height
    const juce::Rectangle<int> cassettePanel { 12, 70, 572, 534 }, codecPanel { 596, 70, 572, 534 }, globalPanel { 12, 616, 1156, 132 };
    const juce::Rectangle<int> cassetteBand { 22, 80, 552, 36 }, codecBand { 606, 80, 552, 36 };
    const juce::Rectangle<int> cassetteWell { 26, 126, 544, 200 }, codecWell { 610, 126, 544, 200 };
    constexpr int captionTop = 628;   // Signal chain, Emphasis, Levels
    constexpr std::array<int, 3> dividers { { 404, 700, 942 } };

    /** A knob centred on centreX with its caption's top at top, for a dial of the given diameter. */
    juce::Rectangle<int> knobAt (int centreX, int top, int width, int diameter)
    {
        return { centreX - width / 2, top, width, Knob::heightFor (diameter) };
    }

    /** Gel (a button, a row of segments) whose face is the given rectangle: the component is a pixel larger
        on every side, where its outline lies. */
    juce::Rectangle<int> gelAt (int x, int y, int w, int h)
    {
        return { x - 1, y - 1, w + 2, h + 2 };
    }

    /** The orb with the cat, and the name, in the header bar. */
    void paintBrand (juce::Graphics& g)
    {
        const juce::Rectangle<float> orb (14.0f, 10.0f, 38.0f, 38.0f);
        juce::Path ring;
        ring.addEllipse (orb.expanded (2.0f));
        juce::DropShadow (juce::Colour (0, 45, 100).withAlpha (0.5f), 6, { 0, 2 }).drawForPath (g, ring);
        g.setColour (juce::Colours::white.withAlpha (0.75f));
        g.fillPath (ring);

        // Glass, lit from above
        const auto c = orb.getCentre();
        const float lightY = orb.getY() + 0.28f * orb.getHeight();
        const float reach = std::hypot (orb.getWidth() * 0.5f, orb.getBottom() - lightY);   // to the farthest corner
        juce::ColourGradient glass (juce::Colours::white, c.x, lightY, juce::Colour (0xff71c1ec), c.x + reach, lightY, true);
        glass.addColour (0.42, juce::Colour (0xffeaf8ff));
        glass.addColour (0.78, juce::Colour (0xffa8dcf8));
        g.setGradientFill (glass);
        g.fillEllipse (orb);

        {
            // Its lower edge in shade
            juce::Path disc;
            disc.addEllipse (orb);
            juce::Graphics::ScopedSaveState state (g);
            g.reduceClipRegion (disc);
            g.setGradientFill (juce::ColourGradient (juce::Colour (0, 95, 165).withAlpha (0.0f), 0.0f, orb.getBottom() - 9.0f,
                                                     juce::Colour (0, 95, 165).withAlpha (0.35f), 0.0f, orb.getBottom(), false));
            g.fillRect (orb.withTop (orb.getBottom() - 9.0f));
        }

        constexpr float catHeight = 24.0f;
        const float catWidth = catLogoWidth (catHeight);
        g.setColour (juce::Colour (0xff0d7fcb));
        drawCatLogo (g, { c.x - catWidth * 0.5f, c.y - catHeight * 0.5f - 1.0f, catWidth, catHeight });

        // "Slitage" in white, with a soft glow and a thin shadow under it
        constexpr float inkHeight = wordmarkInk;
        const auto word = wordmarkArea;
        {
            constexpr int pad = 20;
            juce::Image ink (juce::Image::SingleChannel, (int) word.getWidth() + 2 * pad, headerHeight, true);
            {
                juce::Graphics ig (ink);
                ig.setColour (juce::Colours::white);
                drawWordmark (ig, "Slitage", word.withX ((float) pad), inkHeight);
            }
            juce::Graphics::ScopedSaveState state (g);
            g.addTransform (juce::AffineTransform::translation (word.getX() - (float) pad, 0.0f));
            juce::DropShadow (juce::Colours::white.withAlpha (0.55f), 14, {}).drawForImage (g, ink);
        }
        g.setColour (juce::Colour (0, 55, 115).withAlpha (0.55f));
        drawWordmark (g, "Slitage", word.translated (0.0f, 1.0f), inkHeight);
        g.setColour (juce::Colours::white);
        drawWordmark (g, "Slitage", word, inkHeight);
    }

    /** A section's icon, name and what it is, on its band. */
    void paintBandText (juce::Graphics& g, juce::Rectangle<float> band, bool cassette, const juce::String& title, const juce::String& subtitle)
    {
        auto r = band.withTrimmedLeft (14.0f).withTrimmedRight (48.0f);   // the power button sits at the right
        const auto icon = r.removeFromLeft (22.0f);

        if (cassette)
            drawCassetteIcon (g, icon.withSizeKeepingCentre (22.0f, 15.0f), juce::Colours::white);
        else
            drawCodecIcon (g, icon.withSizeKeepingCentre (21.0f, 15.0f), juce::Colours::white);

        r.removeFromLeft (9.0f);
        const auto titleFont = makeFont (17.0f, "Bold");
        g.setFont (titleFont);
        drawTextOnGel (g, title, r.removeFromLeft (juce::GlyphArrangement::getStringWidth (titleFont, title) + 2.0f),
                       juce::Justification::centredLeft, juce::Colours::black.withAlpha (0.28f));
        r.removeFromLeft (9.0f);
        g.setFont (makeFont (12.5f, "Medium"));
        drawTextOnGel (g, subtitle, r, juce::Justification::centredLeft, juce::Colours::black.withAlpha (0.18f), 0.95f);
    }
}

//==============================================================================
MainView::MainView (SlitageAudioProcessor& p, juce::LookAndFeel& l)
    : proc (p), lnf (l),
      tapePower (p.apvts, params::tapeOn, "Cassette on/off"),
      tapeType (param (p, params::tapeType), juce::StringArray (utf8 ("I \xc2\xb7 Normal"), utf8 ("II \xc2\xb7 Chrome"), utf8 ("IV \xc2\xb7 Metal")),
                Accents::cassette),
      tapeDeck (param (p, params::tapeDeck), juce::StringArray ("Studio", "Home", "Portable"), Accents::cassette),
      tapeDrive (p.apvts, params::tapeDrive, "Rec level", Accents::cassette),
      tapeBias (p.apvts, params::tapeBias, "Bias", Accents::cassette, true),
      tapeWow (p.apvts, params::tapeWow, "Wow", Accents::cassette),
      tapeFlutter (p.apvts, params::tapeFlutter, "Flutter", Accents::cassette),
      tapeWear (p.apvts, params::tapeWear, "Wear", Accents::cassette),
      tapeAzimuth (p.apvts, params::tapeAzimuth, "Azimuth", Accents::cassette, true),
      tapeNoise (p.apvts, params::tapeNoise, "Hiss", Accents::cassette),
      tapeGeneration (p.apvts, params::tapeGeneration, "Generation", Accents::cassette),
      cassette (p),
      codecPower (p.apvts, params::codecOn, "Codec on/off"),
      blockChoice (param (p, params::block), juce::StringArray ("1.3", "2.7", "5.3", "10.7", "21.3 ms"), Accents::codec),
      lossMode (param (p, params::lossMode), juce::StringArray ("Gap", "Repeat"), Accents::codec),
      listen (param (p, params::removed), juce::StringArray ("Decoded", "Removed"), Accents::codec),
      bitrate (p.apvts, params::bitrate, "Bitrate", Accents::codec),
      bandwidth (p.apvts, params::bandwidth, "Bandwidth", Accents::codec),
      packetLoss (p.apvts, params::packetLoss, "Packet loss", Accents::codec),
      jitter (p.apvts, params::jitter, "Jitter", Accents::codec),
      spectrum (p),
      chainView (p),
      emphLow (p.apvts, params::emphLow, "Low", Accents::global, true),
      emphLowFreq (p.apvts, params::emphLowFreq, "Freq", Accents::global),
      emphHigh (p.apvts, params::emphHigh, "High", Accents::global, true),
      emphHighFreq (p.apvts, params::emphHighFreq, "Freq", Accents::global),
      input (p.apvts, params::input, "Input", Accents::global, true),
      output (p.apvts, params::output, "Output", Accents::global, true),
      mix (p.apvts, params::mix, "Mix", Accents::global),
      meters (p),
      autoAttachment (param (p, params::autoBandwidth),
                      [this] (float v)
                      {
                          autoButton.setToggleState (v > 0.5f, juce::dontSendNotification);
                          bandwidth.setEnabled (v < 0.5f);
                      },
                      nullptr)
{
    for (auto* c : std::initializer_list<juce::Component*> {
             &presetButton, &saveButton, &abA, &abB, &abCopy, &bypassButton, &prevPreset, &nextPreset, &undoButton, &redoButton, &menuButton,
             &tapePower, &tapeType, &tapeDeck, &tapeDrive, &tapeBias, &tapeWow, &tapeFlutter, &tapeWear, &tapeAzimuth, &tapeNoise,
             &tapeGeneration, &cassette,
             &codecPower, &blockChoice, &bitrate, &bandwidth, &packetLoss, &jitter, &jointButton, &autoButton, &lossMode, &listen, &spectrum,
             &chainView, &emphLow, &emphLowFreq, &emphHigh, &emphHighFreq, &input, &output, &mix, &meters, &calibrationLabel,
             &lowLatencyButton })
        addAndMakeVisible (c);

    addChildComponent (presetNameEditor);

    // A value typed under a knob is an undo step of its own, also when it is set by a click on another control
    for (auto* k : { &tapeDrive, &tapeBias, &tapeWow, &tapeFlutter, &tapeWear, &tapeAzimuth, &tapeNoise, &tapeGeneration,
                     &bitrate, &bandwidth, &packetLoss, &jitter,
                     &emphLow, &emphLowFreq, &emphHigh, &emphHighFreq, &input, &output, &mix })
    {
        k->onBeginEdit = [this] { proc.undoHistory.beginEdit(); };
        k->onEndEdit = [this] { proc.undoHistory.poll (false); };
    }

    // ---- what each control does (shown when the pointer rests on it) -----------------------
    tapePower.setTooltip ("Cassette on/off (10 ms fade).");
    tapeType.setTooltip (utf8 ("Tape formulation, each with its own headroom and replay equalisation: I ferric (120 \xc2\xb5s), "
                               "II chrome (70 \xc2\xb5s), IV metal (70 \xc2\xb5s), with the most headroom."));
    tapeDeck.setTooltip ("The deck: Studio 20 Hz - 20 kHz, wow and flutter 0.035 % WRMS; Home 30 Hz - 15 kHz, 0.06 %; "
                         "Portable 40 Hz - 11 kHz, 0.3 %.");
    tapeDrive.slider.setTooltip ("Record level: 0 dB puts the calibration level on the tape at its reference level. "
                                 "The output is level-matched.");
    tapeBias.slider.setTooltip ("Bias current: under (-) brighter with more distortion, over (+) cleaner and duller.");
    tapeWow.slider.setTooltip ("Slow speed variation (0.42 to 1.63 Hz). 100 % = 2.5 % peak; in low latency at most 0.33 - 0.43 %, by the deck and the flutter.");
    tapeFlutter.slider.setTooltip ("Fast speed variation (6.3 to 31 Hz), on top of the deck's own. 100 % = 0.6 % peak.");
    tapeWear.slider.setTooltip ("Worn tape and a dirty head: duller treble (-6.2 dB at 10 kHz at 100 %) and short dropouts "
                                "(about 1.5 a second at 100 %).");
    tapeAzimuth.slider.setTooltip (utf8 ("Tilt of the replay head in arcminutes: the treble falls (10\xe2\x80\xb2: -1.9 dB at 10 kHz) "
                                         "and in mono the channels cancel in notches (20\xe2\x80\xb2: the first at 4.55 kHz)."));
    tapeNoise.slider.setTooltip ("Hiss in dBFS RMS at record level 0 dB, shaped by the replay equalisation. "
                                 "Without noise reduction about -72 (I), -76 (II) and -79 (IV).");
    tapeGeneration.slider.setTooltip ("Copies of copies: each generation goes through the deck again, with its losses and its hiss. "
                                      "The 3rd on the Home deck: -8.9 dB at 15 kHz, 3.5 dB more hiss.");

    codecPower.setTooltip (codecPowerTip);
    blockChoice.setTooltip ("Transform block length: long for frequency resolution, short for time resolution (less pre-echo).");
    bitrate.slider.setTooltip ("Total bitrate of both channels.");
    bandwidth.slider.setTooltip ("Lowpass of the encoder.");
    autoButton.setTooltip ("Lowpass from the bitrate, as a typical encoder sets it.");
    jointButton.setTooltip ("Mid/side coding of the frames where left and right are similar.");
    packetLoss.slider.setTooltip ("Share of lost frames. Losses come in bursts (Gilbert-Elliott).");
    jitter.slider.setTooltip ("Playback timing jitter of each block, up to 1.5 ms RMS.");
    lossMode.setTooltip ("A lost frame: silence (Gap) or the last frame again (Repeat).");
    listen.setTooltip ("Decoded output, or Removed: the input minus the decoded output.");

    chainView.setTooltip ("The order of the cassette and the codec. A click on a section or on Swap order swaps them, with a short fade.");
    emphLow.slider.setTooltip ("Low shelf before the cassette, the exact opposite after: more drives the bass harder into the tape.");
    emphLowFreq.slider.setTooltip ("Frequency of the low shelf (half its gain).");
    emphHigh.slider.setTooltip ("High shelf before the cassette, the exact opposite after: the treble saturates sooner, with less hiss.");
    emphHighFreq.slider.setTooltip ("Frequency of the high shelf (half its gain).");
    input.slider.setTooltip ("Level into the chain.");
    output.slider.setTooltip ("Output level.");
    mix.slider.setTooltip ("Dry/wet, time-aligned.");
    bypassButton.setTooltip ("Bypass at the same latency.");
    lowLatencyButton.setTooltip ("Low latency for tracking: the codec leaves the chain and the wow is limited to 0.33 - 0.43 %. "
                                 "Saved with the session, not with presets.");
    calibrationLabel.setTooltip ("Calibration: the level the cassette records at its reference level (0 dB on the record meter). "
                                 "Saved with the session, not with presets.");
    abA.setTooltip ("Setting A");
    abB.setTooltip ("Setting B");
    abCopy.setTooltip ("Copy to the other slot");
    undoButton.setTooltip ("Undo");
    redoButton.setTooltip ("Redo");
    prevPreset.setTooltip ("Previous preset");
    nextPreset.setTooltip ("Next preset");
    saveButton.setTooltip ("Save as a user preset");
    presetButton.setTooltip ("Presets");
    menuButton.setTooltip ("Manual and about");

    // ---- buttons tied to parameters ---------------------------------------------------------
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;

    for (auto* b : { &bypassButton, &jointButton })
        b->setClickingTogglesState (true);

    bypassButton.setColour (juce::TextButton::buttonOnColourId, Accents::bypass.deep);
    jointButton.setColour (juce::TextButton::buttonOnColourId, Accents::codec.deep);
    autoButton.setColour (juce::TextButton::buttonOnColourId, Accents::codec.deep);
    bypassAttachment = std::make_unique<ButtonAttachment> (p.apvts, params::bypass, bypassButton);
    jointAttachment = std::make_unique<ButtonAttachment> (p.apvts, params::jointStereo, jointButton);

    autoButton.setClickingTogglesState (false);
    autoButton.onClick = [this] { setAutoBandwidth (! autoButton.getToggleState()); };

    lowLatencyButton.setClickingTogglesState (false);
    lowLatencyButton.setColour (juce::TextButton::buttonOnColourId, Accents::global.deep);
    lowLatencyButton.onClick = [this] { proc.setLowLatency (! proc.isLowLatency()); updateSections(); };
    calibrationLabel.onClick = [this] { showCalibrationMenu(); };
    autoAttachment.sendInitialUpdate();
    bandwidth.setValueText ([this] { return autoBandwidthText (proc); });
    tapeGeneration.setValueText ([this]
                                 {
                                     const auto names = params::generationChoices();
                                     return names[juce::jlimit (0, names.size() - 1, juce::roundToInt (raw (proc, params::tapeGeneration)))] + " gen";
                                 });

    // ---- header -------------------------------------------------------------------------------
    for (auto* b : { &saveButton, &abA, &abB, &abCopy, &bypassButton })
        b->getProperties().set ("header", true);

    presetButton.onClick = [this] { showPresetMenu(); };
    prevPreset.onClick = [this] { proc.presets.step (-1); updateHeader(); };
    nextPreset.onClick = [this] { proc.presets.step (1); updateHeader(); };
    saveButton.onClick = [this] { beginSavePreset(); };

    abA.setClickingTogglesState (false);
    abB.setClickingTogglesState (false);
    abA.setColour (juce::TextButton::buttonOnColourId, Accents::header.deep);   // the active slot: a key of deep blue gel
    abB.setColour (juce::TextButton::buttonOnColourId, Accents::header.deep);
    abA.onClick = [this] { proc.presets.selectSlot (0); updateHeader(); };
    abB.onClick = [this] { proc.presets.selectSlot (1); updateHeader(); };
    abCopy.onClick = [this] { proc.presets.copyActiveToOther(); };

    undoButton.onClick = [this] { proc.undoHistory.undo(); updateHeader(); };
    redoButton.onClick = [this] { proc.undoHistory.redo(); updateHeader(); };
    menuButton.onClick = [this] { showMainMenu(); };

    presetNameEditor.setFont (makeFont (15.0f, true));
    presetNameEditor.setJustification (juce::Justification::centred);
    presetNameEditor.setTextToShowWhenEmpty ("Preset name", Palette::ink3);
    presetNameEditor.setBorder (juce::BorderSize<int> (0));
    presetNameEditor.onReturnKey = [this] { finishSavePreset (true); };
    presetNameEditor.onEscapeKey = [this] { finishSavePreset (false); };
    presetNameEditor.onFocusLost = [this] { finishSavePreset (false); };

    // The Update button: green gel after the name, shown only while there is a new version (or one being installed)
    updateButton.setComponentID ("update");
    updateButton.getProperties().set ("header", true);
    updateButton.setClickingTogglesState (false);
    updateButton.setToggleState (true, juce::dontSendNotification);
    updateButton.setColour (juce::TextButton::buttonOnColourId, Accents::update.deep);
    updateButton.onClick = [this] { updateButtonClicked(); };
    addChildComponent (updateButton);

    setSize (logicalWidth, logicalHeight);
    updateHeader();
    updateSections();
}

MainView::~MainView() = default;

//==============================================================================
void MainView::tick (float dt)
{
    cassette.advance (dt);
    spectrum.advance (dt);
    chainView.advance (dt);
    meters.advance (dt);
    updateHeader();
    updateSections();
    updateUpdateButton();
}

void MainView::updateHeader()
{
    auto text = proc.presets.getCurrentName();

    if (proc.presets.isModified())
        text << " *";

    if (text != shownPresetText)
    {
        shownPresetText = text;
        presetButton.setButtonText (text);
    }

    const int slot = proc.presets.getActiveSlot();
    abA.setToggleState (slot == 0, juce::dontSendNotification);
    abB.setToggleState (slot == 1, juce::dontSendNotification);
    abCopy.setButtonText (utf8 (slot == 0 ? "A \xe2\x80\xba B" : "B \xe2\x80\xba A"));
    undoButton.setEnabled (proc.undoHistory.canUndo());
    redoButton.setEnabled (proc.undoHistory.canRedo());

    // The note of a factory preset is shown when the pointer rests on its name
    juce::String tip = "Presets";
    const auto note = proc.presets.getCurrentDescription();

    if (note.isNotEmpty())
    {
        juce::String category;

        for (const auto& f : PresetManager::factoryPresets())
            if (f.name == proc.presets.getCurrentName())
                category = f.category;

        tip = (category.isNotEmpty() ? category + ": " : juce::String()) + note;
    }

    if (tip != shownPresetTip)
    {
        shownPresetTip = tip;
        presetButton.setTooltip (tip);
    }

    const auto latency = "Latency " + juce::String (proc.getCurrentLatencyMs(), 1) + " ms";

    if (latency != shownLatency)
    {
        shownLatency = latency;
        repaint (latencyArea);
    }
}

void MainView::updateSections()
{
    // In low-latency mode the codec is out of the chain, whatever its switch says
    const bool low = proc.isLowLatency();
    const std::array<bool, 2> on { { raw (proc, params::tapeOn) > 0.5f, raw (proc, params::codecOn) > 0.5f && ! low } };
    bool redraw = false;

    if (low != shownLowLatency)
    {
        shownLowLatency = low;
        lowLatencyButton.setToggleState (low, juce::dontSendNotification);
        codecPower.setEnabled (! low);
        codecPower.setTooltip (low ? "Out of the chain in low latency." : codecPowerTip);
        redraw = true;   // the codec's band says why it is off
    }

    // The calibration, in the Levels group
    if (const double cal = proc.getCalibration(); ! dsp::exactly (cal, shownCalibration))
    {
        shownCalibration = cal;
        calibrationLabel.setText ("0 VU = " + signedWhole (juce::roundToInt (cal)) + " dBFS");
    }

    if (on != sectionOn || redraw)
    {
        sectionOn = on;
        const auto alpha = [] (bool o) { return o ? 1.0f : 0.5f; };

        // The emphasis works around the cassette, so it rests with it
        for (auto* c : std::initializer_list<juce::Component*> { &tapeType, &tapeDeck, &tapeDrive, &tapeBias, &tapeWow, &tapeFlutter,
                                                                  &tapeWear, &tapeAzimuth, &tapeNoise, &tapeGeneration,
                                                                  &emphLow, &emphLowFreq, &emphHigh, &emphHighFreq })
            c->setAlpha (alpha (on[0]));

        for (auto* c : std::initializer_list<juce::Component*> { &blockChoice, &lossMode, &listen, &bitrate, &bandwidth, &packetLoss,
                                                                  &jitter, &jointButton, &autoButton })
            c->setAlpha (alpha (on[1]));

        backdrop.invalidate();   // the bands turn grey or take their colour again
        repaint();
    }

    // With Auto on, the bandwidth knob shows the automatic lowpass, which follows the bitrate.
    const auto autoText = autoBandwidthText (proc);

    if (autoText != shownAutoBandwidth)
    {
        shownAutoBandwidth = autoText;
        bandwidth.repaint();
    }
}

void MainView::setAutoBandwidth (bool shouldBeAuto)
{
    if (! shouldBeAuto)
    {
        // Start the manual bandwidth where the automatic one was, so nothing jumps.
        auto& bw = param (proc, params::bandwidth);
        const float hz = (float) dsp::autoBandwidthHz (raw (proc, params::bitrate), proc.getNumProcessedChannels());
        bw.beginChangeGesture();
        bw.setValueNotifyingHost (bw.convertTo0to1 (juce::jlimit (1000.0f, 20000.0f, hz)));
        bw.endChangeGesture();
    }

    autoAttachment.setValueAsCompleteGesture (shouldBeAuto ? 1.0f : 0.0f);
}

//==============================================================================
void MainView::paintBackdrop (juce::Graphics& g)
{
    const auto area = getLocalBounds().toFloat();
    drawSky (g, area);
    drawHeaderBar (g, area.withHeight ((float) headerHeight));
    paintBrand (g);

    for (const auto& panel : { cassettePanel, codecPanel, globalPanel })
        drawGlassPanel (g, panel.toFloat());

    // ---- the sections' bands: orange and blue, grey while a section is off
    drawBand (g, cassetteBand.toFloat(), Accents::cassette, sectionOn[0]);
    drawBand (g, codecBand.toFloat(), Accents::codec, sectionOn[1]);
    paintBandText (g, cassetteBand.toFloat(), true, "Cassette", sectionOn[0] ? "compact cassette deck" : "off");
    paintBandText (g, codecBand.toFloat(), false, "Codec",
                   sectionOn[1] ? "perceptual audio codec" : (shownLowLatency ? "off in low latency" : "off"));

    // ---- the wells the displays sit in (each display lays its own shine over its picture)
    drawWell (g, cassetteWell.toFloat());
    drawWell (g, codecWell.toFloat());

    // ---- labels
    g.setFont (makeFont (12.5f, true));
    g.setColour (Palette::ink2);

    for (const auto& [text, x, y] : { std::tuple<const char*, int, int> { "Tape", 32, 336 }, { "Deck", 320, 336 },
                                      { "Block", 616, 336 }, { "Listen", 616, 548 } })
        g.drawText (text, juce::Rectangle<int> (x, y, 80, 28), juce::Justification::centredLeft, false);

    g.setFont (makeFont (12.5f, "Bold"));
    g.setColour (Palette::ink);

    for (const auto& [text, x] : { std::pair<const char*, int> { "Signal chain", 32 }, { "Emphasis", 422 }, { "Levels", 960 } })
        g.drawText (text, juce::Rectangle<int> (x, captionTop, 150, 17), juce::Justification::centredLeft, false);

    for (const int x : dividers)
        drawDivider (g, (float) x, (float) globalPanel.getY() + 14.0f, (float) globalPanel.getY() + 118.0f);
}

void MainView::paint (juce::Graphics& g)
{
    backdrop.draw (g, getWidth(), getHeight(), [this] (juce::Graphics& bg) { paintBackdrop (bg); });

    g.setColour (Palette::ink3);
    g.setFont (makeFont (12.0f, true));
    g.drawFittedText (shownLatency, latencyArea, juce::Justification::centredLeft, 1, 0.85f);
}

void MainView::resized()
{
    backdrop.invalidate();

    // ---- header
    prevPreset.setBounds (gelAt (372, 14, 30, 30));
    presetButton.setBounds (gelAt (408, 13, 300, 32));
    presetNameEditor.setBounds (presetButton.getBounds().reduced (34, 7));
    nextPreset.setBounds (gelAt (714, 14, 30, 30));
    saveButton.setBounds (gelAt (752, 14, 60, 30));
    abA.setBounds (gelAt (840, 14, 32, 30));
    abB.setBounds (gelAt (876, 14, 32, 30));
    abCopy.setBounds (gelAt (912, 14, 56, 30));
    undoButton.setBounds (gelAt (982, 14, 30, 30));
    redoButton.setBounds (gelAt (1016, 14, 30, 30));
    bypassButton.setBounds (gelAt (1056, 14, 74, 30));
    menuButton.setBounds (gelAt (1138, 14, 30, 30));

    // The Update button sits right after the name, the same size whatever it says
    updateButton.setBounds (gelAt ((int) std::ceil (wordmarkBounds().getRight()) + 16, 15, 124, 28));

    // ---- cassette: the power button on the band (a 28 px orb with room for its ring), the display, two
    // rows of switches and two rows of knobs in four columns
    tapePower.setBounds (cassetteBand.getRight() - 35, cassetteBand.getY() + 1, 34, 34);
    cassette.setBounds (cassetteWell);
    tapeType.setBounds (gelAt (70, 336, 236, 28));
    tapeDeck.setBounds (gelAt (358, 336, 212, 28));
    tapeDrive.setBounds (knobAt (94, 372, 120, 70));
    tapeBias.setBounds (knobAt (230, 376, 110, 62));
    tapeWow.setBounds (knobAt (366, 376, 110, 62));
    tapeFlutter.setBounds (knobAt (502, 376, 110, 62));
    tapeWear.setBounds (knobAt (94, 490, 110, 54));
    tapeAzimuth.setBounds (knobAt (230, 490, 110, 54));
    tapeNoise.setBounds (knobAt (366, 490, 110, 54));
    tapeGeneration.setBounds (knobAt (502, 490, 110, 54));

    // ---- codec
    codecPower.setBounds (codecBand.getRight() - 35, codecBand.getY() + 1, 34, 34);
    spectrum.setBounds (codecWell);
    blockChoice.setBounds (gelAt (662, 336, 492, 28));
    bitrate.setBounds (knobAt (678, 372, 120, 70));
    bandwidth.setBounds (knobAt (814, 376, 110, 62));
    packetLoss.setBounds (knobAt (950, 376, 110, 62));
    jitter.setBounds (knobAt (1086, 376, 110, 62));
    jointButton.setBounds (gelAt (624, 504, 132, 28));
    autoButton.setBounds (gelAt (772, 504, 76, 28));
    lossMode.setBounds (gelAt (948, 504, 192, 28));
    listen.setBounds (gelAt (672, 548, 468, 28));

    // ---- global: signal chain | emphasis | input, output, mix | levels
    chainView.setBounds (20, 656, 380, 88);
    emphLow.setBounds (knobAt (458, 648, 66, 46));
    emphLowFreq.setBounds (knobAt (524, 648, 66, 46));
    emphHigh.setBounds (knobAt (590, 648, 66, 46));
    emphHighFreq.setBounds (knobAt (656, 648, 66, 46));
    input.setBounds (knobAt (752, 638, 76, 54));
    output.setBounds (knobAt (828, 638, 76, 54));
    mix.setBounds (knobAt (904, 638, 76, 54));
    calibrationLabel.setBounds (1024, captionTop - 1, 130, 19);
    meters.setBounds (960, 652, 196, 44);
    latencyArea = { 960, 706, 96, 26 };
    lowLatencyButton.setBounds (gelAt (1058, 706, 96, 26));
}

//==============================================================================
void MainView::showPresetMenu()
{
    proc.undoHistory.beginEdit();

    juce::PopupMenu menu;
    menu.setLookAndFeel (&lnf);
    const auto& factory = PresetManager::factoryPresets();
    juce::StringArray categories;
    std::vector<juce::PopupMenu> sub;

    for (size_t i = 0; i < factory.size(); ++i)
    {
        int c = categories.indexOf (factory[i].category);

        if (c < 0)
        {
            categories.add (factory[i].category);
            sub.emplace_back();
            c = categories.size() - 1;
        }

        sub[(size_t) c].addItem (1000 + (int) i, factory[i].name, true, factory[i].name == proc.presets.getCurrentName());
    }

    menu.addSectionHeader ("Factory presets");

    for (int c = 0; c < categories.size(); ++c)
        menu.addSubMenu (categories[c], sub[(size_t) c]);

    const auto user = proc.presets.getUserPresetFiles();
    juce::PopupMenu userMenu;

    for (int i = 0; i < user.size(); ++i)
        userMenu.addItem (2000 + i, user[i].getFileNameWithoutExtension(), true,
                          user[i].getFileNameWithoutExtension() == proc.presets.getCurrentName());

    if (user.isEmpty())
        userMenu.addItem (-1, "No user presets yet", false);

    menu.addSeparator();
    menu.addSubMenu ("User presets", userMenu);
    menu.addSeparator();
    menu.addItem (1, "Save preset...");
    menu.addItem (2, "Show preset folder");
    menu.addItem (3, "Reset to default");

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&presetButton),
                        [safe = juce::Component::SafePointer<MainView> (this), user] (int result)
                        {
                            if (safe == nullptr || result == 0)
                                return;

                            auto& presets = safe->proc.presets;

                            if (result >= 2000)        presets.loadUserPreset (user[result - 2000]);
                            else if (result >= 1000)   presets.loadFactoryPreset (result - 1000);
                            else if (result == 1)      safe->beginSavePreset();
                            else if (result == 2)
                            {
                                presets.getUserPresetFolder().createDirectory();
                                presets.getUserPresetFolder().revealToUser();
                            }
                            else if (result == 3)      presets.resetToDefault();

                            safe->updateHeader();
                        });
}

void MainView::beginSavePreset()
{
    // The field stays; the name is typed in it
    presetButton.setEditing (true);
    presetNameEditor.setText (proc.presets.getCurrentName() == "Default" ? juce::String() : proc.presets.getCurrentName(), false);
    presetNameEditor.setVisible (true);
    presetNameEditor.grabKeyboardFocus();
    presetNameEditor.selectAll();
}

void MainView::finishSavePreset (bool save)
{
    if (! presetNameEditor.isVisible())
        return;

    presetNameEditor.setVisible (false);
    presetButton.setEditing (false);

    if (save && proc.presets.saveUserPreset (presetNameEditor.getText()))
        updateHeader();
}

void MainView::showMainMenu()
{
    juce::PopupMenu menu;
    menu.setLookAndFeel (&lnf);
    menu.addItem (1, "User manual (svenska)");
    menu.addItem (2, "About Slitage");

    const bool canUpdate = proc.updates->getStatus().state != update::Service::State::notConfigured;
    menu.addSeparator();
    menu.addItem (3, "Check for updates...", canUpdate);
    menu.addItem (4, "Check for updates automatically", canUpdate, canUpdate && proc.updates->isAutomaticCheckEnabled());

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&menuButton),
                        [safe = juce::Component::SafePointer<MainView> (this)] (int result)
                        {
                            if (safe == nullptr)
                                return;

                            if (result == 3)
                                safe->checkForUpdatesNow();
                            else if (result == 4)
                                safe->proc.updates->setAutomaticCheckEnabled (! safe->proc.updates->isAutomaticCheckEnabled());
                            else if (result == 1)
                                safe->openManual();
                            else if (result == 2)
                                juce::AlertWindow::showAsync (juce::MessageBoxOptions()
                                                                  .withIconType (juce::MessageBoxIconType::NoIcon)
                                                                  .withTitle ("Slitage " + juce::String (params::versionString))
                                                                  .withMessage ("A compact cassette deck and a perceptual audio codec: the tape "
                                                                                "modelled from its physics, the codec from how such codecs are "
                                                                                "built.\n\nKompass. Built with JUCE (AGPLv3). Source code: "
                                                                                "github.com/banlukcodes/Slitage")
                                                                  .withButton ("OK", 1)
                                                                  .withAssociatedComponent (safe.getComponent()),
                                                              nullptr);
                        });
}

void MainView::showCalibrationMenu()
{
    juce::PopupMenu menu;
    menu.setLookAndFeel (&lnf);
    menu.addSectionHeader ("0 VU (the tape's reference level, 200 nWb/m)");
    const double current = proc.getCalibration();
    const auto& choices = SlitageAudioProcessor::calibrationChoices();

    for (size_t i = 0; i < choices.size(); ++i)
    {
        const double v = choices[i];
        auto name = signedWhole (juce::roundToInt (v)) + " dBFS";

        if (dsp::exactly (v, -20.0))   name << "   SMPTE RP 155";
        if (dsp::exactly (v, -18.0))   name << "   EBU R 68";

        menu.addItem (1 + (int) i, name, true, dsp::exactly (v, current));
    }

    const bool isDefault = dsp::exactly (SlitageAudioProcessor::getDefaultCalibration(), current);
    menu.addSeparator();
    menu.addItem (100, "Use " + signedWhole (juce::roundToInt (current)) + " dBFS for new instances", ! isDefault, isDefault);

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&calibrationLabel),
                        [safe = juce::Component::SafePointer<MainView> (this)] (int result)
                        {
                            if (safe == nullptr || result == 0)
                                return;

                            const auto& values = SlitageAudioProcessor::calibrationChoices();

                            if (result == 100)
                                SlitageAudioProcessor::setDefaultCalibration (safe->proc.getCalibration());
                            else if (result >= 1 && result <= (int) values.size())
                                safe->proc.setCalibration (values[(size_t) result - 1]);

                            safe->updateSections();
                        });
}

void MainView::openManual()
{
    auto file = juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("Slitage").getChildFile ("Slitage-manual.html");
    file.getParentDirectory().createDirectory();
    file.replaceWithData (BinaryData::Slitagemanual_html, (size_t) BinaryData::Slitagemanual_htmlSize);
    file.startAsProcess();
}

//==============================================================================
juce::Rectangle<float> MainView::wordmarkBounds()
{
    static const float right = wordmarkRight ("Slitage", wordmarkArea, wordmarkInk);
    return wordmarkArea.withRight (right);
}

void MainView::showUpdateForSnapshot (const update::Service::Status& status)
{
    updateOverride = status;
    updateUpdateButton();
}

update::Service::Status MainView::currentUpdateStatus() const
{
    return updateOverride.has_value() ? *updateOverride : proc.updates->getStatus();
}

void MainView::updateUpdateButton()
{
    using State = update::Service::State;
    const auto s = currentUpdateStatus();
    const auto version = shortVersion (s.release.version);
    juce::String text, tip;

    switch (s.state)
    {
        case State::available:
            text = "Update " + version;
            tip = "Slitage " + version + " is available. Click to see what's new and install it.";
            break;

        case State::downloading:
            text = "Updating " + juce::String (juce::roundToInt (s.progress * 100.0f)) + " %";
            tip = "Downloading Slitage " + version + "...";
            break;

        case State::installing:
            text = "Installing";
            tip = "Installing Slitage " + version + "...";
            break;

        case State::installed:
            text = "Restart DAW";
            tip = "Slitage " + version + " is installed. Quit and reopen your DAW to use it.";
            break;

        case State::notConfigured:
        case State::idle:
            break;
    }

    if (text != shownUpdateText)
    {
        shownUpdateText = text;
        updateButton.setButtonText (text);
        updateButton.setTooltip (tip);
        updateButton.setVisible (text.isNotEmpty());
    }

    // Answers to what was started in this window
    if (awaitingInstall && s.installsFinished != installsBefore)
    {
        awaitingInstall = false;

        if (s.installError.isEmpty())
            showRestartMessage (s.release);
        else
            showInstallFailed (s.installError);
    }

    if (awaitingCheck && s.checksFinished != checksBefore)
    {
        awaitingCheck = false;

        switch (s.state)
        {
            case State::available:      confirmInstall (s.release); break;
            case State::installed:      showRestartMessage (s.release); break;
            case State::downloading:
            case State::installing:     break;
            case State::notConfigured:
            case State::idle:
                if (s.checkError.isNotEmpty())
                    showMessage ("Could not check for updates", s.checkError);
                else
                    showMessage ("Slitage is up to date", "You have the newest version, " + proc.updates->getCurrentVersion() + ".");
                break;
        }
    }
}

void MainView::updateButtonClicked()
{
    using State = update::Service::State;
    const auto s = currentUpdateStatus();

    switch (s.state)
    {
        case State::available:      confirmInstall (s.release); break;
        case State::installed:      showRestartMessage (s.release); break;
        case State::downloading:
        case State::installing:
        case State::notConfigured:
        case State::idle:           break;
    }
}

void MainView::checkForUpdatesNow()
{
    awaitingCheck = true;
    checksBefore = proc.updates->getStatus().checksFinished;
    proc.updates->checkNow();
}

void MainView::confirmInstall (const update::Release& newRelease)
{
    juce::String message;
    message << "You have Slitage " << proc.updates->getCurrentVersion() << ".";

    if (newRelease.notes.isNotEmpty())
        message << "\n\nWhat's new:\n" << newRelease.notes;

    message << "\n\nSlitage downloads the update and installs it for all your DAWs. Afterwards, quit and reopen "
               "Logic or the DAW you use. Your projects keep their settings, but a new version can sound slightly different.";

    juce::AlertWindow::showAsync (juce::MessageBoxOptions()
                                      .withIconType (juce::MessageBoxIconType::NoIcon)
                                      .withTitle ("Slitage " + shortVersion (newRelease.version) + " is available")
                                      .withMessage (message)
                                      .withButton ("Install", 1)
                                      .withButton ("Later", 0)
                                      .withAssociatedComponent (this),
                                  [safe = juce::Component::SafePointer<MainView> (this)] (int result)
                                  {
                                      if (safe != nullptr && result == 1)
                                          safe->startInstall();
                                  });
}

void MainView::startInstall()
{
    awaitingInstall = true;
    installsBefore = proc.updates->getStatus().installsFinished;
    proc.updates->installAvailable();
}

void MainView::showRestartMessage (const update::Release& newRelease)
{
    showMessage ("Slitage " + shortVersion (newRelease.version) + " is installed",
                 "Quit and reopen Logic or the DAW you use to start using it. "
                 "Until then, the Slitage that is already open keeps working as before.");
}

void MainView::showInstallFailed (const juce::String& error)
{
    juce::AlertWindow::showAsync (juce::MessageBoxOptions()
                                      .withIconType (juce::MessageBoxIconType::WarningIcon)
                                      .withTitle ("The update could not be installed")
                                      .withMessage (error + "\n\nYou can also download it from the release page "
                                                            "and run \"Installera Slitage\" as usual.")
                                      .withButton ("Open download page", 1)
                                      .withButton ("Close", 0)
                                      .withAssociatedComponent (this),
                                  [page = proc.updates->getReleasePage()] (int result)
                                  {
                                      if (result == 1)
                                          juce::URL (page).launchInDefaultBrowser();
                                  });
}

void MainView::showMessage (const juce::String& title, const juce::String& message)
{
    juce::AlertWindow::showAsync (juce::MessageBoxOptions()
                                      .withIconType (juce::MessageBoxIconType::NoIcon)
                                      .withTitle (title)
                                      .withMessage (message)
                                      .withButton ("OK", 1)
                                      .withAssociatedComponent (this),
                                  nullptr);
}

//==============================================================================
SlitageAudioProcessorEditor::SlitageAudioProcessorEditor (SlitageAudioProcessor& p)
    : AudioProcessorEditor (&p), proc (p), view (p, lnf)
{
    setLookAndFeel (&lnf);
    addAndMakeVisible (view);
    addMouseListener (this, true);   // every click starts a possible undo step

    // The window keeps the proportions of the layout; everything scales with it. The stored size is read
    // first: setting the resize limits already resizes the editor, and resized() stores the new size.
    constexpr double aspect = (double) MainView::logicalWidth / (double) MainView::logicalHeight;
    const int w = juce::jlimit (1000, 2330, proc.editorWidth);
    setResizable (true, true);
    setResizeLimits (1000, juce::roundToInt (1000.0 / aspect), 2330, juce::roundToInt (2330.0 / aspect));

    if (auto* constrainer = getConstrainer())
        constrainer->setFixedAspectRatio (aspect);

    setSize (w, juce::roundToInt (w / aspect));

    lastTickTime = openedAt = juce::Time::getMillisecondCounterHiRes();
    startTimerHz (60);
}

SlitageAudioProcessorEditor::~SlitageAudioProcessorEditor()
{
    stopTimer();
    removeMouseListener (this);
    setLookAndFeel (nullptr);
}

void SlitageAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.fillAll (findColour (juce::ResizableWindow::backgroundColourId));
}

void SlitageAudioProcessorEditor::resized()
{
    proc.editorWidth = getWidth();
    proc.editorHeight = getHeight();

    const float scale = juce::jmin ((float) getWidth() / (float) MainView::logicalWidth, (float) getHeight() / (float) MainView::logicalHeight);
    const float x = ((float) getWidth() - (float) MainView::logicalWidth * scale) * 0.5f;
    const float y = ((float) getHeight() - (float) MainView::logicalHeight * scale) * 0.5f;
    view.setBounds (0, 0, MainView::logicalWidth, MainView::logicalHeight);
    view.setTransform (juce::AffineTransform::scale (scale).translated (x, y));
}

void SlitageAudioProcessorEditor::mouseDown (const juce::MouseEvent&)
{
    proc.undoHistory.beginEdit();
}

void SlitageAudioProcessorEditor::timerCallback()
{
    const double now = juce::Time::getMillisecondCounterHiRes();
    const float dt = (float) juce::jlimit (0.001, 0.1, (now - lastTickTime) * 0.001);
    lastTickTime = now;
    tick (dt);

    // Updates: show one that was found earlier right away, and look online (at most once a day) a little
    // after the window has opened. Only from the real timer, so tests and hosts that open a window for a
    // moment never go online.
    if (! std::exchange (knownUpdateShown, true))
        proc.updates->showKnownUpdate();

    if (! updateCheckStarted && now - openedAt > 2500.0)
    {
        updateCheckStarted = true;
        proc.updates->checkIfDue();
    }
}

void SlitageAudioProcessorEditor::tick (float dt)
{
    view.tick (dt);
    proc.undoHistory.poll (juce::ModifierKeys::currentModifiers.isAnyMouseButtonDown());
}

void SlitageAudioProcessorEditor::settleForSnapshot (int frames)
{
    for (int i = 0; i < frames; ++i)
        tick (1.0f / 60.0f);
}
