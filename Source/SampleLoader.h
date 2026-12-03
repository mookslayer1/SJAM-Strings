// SJAM Strings - finds and loads the string-section sustain recordings (VSCO 2 CE layout)
#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include "DSP/SampleEngine.h"
#include <functional>
#include <set>
#include <tuple>

namespace sjam
{
// Where the installer puts the samples
inline juce::File defaultSampleFolder()
{
   #if JUCE_MAC
    return juce::File ("/Library/Application Support/SJAM Audio/SJAM Strings/Samples");
   #else
    return juce::File::getSpecialLocation (juce::File::commonApplicationDataDirectory)
               .getChildFile ("SJAM Audio").getChildFile ("SJAM Strings").getChildFile ("Samples");
   #endif
}

struct LoadResult
{
    std::shared_ptr<SampleSet> set;
    int zones = 0;
    juce::String message;
};

// Parses names like "VlnEns_susVib_A3_v1.wav", "ViolaEns_susvib_C4_v2_1.wav", "susvib_E1_v3_1.wav".
// VSCO names octaves with middle C = C3 (MIDI 60).
inline bool parseSampleName (const juce::String& stem, int& midiNote, int& dynamic)
{
    const auto parts = juce::StringArray::fromTokens (stem, "_", "");
    int noteIdx = -1;
    for (int i = 0; i < parts.size(); ++i)
    {
        const auto p = parts[i].trim();
        if (p.length() < 2 || p.length() > 4) continue;
        const juce::juce_wchar c = juce::CharacterFunctions::toUpperCase (p[0]);
        if (c < 'A' || c > 'G') continue;
        int pos = 1, acc = 0;
        if (p[pos] == '#') { acc = 1; ++pos; }
        else if (p[pos] == 'b' && p.length() > 2) { acc = -1; ++pos; }
        const auto octStr = p.substring (pos);
        if (octStr.isEmpty() || ! octStr.containsOnly ("-0123456789")) continue;
        static const int pcs[] = { 9, 11, 0, 2, 4, 5, 7 }; // A B C D E F G
        const int pc = pcs[c - 'A'];
        midiNote = (octStr.getIntValue() + 2) * 12 + pc + acc;
        noteIdx = i;
        break;
    }
    if (noteIdx < 0) return false;

    dynamic = 1;
    for (int i = noteIdx + 1; i < parts.size(); ++i)
        if (parts[i].startsWithIgnoreCase ("v") && parts[i].substring (1).containsOnly ("0123456789"))
        {
            dynamic = parts[i].substring (1).getIntValue();
            break;
        }
    return midiNote > 0 && midiNote < 128;
}

inline int sectionFromPath (const juce::File& f)
{
    const auto p = f.getFullPathName().toLowerCase();
    if (p.contains ("cello") || p.contains ("celli")) return Cellos;
    if (p.contains ("viola")) return Violas;
    if (p.contains ("violin") || p.contains ("vln")) return Violins;
    return -1;
}

// Heavy: run on a background thread
inline LoadResult loadSampleFolder (const juce::File& folder, std::function<bool()> shouldExit)
{
    LoadResult res;
    if (! folder.isDirectory())
    {
        res.message = "Samples folder not found";
        return res;
    }

    juce::AudioFormatManager fm;
    fm.registerBasicFormats();

    struct Found { juce::File file; int section, note, dyn, rr; };
    std::vector<Found> found;
    for (const auto& entry : juce::RangedDirectoryIterator (folder, true, "*.wav;*.aif;*.aiff;*.flac", juce::File::findFiles))
    {
        const auto f = entry.getFile();
        const auto lower = f.getFullPathName().toLowerCase();
        // sustains only (skip pizz / spic / trem if a whole library folder is pointed at)
        if (lower.contains ("pizz") || lower.contains ("spic") || lower.contains ("trem") || lower.contains ("stac")) continue;
        const int sec = sectionFromPath (f);
        int note = 0, dyn = 1;
        if (sec < 0 || ! parseSampleName (f.getFileNameWithoutExtension(), note, dyn)) continue;
        // round-robin index: trailing "_2" etc.
        const auto stem = f.getFileNameWithoutExtension();
        const int rr = stem.fromLastOccurrenceOf ("_", false, false).getIntValue();
        found.push_back ({ f, sec, note, dyn, rr });
    }

    // per section: lowest recorded dynamic = soft layer, highest = loud layer; first round robin only
    std::array<int, kNumSections> minDyn { 99, 99, 99 }, maxDyn { 0, 0, 0 };
    for (auto& f : found)
    {
        minDyn[(size_t) f.section] = std::min (minDyn[(size_t) f.section], f.dyn);
        maxDyn[(size_t) f.section] = std::max (maxDyn[(size_t) f.section], f.dyn);
    }

    auto set = std::make_shared<SampleSet>();
    std::set<std::tuple<int, int, int>> taken;
    for (auto& f : found)
    {
        if (shouldExit && shouldExit()) return res;
        int layer;
        if (f.dyn == minDyn[(size_t) f.section]) layer = 0;
        else if (f.dyn == maxDyn[(size_t) f.section]) layer = 1;
        else continue;
        if (! taken.insert ({ f.section, f.note, layer }).second) continue;   // one recording per slot

        std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (f.file));
        if (reader == nullptr || reader->lengthInSamples < 1000) continue;
        const int len = (int) std::min<juce::int64> (reader->lengthInSamples, (juce::int64) (reader->sampleRate * 30.0));
        juce::AudioBuffer<float> buf ((int) std::min (2u, reader->numChannels), len);
        reader->read (&buf, 0, len, 0, true, buf.getNumChannels() > 1);

        Zone z;
        z.section = f.section;
        z.root = f.note;
        z.layer = layer;
        z.fileRate = (float) reader->sampleRate;
        z.L.assign (buf.getReadPointer (0), buf.getReadPointer (0) + len);
        if (buf.getNumChannels() > 1) z.R.assign (buf.getReadPointer (1), buf.getReadPointer (1) + len);
        z.name = f.file.getFileName().toStdString();
        prepareZone (z);
        if (z.valid) set->zones.push_back (std::move (z));
    }
    set->index();

    res.zones = (int) set->zones.size();
    if (res.zones == 0)
    {
        res.message = "No string sustain samples found in " + folder.getFileName();
        return res;
    }
    juce::StringArray secs;
    if (set->hasSection (Violins)) secs.add ("violins");
    if (set->hasSection (Violas)) secs.add ("violas");
    if (set->hasSection (Cellos)) secs.add ("celli");
    res.message = juce::String (res.zones) + " samples loaded (" + secs.joinIntoString (", ") + ")";
    res.set = std::move (set);
    return res;
}
} // namespace sjam
