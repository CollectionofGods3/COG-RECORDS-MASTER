#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace
{
struct ParamDef { const char* id; const char* name; float lo, hi, def, skewMid; const char* unit; };

// skewMid > 0 => logarithmic-feeling knob centred on that value.
const ParamDef kParams[] = {
    { "inGain",      "Input Trim",      -24, 24,   0,     0,    "dB" },
    { "hpfFreq",     "Subsonic HPF",     10, 120,  20,    30,   "Hz" },
    { "lowGain",     "Low Shelf",       -12, 12,   0,     0,    "dB" },
    { "lowFreq",     "Low Freq",         30, 400,  100,   100,  "Hz" },
    { "midGain",     "Mid Bell",        -12, 12,   0,     0,    "dB" },
    { "midFreq",     "Mid Freq",        200, 8000, 1500,  1500, "Hz" },
    { "midQ",        "Mid Q",           0.3f, 4,   0.8f,  1,    ""   },
    { "airGain",     "Air",             -12, 12,   0,     0,    "dB" },
    { "airFreq",     "Air Freq",       2000, 16000, 10000, 8000, "Hz" },
    { "compThresh",  "Glue Thresh",     -40, 0,   -12,    0,    "dB" },
    { "compRatio",   "Glue Ratio",        1, 10,   1,     2.5f, ":1" },
    { "compAttack",  "Attack",          0.1f, 100, 20,    15,   "ms" },
    { "compRelease", "Release",          10, 1000, 200,   200,  "ms" },
    { "compMakeup",  "Makeup",            0, 18,   0,     0,    "dB" },
    { "compMix",     "Glue Mix",          0, 100,  100,   0,    "%"  },
    { "satDrive",    "Color Drive",       0, 100,  0,     0,    "%"  },
    { "satMix",      "Color Mix",         0, 100,  100,   0,    "%"  },
    { "width",       "Stereo Width",      0, 200,  100,   0,    "%"  },
    { "monoBelow",   "Mono Bass <",       0, 300,  0,     0,    "Hz" },
    { "limDrive",    "Limiter Drive",   -12, 24,   0,     0,    "dB" },
    { "limCeiling",  "Ceiling",          -3, 0,   -1,     0,    "dBTP" },
    { "limRelease",  "Lim Release",       1, 1000, 100,   80,   "ms" },
};
} // namespace

juce::AudioProcessorValueTreeState::ParameterLayout ApexMasterProcessor::createLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    for (const auto& d : kParams)
    {
        juce::NormalisableRange<float> r (d.lo, d.hi, 0.0f);
        if (d.skewMid > 0) r.setSkewForCentre (d.skewMid);
        const juce::String unit (d.unit);
        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { d.id, 1 }, d.name, r, d.def,
            juce::AudioParameterFloatAttributes().withLabel (unit).withStringFromValueFunction (
                [unit] (float v, int) {
                    const int dp = std::abs (v) >= 100 ? 0 : (std::abs (v) >= 10 ? 1 : 2);
                    return juce::String (v, dp) + " " + unit;
                })));
    }
    juce::StringArray targets;
    for (auto& t : apex::getTargets()) targets.add (t.name);
    layout.add (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { "target", 1 }, "Target", targets, 0));
    return layout;
}

ApexMasterProcessor::ApexMasterProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "STATE", createLayout())
{
}

bool ApexMasterProcessor::isBusesLayoutSupported (const BusesLayout& l) const
{
    const auto out = l.getMainOutputChannelSet();
    return (out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo())
        && out == l.getMainInputChannelSet();
}

apex::ChainParams ApexMasterProcessor::readParams() const
{
    auto v = [this] (const char* id) { return apvts.getRawParameterValue (id)->load(); };
    apex::ChainParams p;
    p.inGain = v ("inGain");   p.hpfFreq = v ("hpfFreq");
    p.lowGain = v ("lowGain"); p.lowFreq = v ("lowFreq");
    p.midGain = v ("midGain"); p.midFreq = v ("midFreq"); p.midQ = v ("midQ");
    p.airGain = v ("airGain"); p.airFreq = v ("airFreq");
    p.compThresh = v ("compThresh"); p.compRatio = v ("compRatio"); p.compAttack = v ("compAttack");
    p.compRelease = v ("compRelease"); p.compMakeup = v ("compMakeup"); p.compMix = v ("compMix");
    p.satDrive = v ("satDrive"); p.satMix = v ("satMix");
    p.width = v ("width"); p.monoBelow = v ("monoBelow");
    p.limDrive = v ("limDrive"); p.limCeiling = v ("limCeiling"); p.limRelease = v ("limRelease");
    return p;
}

void ApexMasterProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    const int nch = getTotalNumOutputChannels();
    chain.prepare (sampleRate, std::max (samplesPerBlock, 64), nch);
    chain.setParams (readParams());
    meter.prepare (sampleRate, nch);
    setLatencySamples (chain.getLatency());   // host delay compensation
}

void ApexMasterProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    for (int c = getTotalNumInputChannels(); c < getTotalNumOutputChannels(); ++c)
        buffer.clear (c, 0, buffer.getNumSamples());

    chain.setParams (readParams());
    chain.process (buffer.getArrayOfWritePointers(), buffer.getNumChannels(), buffer.getNumSamples());
    meter.process (buffer.getArrayOfReadPointers(), buffer.getNumChannels(), buffer.getNumSamples());
    compGr.store (std::min (compGr.load(), chain.getCompGrDb()));
    limGr.store (std::min (limGr.load(), chain.getLimiterGrDb()));
}

void ApexMasterProcessor::setCurrentProgram (int index)
{
    const auto& presets = apex::getPresets();
    if (index < 0 || index >= (int) presets.size()) return;
    currentPreset = index;
    const auto& p = presets[(size_t) index].p;
    const std::pair<const char*, float> vals[] = {
        { "inGain", p.inGain }, { "hpfFreq", p.hpfFreq }, { "lowGain", p.lowGain }, { "lowFreq", p.lowFreq },
        { "midGain", p.midGain }, { "midFreq", p.midFreq }, { "midQ", p.midQ }, { "airGain", p.airGain },
        { "airFreq", p.airFreq }, { "compThresh", p.compThresh }, { "compRatio", p.compRatio },
        { "compAttack", p.compAttack }, { "compRelease", p.compRelease }, { "compMakeup", p.compMakeup },
        { "compMix", p.compMix }, { "satDrive", p.satDrive }, { "satMix", p.satMix }, { "width", p.width },
        { "monoBelow", p.monoBelow }, { "limCeiling", p.limCeiling }, { "limRelease", p.limRelease },
    };   // limDrive deliberately untouched: presets never jump your loudness
    for (auto& [id, val] : vals)
        if (auto* prm = apvts.getParameter (id))
            prm->setValueNotifyingHost (prm->convertTo0to1 (val));
}

const juce::String ApexMasterProcessor::getProgramName (int index)
{
    const auto& presets = apex::getPresets();
    return index >= 0 && index < (int) presets.size() ? presets[(size_t) index].name : "";
}

void ApexMasterProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    if (auto xml = apvts.copyState().createXml()) copyXmlToBinary (*xml, dest);
}

void ApexMasterProcessor::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
        if (xml->hasTagName (apvts.state.getType())) apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

juce::AudioProcessorEditor* ApexMasterProcessor::createEditor() { return new ApexMasterEditor (*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new ApexMasterProcessor(); }
