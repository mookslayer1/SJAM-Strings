#include "PluginProcessor.h"
#include "PluginEditor.h"

// ---------------------------------------------------------------- background sample loading
class SJAMStringsProcessor::LoaderThread : public juce::Thread
{
public:
    LoaderThread (SJAMStringsProcessor& p, juce::File f) : juce::Thread ("SJAM Strings sample loader"), owner (p), folder (std::move (f)) {}
    void run() override
    {
        auto res = sjam::loadSampleFolder (folder, [this] { return threadShouldExit(); });
        if (threadShouldExit()) return;
        owner.installSampleSet (res.set, res.message);
    }
private:
    SJAMStringsProcessor& owner;
    juce::File folder;
};

// ---------------------------------------------------------------- parameters
juce::AudioProcessorValueTreeState::ParameterLayout SJAMStringsProcessor::createLayout()
{
    using namespace juce;
    std::vector<std::unique_ptr<RangedAudioParameter>> p;
    auto pct = [] (const char* id, const char* name, float def)
    {
        return std::make_unique<AudioParameterFloat> (ParameterID { id, 1 }, name, NormalisableRange<float> (0.0f, 100.0f, 0.1f), def,
                                                     AudioParameterFloatAttributes().withLabel ("%"));
    };

    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { "engine", 1 }, "Engine (A/B)", StringArray { "A: Modelled", "B: Sampled", "A+B: Layered" }, 0));
    p.push_back (std::make_unique<AudioParameterBool> (ParameterID { "testMode", 1 }, "Test Mode", true));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "attack", 1 }, "Attack", NormalisableRange<float> (1.0f, 120.0f, 0.1f, 0.5f), 10.0f,
                                                        AudioParameterFloatAttributes().withLabel ("ms")));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "release", 1 }, "Release", NormalisableRange<float> (40.0f, 4000.0f, 1.0f, 0.4f), 450.0f,
                                                        AudioParameterFloatAttributes().withLabel ("ms")));
    p.push_back (pct ("bite", "Bite", 60.0f));
    p.push_back (pct ("tone", "Tone", 25.0f));
    p.push_back (pct ("smooth", "Smooth", 60.0f));
    p.push_back (pct ("vibrato", "Vibrato", 60.0f));
    p.push_back (pct ("aftertouch", "Aftertouch", 100.0f));
    p.push_back (pct ("width", "Width", 70.0f));
    p.push_back (pct ("reverb", "Hall", 22.0f));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "velCurve", 1 }, "Velocity Curve", NormalisableRange<float> (-100.0f, 100.0f, 1.0f), 0.0f));
    p.push_back (std::make_unique<AudioParameterInt> (ParameterID { "players", 1 }, "Players", 1, 4, 1));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "output", 1 }, "Output", NormalisableRange<float> (-24.0f, 6.0f, 0.1f), 0.0f,
                                                        AudioParameterFloatAttributes().withLabel ("dB")));
    return { p.begin(), p.end() };
}

SJAMStringsProcessor::SJAMStringsProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "SJAMStrings", createLayout())
{
    pEngine = apvts.getRawParameterValue ("engine");
    pAttack = apvts.getRawParameterValue ("attack");
    pRelease = apvts.getRawParameterValue ("release");
    pBite = apvts.getRawParameterValue ("bite");
    pTone = apvts.getRawParameterValue ("tone");
    pSmooth = apvts.getRawParameterValue ("smooth");
    pVibrato = apvts.getRawParameterValue ("vibrato");
    pWidth = apvts.getRawParameterValue ("width");
    pReverb = apvts.getRawParameterValue ("reverb");
    pOutput = apvts.getRawParameterValue ("output");
    pCurve = apvts.getRawParameterValue ("velCurve");
    pPlayers = apvts.getRawParameterValue ("players");
    pAftertouch = apvts.getRawParameterValue ("aftertouch");

    synth.prepare (44100.0f);
    loadSamples ({});
}

SJAMStringsProcessor::~SJAMStringsProcessor()
{
    if (loader) loader->stopThread (10000);
}

// ---------------------------------------------------------------- samples
juce::File SJAMStringsProcessor::getSampleFolder() const
{
    return customSampleFolder.isNotEmpty() ? juce::File (customSampleFolder) : sjam::defaultSampleFolder();
}

void SJAMStringsProcessor::loadSamples (const juce::File& folder)
{
    if (folder != juce::File())
        customSampleFolder = folder.getFullPathName();

    if (loader) loader->stopThread (10000);
    loading = true;
    {
        const juce::ScopedLock sl (statusLock);
        sampleStatus = "Loading samples...";
    }
    loader = std::make_unique<LoaderThread> (*this, getSampleFolder());
    loader->startThread (juce::Thread::Priority::low);
}

void SJAMStringsProcessor::installSampleSet (std::shared_ptr<sjam::SampleSet> set, const juce::String& msg)
{
    suspendProcessing (true);
    synth.setSampleSet (std::move (set));
    suspendProcessing (false);
    {
        const juce::ScopedLock sl (statusLock);
        sampleStatus = msg;
    }
    loading = false;
}

juce::String SJAMStringsProcessor::getSampleStatus() const
{
    const juce::ScopedLock sl (statusLock);
    return sampleStatus;
}

// ---------------------------------------------------------------- audio
bool SJAMStringsProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    return out == juce::AudioChannelSet::stereo() || out == juce::AudioChannelSet::mono();
}

void SJAMStringsProcessor::prepareToPlay (double sampleRate, int)
{
    synth.prepare ((float) sampleRate);
    pullParams();
}

void SJAMStringsProcessor::pullParams()
{
    sjam::SynthParams p;
    p.engine = juce::jlimit (0, 2, (int) std::lround (pEngine->load()));
    p.attackMs = pAttack->load();
    p.releaseMs = pRelease->load();
    p.bite = pBite->load() * 0.01f;
    p.tone = pTone->load() * 0.01f;
    p.smooth = pSmooth->load() * 0.01f;
    p.vibrato = pVibrato->load() * 0.01f;
    p.width = pWidth->load() * 0.01f;
    p.reverb = pReverb->load() * 0.01f;
    p.outputDb = pOutput->load();
    p.velCurve = pCurve->load() * 0.01f;
    p.players = (int) pPlayers->load();
    p.aftertouch = pAftertouch->load() * 0.01f;
    synth.setParams (p);
}

void SJAMStringsProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    pullParams();

    const int numSamples = buffer.getNumSamples();
    const int numCh = buffer.getNumChannels();
    float* L = buffer.getWritePointer (0);
    float* R = numCh > 1 ? buffer.getWritePointer (1) : nullptr;
    juce::HeapBlock<float> monoScratch;
    if (R == nullptr) { monoScratch.allocate ((size_t) numSamples, true); R = monoScratch.get(); }

    int pos = 0;
    for (const auto meta : midi)
    {
        const int at = juce::jlimit (0, numSamples, meta.samplePosition);
        if (at > pos) { synth.render (L + pos, R + pos, at - pos); pos = at; }

        const auto m = meta.getMessage();
        if (m.isNoteOn())
        {
            synth.noteOn (m.getNoteNumber(), m.getFloatVelocity());
            lastVelocity = m.getFloatVelocity();
        }
        else if (m.isNoteOff()) synth.noteOff (m.getNoteNumber());
        else if (m.isSustainPedalOn()) synth.sustainPedal (true);
        else if (m.isSustainPedalOff()) synth.sustainPedal (false);
        else if (m.isPitchWheel()) synth.pitchBend ((float) (m.getPitchWheelValue() - 8192) / 8192.0f * 2.0f);
        else if (m.isChannelPressure())
        {
            synth.channelPressure ((float) m.getChannelPressureValue() / 127.0f);
            lastPressure = (float) m.getChannelPressureValue() / 127.0f;
        }
        else if (m.isAftertouch())
        {
            synth.polyPressure (m.getNoteNumber(), (float) m.getAfterTouchValue() / 127.0f);
            lastPressure = (float) m.getAfterTouchValue() / 127.0f;
        }
        else if (m.isControllerOfType (1)) synth.modWheel ((float) m.getControllerValue() / 127.0f);
        else if (m.isControllerOfType (11)) synth.expression ((float) m.getControllerValue() / 127.0f);
        else if (m.isAllNotesOff() || m.isAllSoundOff()) synth.allNotesOff();
    }
    if (pos < numSamples) synth.render (L + pos, R + pos, numSamples - pos);

    if (numCh == 1)
        for (int i = 0; i < numSamples; ++i) L[i] = 0.5f * (L[i] + R[i]);
    for (int ch = 2; ch < numCh; ++ch) buffer.clear (ch, 0, numSamples);

    engineBlend = synth.engineBlend();
    voicesActive = synth.activeVoices();
}

// ---------------------------------------------------------------- state
void SJAMStringsProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    state.setProperty ("sampleFolder", customSampleFolder, nullptr);
    if (auto xml = state.createXml()) copyXmlToBinary (*xml, destData);
}

void SJAMStringsProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
    {
        auto tree = juce::ValueTree::fromXml (*xml);
        if (! tree.isValid()) return;
        const juce::String folder = tree.getProperty ("sampleFolder", "").toString();
        apvts.replaceState (tree);
        if (folder != customSampleFolder)
        {
            customSampleFolder = folder;
            loadSamples ({});
        }
    }
}

juce::AudioProcessorEditor* SJAMStringsProcessor::createEditor() { return new SJAMStringsEditor (*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new SJAMStringsProcessor(); }
