#include "PluginEditor.h"

#include "gui/Silver.h"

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
}

//==============================================================================
MainView::MainView (SlitageAudioProcessor& p, juce::LookAndFeel& l)
    : proc (p), lnf (l),
      tubePower (p.apvts, params::tubeOn, "Tube on/off", Palette::tube),
      tubeType (param (p, params::tubeType),
                { { "PREAMP", { "12AX7", "12AT7", "12AU7" }, 3.0f }, { "POWER", { "6L6GC", "EL34" }, 2.0f } },
                Palette::tube),
      tubeDrive (p.apvts, params::tubeDrive, "DRIVE", Palette::tube),
      tubeBias (p.apvts, params::tubeBias, "BIAS", Palette::tube, true),
      tubeMeter (p),
      tapePower (p.apvts, params::tapeOn, "Tape on/off", Palette::tape),
      tapeSpeed (param (p, params::tapeSpeed),
                 { { "CASSETTE", { "1.875 ips" }, 1.3f }, { "REEL TO REEL", { "3.75", "7.5", "15", "30 ips" }, 4.0f } },
                 Palette::tape),
      tapeDrive (p.apvts, params::tapeDrive, "DRIVE", Palette::tape),
      tapeBias (p.apvts, params::tapeBias, "BIAS", Palette::tape, true),
      tapeWow (p.apvts, params::tapeWow, "WOW", Palette::tape),
      tapeFlutter (p.apvts, params::tapeFlutter, "FLUTTER", Palette::tape),
      tapeNoise (p.apvts, params::tapeNoise, "HISS", Palette::tape),
      tapeScope (p),
      codecPower (p.apvts, params::codecOn, "Codec on/off", Palette::codec),
      blockChoice (param (p, params::block), { "1.3", "2.7", "5.3", "10.7", "21.3 ms" }, Palette::codec),
      lossMode (param (p, params::lossMode), { "GAP", "REPEAT" }, Palette::codec),
      listen (param (p, params::removed), { "DECODED", "REMOVED" }, Palette::codec),
      bitrate (p.apvts, params::bitrate, "BITRATE", Palette::codec),
      bandwidth (p.apvts, params::bandwidth, "BANDWIDTH", Palette::codec),
      packetLoss (p.apvts, params::packetLoss, "PACKET LOSS", Palette::codec),
      jitter (p.apvts, params::jitter, "JITTER", Palette::codec),
      goniometer (p),
      chainView (p),
      emphLow (p.apvts, params::emphLow, "LOW", Palette::global, true),
      emphLowFreq (p.apvts, params::emphLowFreq, "FREQ", Palette::global),
      emphHigh (p.apvts, params::emphHigh, "HIGH", Palette::global, true),
      emphHighFreq (p.apvts, params::emphHighFreq, "FREQ", Palette::global),
      input (p.apvts, params::input, "INPUT", Palette::global, true),
      output (p.apvts, params::output, "OUTPUT", Palette::global, true),
      mix (p.apvts, params::mix, "MIX", Palette::global),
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
             &tubePower, &tubeType, &tubeDrive, &tubeBias, &tubeMeter,
             &tapePower, &tapeSpeed, &tapeDrive, &tapeBias, &tapeWow, &tapeFlutter, &tapeNoise, &tapeScope,
             &codecPower, &blockChoice, &lossMode, &listen, &bitrate, &bandwidth, &packetLoss, &jitter, &jointButton, &autoButton, &goniometer,
             &chainView, &emphLow, &emphLowFreq, &emphHigh, &emphHighFreq, &input, &output, &mix, &meters, &calibrationLabel,
             &lowLatencyButton })
        addAndMakeVisible (c);

    addChildComponent (presetNameEditor);

    // The displays are opaque: each paints the plate it is set into from the same picture as the window
    for (auto* display : std::initializer_list<PlateDisplay*> { &tubeMeter, &tapeScope, &goniometer })
        display->paintPlate = [this] (juce::Graphics& g) { drawBackdrop (g); };

    // A value typed under a knob is an undo step of its own, also when it is set by a click on another control
    for (auto* k : { &tubeDrive, &tubeBias, &tapeDrive, &tapeBias, &tapeWow, &tapeFlutter, &tapeNoise, &bitrate, &bandwidth,
                     &packetLoss, &jitter, &emphLow, &emphLowFreq, &emphHigh, &emphHighFreq, &input, &output, &mix })
    {
        k->onBeginEdit = [this] { proc.undoHistory.beginEdit(); };
        k->onEndEdit = [this] { proc.undoHistory.poll (false); };
    }

    // ---- what each control does (shown when the pointer rests on it) -----------------------
    tubePower.setTooltip ("Tube on/off (10 ms fade).");
    tubeType.setTooltip (utf8 ("Preamp: a triode, each at its own operating point: 12AX7 (\u03bc 100), 12AT7 (\u03bc 60), 12AU7 (\u03bc 21.5). "
                               "Power: a push-pull pair of output tubes in class AB1, fitted to their data sheets."));
    tubeDrive.slider.setTooltip ("Level at the grid. The output is level-matched at 0 VU.");
    tubeBias.slider.setTooltip ("Operating point: cold (-) towards cut-off, hot (+) towards grid current.");

    tapePower.setTooltip ("Tape on/off (10 ms fade).");
    tapeSpeed.setTooltip (utf8 ("Speed and equalisation: 1 7/8 ips IEC 120 \u00b5s, 3 3/4 NAB 90 \u00b5s, 7 1/2 IEC 70 \u00b5s, "
                                "15 IEC 35 \u00b5s, 30 AES 17.5 \u00b5s."));
    tapeDrive.slider.setTooltip ("Record level relative to the operating level. The output is level-matched.");
    tapeBias.slider.setTooltip ("Bias current: under (-) brighter with more distortion, over (+) cleaner and duller.");
    tapeWow.slider.setTooltip ("Slow speed variation (0.4 to 1.6 Hz). 100 % = 2.5 % peak; limited to 0.5 % in low latency.");
    tapeFlutter.slider.setTooltip ("Fast speed variation (6 to 31 Hz). 100 % = 0.6 % peak.");
    tapeNoise.slider.setTooltip ("Hiss in dBFS RMS at drive 0 dB, shaped by the playback equalisation.");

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

    emphLow.slider.setTooltip ("Low shelf before the tube and the tape, the exact opposite after: more drives the bass harder.");
    emphLowFreq.slider.setTooltip ("Frequency of the low shelf (half its gain).");
    emphHigh.slider.setTooltip ("High shelf before the tube and the tape, the exact opposite after: the treble saturates sooner, with less hiss.");
    emphHighFreq.slider.setTooltip ("Frequency of the high shelf (half its gain).");
    input.slider.setTooltip ("Level into the chain.");
    output.slider.setTooltip ("Output level.");
    mix.slider.setTooltip ("Dry/wet, time-aligned.");
    bypassButton.setTooltip ("Bypass at the same latency.");
    lowLatencyButton.setTooltip ("Low latency for tracking: the codec leaves the chain and the wow is limited to 0.5 %. "
                                 "Saved with the session, not with presets.");
    calibrationLabel.setTooltip ("Calibration: the level the tube and the tape treat as 0 VU. Saved with the session, not with presets.");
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

    bypassButton.setColour (juce::TextButton::buttonOnColourId, Palette::warn);
    jointButton.setColour (juce::TextButton::buttonOnColourId, Palette::codec);
    autoButton.setColour (juce::TextButton::buttonOnColourId, Palette::codec);
    bypassAttachment = std::make_unique<ButtonAttachment> (p.apvts, params::bypass, bypassButton);
    jointAttachment = std::make_unique<ButtonAttachment> (p.apvts, params::jointStereo, jointButton);

    autoButton.setClickingTogglesState (false);
    autoButton.onClick = [this] { setAutoBandwidth (! autoButton.getToggleState()); };

    lowLatencyButton.setClickingTogglesState (false);
    lowLatencyButton.setColour (juce::TextButton::buttonOnColourId, Palette::global);
    lowLatencyButton.onClick = [this] { proc.setLowLatency (! proc.isLowLatency()); updateSections(); };
    calibrationLabel.onClick = [this] { showCalibrationMenu(); };
    autoAttachment.sendInitialUpdate();
    bandwidth.setValueText ([this] { return autoBandwidthText (proc); });

    // ---- header -------------------------------------------------------------------------------
    presetButton.setColour (juce::TextButton::textColourOffId, Palette::text);
    presetButton.onClick = [this] { showPresetMenu(); };
    prevPreset.onClick = [this] { proc.presets.step (-1); updateHeader(); };
    nextPreset.onClick = [this] { proc.presets.step (1); updateHeader(); };
    saveButton.onClick = [this] { beginSavePreset(); };

    abA.setClickingTogglesState (false);
    abB.setClickingTogglesState (false);
    abA.setColour (juce::TextButton::buttonOnColourId, Palette::textDim);   // the active slot: a darker silver key
    abB.setColour (juce::TextButton::buttonOnColourId, Palette::textDim);
    abA.onClick = [this] { proc.presets.selectSlot (0); updateHeader(); };
    abB.onClick = [this] { proc.presets.selectSlot (1); updateHeader(); };
    abCopy.onClick = [this] { proc.presets.copyActiveToOther(); };

    undoButton.onClick = [this] { proc.undoHistory.undo(); updateHeader(); };
    redoButton.onClick = [this] { proc.undoHistory.redo(); updateHeader(); };
    menuButton.onClick = [this] { showMainMenu(); };

    presetNameEditor.setFont (makeFont (14.0f));
    presetNameEditor.setJustification (juce::Justification::centred);
    presetNameEditor.setTextToShowWhenEmpty ("Preset name", Palette::textFaint);
    presetNameEditor.onReturnKey = [this] { finishSavePreset (true); };
    presetNameEditor.onEscapeKey = [this] { finishSavePreset (false); };
    presetNameEditor.onFocusLost = [this] { finishSavePreset (false); };

    shownChain = juce::jlimit (0, dsp::numChainOrders - 1, juce::roundToInt (raw (p, params::chain)));
    setSize (logicalWidth, logicalHeight);
    updateHeader();
    updateSections();
}

MainView::~MainView() = default;

//==============================================================================
void MainView::tick (float dt)
{
    tubeMeter.advance (dt);
    tapeScope.advance (dt);
    goniometer.advance (dt);
    chainView.advance (dt);
    meters.advance (dt);
    updateHeader();
    updateSections();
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
    abCopy.setButtonText (slot == 0 ? "A > B" : "B > A");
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
    const std::array<bool, 3> on { { raw (proc, params::tubeOn) > 0.5f, raw (proc, params::tapeOn) > 0.5f,
                                     raw (proc, params::codecOn) > 0.5f && ! low } };

    bool redraw = false;

    // The tube's band names the stage: the preamp triodes or the push-pull output stage
    if (const bool power = dsp::isPowerTube ((dsp::TubeType) juce::jlimit (0, dsp::numTubeTypes - 1, juce::roundToInt (raw (proc, params::tubeType))));
        power != shownPowerTube)
    {
        shownPowerTube = power;
        redraw = true;
    }

    if (low != shownLowLatency)
    {
        shownLowLatency = low;
        lowLatencyButton.setToggleState (low, juce::dontSendNotification);
        codecPower.setEnabled (! low);
        codecPower.setTooltip (low ? "Out of the chain in low latency." : codecPowerTip);
        redraw = true;   // the codec's band says why it is off
    }

    // The calibration, in the LEVELS row
    if (const double cal = proc.getCalibration(); ! dsp::exactly (cal, shownCalibration))
    {
        shownCalibration = cal;
        calibrationLabel.setText ("0 VU = " + juce::String (juce::roundToInt (cal)) + " dBFS");
    }

    if (on != sectionOn || redraw)
    {
        sectionOn = on;
        const auto alpha = [] (bool o) { return o ? 1.0f : 0.5f; };

        for (auto* c : std::initializer_list<juce::Component*> { &tubeType, &tubeDrive, &tubeBias })
            c->setAlpha (alpha (on[0]));

        for (auto* c : std::initializer_list<juce::Component*> { &tapeSpeed, &tapeDrive, &tapeBias, &tapeWow, &tapeFlutter, &tapeNoise })
            c->setAlpha (alpha (on[1]));

        for (auto* c : std::initializer_list<juce::Component*> { &blockChoice, &lossMode, &listen, &bitrate, &bandwidth, &packetLoss,
                                                                  &jitter, &jointButton, &autoButton })
            c->setAlpha (alpha (on[2]));

        // The emphasis works around the tube and the tape
        for (auto* c : std::initializer_list<juce::Component*> { &emphLow, &emphLowFreq, &emphHigh, &emphHighFreq })
            c->setAlpha (alpha (on[0] || on[1]));

        backdrop.invalidate();   // the bands of the sections turn grey or take their colour again
        repaint();
    }

    // The plates stand in the order of the chain
    const int chain = juce::jlimit (0, dsp::numChainOrders - 1, juce::roundToInt (raw (proc, params::chain)));

    if (chain != shownChain)
    {
        shownChain = chain;
        resized();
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
void MainView::drawBackdrop (juce::Graphics& g)
{
    backdrop.draw (g, getWidth(), getHeight(), [this] (juce::Graphics& bg) { paintBackdrop (bg); });
}

void MainView::paintBackdrop (juce::Graphics& g)
{
    // Crumpled aluminium foil, and on it plates of tarnished silver
    silver::drawFoil (g, getLocalBounds().toFloat(), 606u);

    // The header is a strip of the same silver; its upper corners lie outside the window
    silver::drawPlate (g, headerArea.toFloat().withTop (-30.0f).expanded (30.0f, 0.0f), 14.0f, 505u, 0.85f);

    const uint32_t seeds[] = { 101u, 202u, 303u };
    const juce::Colour colours[] = { Palette::tube, Palette::tape, Palette::codec };

    for (size_t i = 0; i < cards.size(); ++i)
    {
        silver::drawPlate (g, cards[i].toFloat(), 14.0f, seeds[i]);

        // The band with the section's name, in the section's colour (grey when it is off)
        const auto band = bands[i].toFloat();
        const float corner = band.getHeight() * 0.5f;
        const auto colour = sectionOn[i] ? colours[i] : Palette::off;
        g.setGradientFill (metalGradient (colour, band));
        g.fillRoundedRectangle (band, corner);
        drawSheen (g, band, corner, 0.3f);
        g.setColour (colour.darker (0.6f).withAlpha (0.5f));
        g.drawRoundedRectangle (band.reduced (0.5f), corner, 1.0f);
    }

    silver::drawPlate (g, globalCard.toFloat(), 14.0f, 404u);
}

void MainView::paint (juce::Graphics& g)
{
    drawBackdrop (g);

    // ---- the cat and the name, engraved in the header
    const auto brand = headerArea.reduced (20, 0).removeFromLeft (240).toFloat();
    constexpr float logoHeight = 36.0f;
    const float logoWidth = catLogoWidth (logoHeight);
    const juce::Rectangle<float> logo (brand.getX(), brand.getCentreY() - logoHeight * 0.5f - 1.0f, logoWidth, logoHeight);
    const auto word = brand.withTrimmedLeft (logoWidth + 11.0f);

    g.setColour (juce::Colours::white.withAlpha (0.7f));   // the lit lower edge of the engraving
    drawCatLogo (g, logo.translated (0.0f, 1.0f));
    drawWordmark (g, "Slitage", word.translated (0.0f, 1.0f), 25.0f);
    g.setColour (Palette::text);
    drawCatLogo (g, logo);
    drawWordmark (g, "Slitage", word, 25.0f);

    // ---- the names of the sections on their bands
    const char* titles[] = { "TUBE", "TAPE", "CODEC" };
    const char* subtitles[] = { shownPowerTube ? "push-pull power stage" : "triode gain stage", "magnetic tape machine", "perceptual audio codec" };
    const auto titleFont = makeFont (12.5f, "Bold").withExtraKerningFactor (0.14f);

    for (size_t i = 0; i < cards.size(); ++i)
    {
        auto text = bands[i].toFloat().reduced (14.0f, 0.0f);
        const auto subtitleArea = text.withTrimmedLeft (juce::GlyphArrangement::getStringWidth (titleFont, titles[i]) + 10.0f).withTrimmedRight (30.0f);
        g.setFont (titleFont);
        g.setColour (juce::Colours::black.withAlpha (0.25f));
        g.drawText (titles[i], text.translated (0.0f, 1.0f), juce::Justification::centredLeft, false);
        g.setColour (juce::Colours::white);
        g.drawText (titles[i], text, juce::Justification::centredLeft, false);
        g.setColour (juce::Colours::white.withAlpha (0.88f));
        g.setFont (makeFont (11.5f, "Medium"));
        const bool outOfChain = i == 2 && shownLowLatency;
        g.drawText (sectionOn[i] ? subtitles[i] : (outOfChain ? "off in low-latency mode" : "off"), subtitleArea,
                    juce::Justification::centredLeft, false);
    }

    // ---- labels engraved in the silver
    const auto labelFont = makeFont (11.0f, true).withExtraKerningFactor (0.1f);
    auto engraved = [&] (const juce::String& text, juce::Rectangle<int> area)
    {
        g.setFont (labelFont);
        g.setColour (juce::Colours::white.withAlpha (0.55f));
        g.drawText (text, area.translated (0, 1), juce::Justification::centredLeft, false);
        g.setColour (Palette::textDim);
        g.drawText (text, area, juce::Justification::centredLeft, false);
    };

    const char* rowNames[] = { "TYPE", "SPEED", "BLOCK", "LISTEN" };

    for (size_t i = 0; i < rowLabels.size(); ++i)
        engraved (rowNames[i], rowLabels[i]);

    engraved ("SIGNAL CHAIN", chainLabel.withTrimmedLeft (2));
    engraved ("LEVELS", levelLabel);

    // EMPHASIS, with an engraved rule over its four knobs
    engraved ("EMPHASIS", emphasisLabel);
    {
        const float x0 = (float) emphasisLabel.getX() + juce::GlyphArrangement::getStringWidth (labelFont, "EMPHASIS") + 10.0f;
        const float x1 = (float) emphasisLabel.getRight() - 6.0f;
        const float y = (float) emphasisLabel.getCentreY() + 0.5f;
        g.setColour (juce::Colours::white.withAlpha (0.55f));
        g.fillRect (juce::Rectangle<float> (x0, y + 1.0f, x1 - x0, 1.0f));
        g.setColour (Palette::textDim.withAlpha (0.45f));
        g.fillRect (juce::Rectangle<float> (x0, y, x1 - x0, 1.0f));
    }
    g.setColour (Palette::textDim);
    g.setFont (makeFont (11.5f, "Medium"));
    g.drawFittedText (shownLatency, latencyArea, juce::Justification::centredLeft, 1, 0.85f);
}

void MainView::resized()
{
    backdrop.invalidate();
    auto r = getLocalBounds();
    headerArea = r.removeFromTop (54);

    // ---- header
    auto h = headerArea.reduced (16, 12);
    h.removeFromLeft (190);
    menuButton.setBounds (h.removeFromRight (34));
    h.removeFromRight (8);
    bypassButton.setBounds (h.removeFromRight (86));
    h.removeFromRight (14);
    redoButton.setBounds (h.removeFromRight (34));
    h.removeFromRight (4);
    undoButton.setBounds (h.removeFromRight (34));
    h.removeFromRight (14);
    abCopy.setBounds (h.removeFromRight (58));
    h.removeFromRight (4);
    abB.setBounds (h.removeFromRight (30));
    h.removeFromRight (2);
    abA.setBounds (h.removeFromRight (30));
    h.removeFromRight (14);

    auto preset = h.withSizeKeepingCentre (juce::jmin (h.getWidth(), 430), h.getHeight());
    prevPreset.setBounds (preset.removeFromLeft (30));
    preset.removeFromLeft (4);
    saveButton.setBounds (preset.removeFromRight (56));
    preset.removeFromRight (4);
    nextPreset.setBounds (preset.removeFromRight (30));
    preset.removeFromRight (4);
    presetButton.setBounds (preset);
    presetNameEditor.setBounds (preset);

    // ---- global strip at the bottom, the three plates in between, in the order of the chain
    r.removeFromTop (12);
    globalCard = r.removeFromBottom (140).reduced (12, 0).withTrimmedBottom (12);
    auto cardsArea = r.withTrimmedBottom (12).reduced (12, 0);
    constexpr int gap = 12;
    const int available = cardsArea.getWidth() - 2 * gap;
    std::array<int, 3> widths { { juce::roundToInt ((float) available * 0.29f), juce::roundToInt ((float) available * 0.33f), 0 } };
    widths[2] = available - widths[0] - widths[1];

    for (const auto section : dsp::chainOrders[(size_t) shownChain])
    {
        const auto i = (size_t) section;
        cards[i] = cardsArea.removeFromLeft (widths[i]);
        cardsArea.removeFromLeft (gap);
    }

    std::array<juce::Rectangle<int>, 3> displays, controls;

    for (size_t i = 0; i < cards.size(); ++i)
    {
        auto c = cards[i].reduced (14);
        bands[i] = c.removeFromTop (28);
        c.removeFromTop (10);
        controls[i] = c.removeFromBottom (232);
        c.removeFromBottom (12);
        displays[i] = c;
    }

    for (auto [power, i] : { std::pair<PowerButton*, size_t> { &tubePower, 0 }, { &tapePower, 1 }, { &codecPower, 2 } })
        power->setBounds (bands[i].withTrimmedRight (2).removeFromRight (28).reduced (2));

    tubeMeter.setBounds (displays[0]);
    tapeScope.setBounds (displays[1]);
    goniometer.setBounds (displays[2]);

    // ---- tube controls
    {
        auto c = controls[0];
        constexpr int captions = (int) GroupedChoice::captionHeight;   // PREAMP | POWER above the switch
        auto row = c.removeFromTop (captions + 26);
        rowLabels[0] = row.removeFromLeft (54).withTrimmedTop (captions);
        tubeType.setBounds (row);
        c.removeFromTop (8);
        const int w = c.getWidth() / 2;
        tubeDrive.setBounds (c.removeFromLeft (w).withSizeKeepingCentre (w, 150));
        tubeBias.setBounds (c.withSizeKeepingCentre (w, 150));
    }

    // ---- tape controls
    {
        auto c = controls[1];
        constexpr int captions = (int) GroupedChoice::captionHeight;   // CASSETTE | REEL TO REEL above the switch
        auto row = c.removeFromTop (captions + 26);
        rowLabels[1] = row.removeFromLeft (54).withTrimmedTop (captions);
        tapeSpeed.setBounds (row);
        c.removeFromTop (8);
        auto row1 = c.removeFromTop (100);
        tapeDrive.setBounds (row1.removeFromLeft (row1.getWidth() / 2));
        tapeBias.setBounds (row1);
        auto row2 = c;
        const int w = row2.getWidth() / 3;
        tapeWow.setBounds (row2.removeFromLeft (w));
        tapeFlutter.setBounds (row2.removeFromLeft (w));
        tapeNoise.setBounds (row2);
    }

    // ---- codec controls
    {
        auto c = controls[2];
        auto row = c.removeFromTop (26);
        rowLabels[2] = row.removeFromLeft (54);
        blockChoice.setBounds (row);
        c.removeFromTop (10);
        auto knobs = c.removeFromTop (122);
        const int w = knobs.getWidth() / 4;
        bitrate.setBounds (knobs.removeFromLeft (w));
        bandwidth.setBounds (knobs.removeFromLeft (w));
        packetLoss.setBounds (knobs.removeFromLeft (w));
        jitter.setBounds (knobs);
        c.removeFromTop (10);
        auto toggles = c.removeFromTop (26);
        jointButton.setBounds (toggles.removeFromLeft (w).reduced (2, 0));
        autoButton.setBounds (toggles.removeFromLeft (w).reduced (16, 0));
        lossMode.setBounds (toggles.reduced (6, 0));
        c.removeFromTop (10);
        row = c.removeFromTop (26);
        rowLabels[3] = row.removeFromLeft (54);
        listen.setBounds (row);
    }

    // ---- global strip
    {
        auto c = globalCard.reduced (18, 10);
        auto chainArea = c.removeFromLeft (344);
        chainLabel = chainArea.removeFromTop (16);
        chainView.setBounds (chainArea.withTrimmedTop (2));
        c.removeFromLeft (16);

        auto emphasisArea = c.removeFromLeft (256);
        emphasisLabel = emphasisArea.removeFromTop (16);
        const int ew = emphasisArea.getWidth() / 4;

        for (auto* k : { &emphLow, &emphLowFreq, &emphHigh })
            k->setBounds (emphasisArea.removeFromLeft (ew));

        emphHighFreq.setBounds (emphasisArea);
        c.removeFromLeft (16);
        input.setBounds (c.removeFromLeft (78));
        output.setBounds (c.removeFromLeft (78));
        mix.setBounds (c.removeFromLeft (78));
        c.removeFromLeft (20);
        auto labelRow = c.removeFromTop (16);
        calibrationLabel.setBounds (labelRow.removeFromRight (130));
        levelLabel = labelRow;
        meters.setBounds (c.removeFromTop (58));
        lowLatencyButton.setBounds (c.removeFromRight (112).withSizeKeepingCentre (112, 24));
        latencyArea = c;
    }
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
    presetButton.setVisible (false);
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
    presetButton.setVisible (true);

    if (save && proc.presets.saveUserPreset (presetNameEditor.getText()))
        updateHeader();
}

void MainView::showMainMenu()
{
    juce::PopupMenu menu;
    menu.setLookAndFeel (&lnf);
    menu.addItem (1, "User manual (svenska)");
    menu.addItem (2, "About Slitage");

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&menuButton),
                        [safe = juce::Component::SafePointer<MainView> (this)] (int result)
                        {
                            if (safe == nullptr)
                                return;

                            if (result == 1)
                                safe->openManual();
                            else if (result == 2)
                                juce::AlertWindow::showAsync (juce::MessageBoxOptions()
                                                                  .withIconType (juce::MessageBoxIconType::NoIcon)
                                                                  .withTitle ("Slitage " + juce::String (params::versionString))
                                                                  .withMessage ("Tubes (preamp triodes or a push-pull output stage), magnetic tape and a "
                                                                                "perceptual audio codec, each modelled from its physics or its standard.\n\n"
                                                                                "Lindra Audio. Built with JUCE (AGPLv3).")
                                                                  .withButton ("OK", 1)
                                                                  .withAssociatedComponent (safe.getComponent()),
                                                              nullptr);
                        });
}

void MainView::showCalibrationMenu()
{
    juce::PopupMenu menu;
    menu.setLookAndFeel (&lnf);
    menu.addSectionHeader ("0 VU (where the tube and the tape are aligned)");
    const double current = proc.getCalibration();
    const auto& choices = SlitageAudioProcessor::calibrationChoices();

    for (size_t i = 0; i < choices.size(); ++i)
    {
        const double v = choices[i];
        auto name = juce::String (juce::roundToInt (v)) + " dBFS";

        if (dsp::exactly (v, -20.0))   name << "   SMPTE RP 155";
        if (dsp::exactly (v, -18.0))   name << "   EBU R 68";

        menu.addItem (1 + (int) i, name, true, dsp::exactly (v, current));
    }

    const bool isDefault = dsp::exactly (SlitageAudioProcessor::getDefaultCalibration(), current);
    menu.addSeparator();
    menu.addItem (100, "Use " + juce::String (juce::roundToInt (current)) + " dBFS for new instances", ! isDefault, isDefault);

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

    lastTickTime = juce::Time::getMillisecondCounterHiRes();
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
    g.fillAll (Palette::background);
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
