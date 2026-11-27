#include "PluginEditor.h"

namespace
{
const juce::Colour kBg (0xff111318), kPanel (0xff1b1f27), kAccent (0xffe8b04a), kText (0xffe6e6e6),
                   kDim (0xff8a93a3), kGood (0xff5fd18b), kWarn (0xffe8604a);
}

ApexMasterEditor::ApexMasterEditor (ApexMasterProcessor& p) : AudioProcessorEditor (p), proc (p)
{
    lnf.setColour (juce::Slider::rotarySliderFillColourId, kAccent);
    lnf.setColour (juce::Slider::rotarySliderOutlineColourId, juce::Colour (0xff2c3340));
    lnf.setColour (juce::Slider::thumbColourId, kText);
    lnf.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    lnf.setColour (juce::Slider::textBoxTextColourId, kText);
    lnf.setColour (juce::ComboBox::backgroundColourId, kPanel);
    lnf.setColour (juce::TextButton::buttonColourId, kPanel);
    setLookAndFeel (&lnf);

    const std::vector<std::pair<juce::String, std::vector<const char*>>> layout = {
        { "INPUT",        { "inGain", "hpfFreq" } },
        { "TONE",         { "lowGain", "lowFreq", "midGain", "midFreq", "midQ", "airGain", "airFreq" } },
        { "GLUE COMP",    { "compThresh", "compRatio", "compAttack", "compRelease", "compMakeup", "compMix" } },
        { "ANALOG COLOR", { "satDrive", "satMix" } },
        { "STEREO",       { "width", "monoBelow" } },
        { "TRUE-PEAK LIMITER", { "limDrive", "limCeiling", "limRelease" } },
    };
    for (auto& [title, ids] : layout)
    {
        Section s; s.title = title;
        for (auto* id : ids)
        {
            auto k = std::make_unique<Knob>();
            k->slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 78, 16);
            k->label.setText (proc.apvts.getParameter (id)->getName (32), juce::dontSendNotification);
            k->label.setJustificationType (juce::Justification::centred);
            k->label.setColour (juce::Label::textColourId, kDim);
            k->label.setFont (juce::FontOptions (12.0f));
            addAndMakeVisible (k->slider);
            addAndMakeVisible (k->label);
            k->attach = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (proc.apvts, id, k->slider);
            s.knobs.push_back (std::move (k));
        }
        sections.push_back (std::move (s));
    }

    for (int i = 0; i < proc.getNumPrograms(); ++i) presetBox.addItem (proc.getProgramName (i), i + 1);
    presetBox.setSelectedId (proc.getCurrentProgram() + 1, juce::dontSendNotification);
    presetBox.onChange = [this] { proc.setCurrentProgram (presetBox.getSelectedId() - 1); };
    addAndMakeVisible (presetBox);

    for (auto& t : apex::getTargets()) targetBox.addItem (t.name, targetBox.getNumItems() + 1);
    targetAttach = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (proc.apvts, "target", targetBox);
    addAndMakeVisible (targetBox);

    resetButton.onClick = [this] { proc.meter.requestReset(); };
    addAndMakeVisible (resetButton);

    setSize (1060, 600);
    startTimerHz (15);
}

ApexMasterEditor::~ApexMasterEditor() { setLookAndFeel (nullptr); }

void ApexMasterEditor::resized()
{
    auto r = getLocalBounds().reduced (12);
    auto header = r.removeFromTop (40);
    header.removeFromLeft (230);
    presetBox.setBounds (header.removeFromLeft (230).reduced (4, 6));
    targetBox.setBounds (header.removeFromLeft (330).reduced (4, 6));
    resetButton.setBounds (header.removeFromRight (110).reduced (4, 6));
    r.removeFromTop (6);

    meterArea = r.removeFromRight (230);
    r.removeFromRight (10);

    const int rowH = r.getHeight() / 3;
    const std::vector<std::vector<int>> rows = { { 0, 1 }, { 2, 3 }, { 4, 5 } };
    for (auto& row : rows)
    {
        auto rowR = r.removeFromTop (rowH).reduced (0, 4);
        int total = 0;
        for (int i : row) total += (int) sections[(size_t) i].knobs.size();
        const int full = rowR.getWidth();
        for (int i : row)
        {
            auto& s = sections[(size_t) i];
            const int w = full * (int) s.knobs.size() / total;
            s.bounds = rowR.removeFromLeft (w).reduced (4, 0);
            auto inner = s.bounds.reduced (6).withTrimmedTop (18);
            const int kw = inner.getWidth() / (int) s.knobs.size();
            for (auto& k : s.knobs)
            {
                auto kr = inner.removeFromLeft (kw);
                k->label.setBounds (kr.removeFromTop (16));
                k->slider.setBounds (kr.reduced (2));
            }
        }
    }
}

void ApexMasterEditor::paint (juce::Graphics& g)
{
    g.fillAll (kBg);
    g.setColour (kAccent);
    g.setFont (juce::FontOptions (22.0f, juce::Font::bold));
    g.drawText ("APEX MASTER", 16, 12, 220, 34, juce::Justification::centredLeft);

    for (auto& s : sections)
    {
        g.setColour (kPanel);
        g.fillRoundedRectangle (s.bounds.toFloat(), 8.0f);
        g.setColour (kDim);
        g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
        g.drawText (s.title, s.bounds.reduced (10, 4).removeFromTop (16), juce::Justification::centredLeft);
    }

    // --- Meter panel
    g.setColour (kPanel);
    g.fillRoundedRectangle (meterArea.toFloat(), 8.0f);
    auto m = meterArea.reduced (14);
    const auto& tgt = apex::getTargets()[(size_t) proc.apvts.getRawParameterValue ("target")->load()];
    const float ceil = proc.apvts.getRawParameterValue ("limCeiling")->load();

    auto row = [&] (const juce::String& name, const juce::String& val, juce::Colour c, float size = 20.0f) {
        g.setColour (kDim);
        g.setFont (juce::FontOptions (11.0f));
        g.drawText (name, m.removeFromTop (14), juce::Justification::centredLeft);
        g.setColour (c);
        g.setFont (juce::FontOptions (size, juce::Font::bold));
        g.drawText (val, m.removeFromTop ((int) size + 6), juce::Justification::centredLeft);
        m.removeFromTop (4);
    };
    auto fmt = [] (float v, const char* u) { return v <= -69.9f ? juce::String ("--") : juce::String (v, 1) + " " + u; };

    const float delta = integ > -69.9f ? tgt.lufs - integ : 0.0f;
    const bool onTarget = integ > -69.9f && std::abs (delta) <= 0.5f;
    row ("INTEGRATED", fmt (integ, "LUFS"), onTarget ? kGood : kText, 30.0f);
    row ("SHORT-TERM", fmt (st, "LUFS"), kText);
    row ("MOMENTARY", fmt (mom, "LUFS"), kText);
    row ("TRUE PEAK (MAX)", tp < -100 ? juce::String ("--") : juce::String (tp, 2) + " dBTP", tp > ceil + 0.01f ? kWarn : kGood);
    row ("LOUDNESS RANGE", juce::String (lra, 1) + " LU", kText);
    row ("GAIN REDUCTION  comp / limit", juce::String (cGr, 1) + " / " + juce::String (lGr, 1) + " dB",
         lGr < -4.0f ? kWarn : kText, 16.0f);
    row ("TO HIT TARGET (" + juce::String (tgt.lufs, 0) + " LUFS)",
         integ > -69.9f ? (onTarget ? juce::String ("ON TARGET") : juce::String (delta > 0 ? "+" : "") + juce::String (delta, 1) + " dB drive")
                        : juce::String ("play the full song"),
         onTarget ? kGood : kAccent, 16.0f);
}

void ApexMasterEditor::timerCallback()
{
    mom = proc.meter.getMomentary();
    st = proc.meter.getShortTerm();
    integ = proc.meter.getIntegrated();
    tp = proc.meter.getTruePeakDb();
    lra = proc.meter.getLRA();
    cGr = proc.compGr.exchange (0.0f);
    lGr = proc.limGr.exchange (0.0f);
    repaint (meterArea);
}
