#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "DSP/StringSynth.h"
#include "SampleLoader.h"

class SJAMStringsProcessor : public juce::AudioProcessor
{
public:
    SJAMStringsProcessor();
    ~SJAMStringsProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 3.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return "Default"; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    juce::AudioProcessorValueTreeState apvts;

    // ---- samples
    void loadSamples (const juce::File& folder);          // async; empty = default install location
    juce::String getSampleStatus() const;
    bool samplesReady() const { return synth.hasSamples(); }
    bool isLoadingSamples() const { return loading.load(); }
    juce::File getSampleFolder() const;

    // ---- UI feedback (written on the audio thread, read by the editor)
    std::atomic<float> lastVelocity { 0.0f };
    std::atomic<float> lastPressure { 0.0f };
    std::atomic<float> engineBlend { 0.0f };
    std::atomic<int> voicesActive { 0 };

private:
    class LoaderThread;
    void installSampleSet (std::shared_ptr<sjam::SampleSet> set, const juce::String& msg);
    void pullParams();

    sjam::StringSynth synth;
    std::unique_ptr<LoaderThread> loader;
    std::atomic<bool> loading { false };
    juce::String sampleStatus { "Loading samples..." };
    juce::String customSampleFolder;
    mutable juce::CriticalSection statusLock;

    // cached parameter pointers
    std::atomic<float>* pEngine = nullptr; std::atomic<float>* pAttack = nullptr; std::atomic<float>* pRelease = nullptr;
    std::atomic<float>* pBite = nullptr; std::atomic<float>* pTone = nullptr; std::atomic<float>* pSmooth = nullptr;
    std::atomic<float>* pVibrato = nullptr; std::atomic<float>* pWidth = nullptr; std::atomic<float>* pReverb = nullptr;
    std::atomic<float>* pOutput = nullptr; std::atomic<float>* pCurve = nullptr; std::atomic<float>* pPlayers = nullptr;
    std::atomic<float>* pAftertouch = nullptr;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SJAMStringsProcessor)
};
