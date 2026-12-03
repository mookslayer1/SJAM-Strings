// SJAM Strings - checks the real sample set with the plugin's own loader, and renders a demo.
// Usage: SampleCheck <samplesFolder> [demo.wav]
#include <juce_audio_formats/juce_audio_formats.h>
#include "SampleLoader.h"
#include "DSP/StringSynth.h"
#include <cstdio>

using namespace sjam;

static int failures = 0;
#define CHECK(cond, ...) do { if (! (cond)) { ++failures; std::printf ("  FAIL: "); } else std::printf ("  ok:   "); std::printf (__VA_ARGS__); std::printf ("\n"); } while (0)

static float rmsOf (const std::vector<float>& l, const std::vector<float>& r, size_t a, size_t b)
{
    double s = 0; size_t c = 0;
    for (size_t i = a; i < b && i < l.size(); ++i) { s += l[i] * l[i] + r[i] * r[i]; ++c; }
    return (float) std::sqrt (s / std::max<size_t> (1, 2 * c));
}

int main (int argc, char** argv)
{
    if (argc < 2) { std::printf ("usage: SampleCheck <samplesFolder> [demo.wav]\n"); return 2; }
    const juce::File folder (juce::String::fromUTF8 (argv[1]));
    std::printf ("Loading %s\n", folder.getFullPathName().toRawUTF8());

    auto res = loadSampleFolder (folder, nullptr);
    std::printf ("%s\n", res.message.toRawUTF8());
    CHECK (res.set != nullptr && res.zones >= 40, "loaded %d sustain samples", res.zones);
    if (! res.set) return 1;
    CHECK (res.set->hasSection (Violins) && res.set->hasSection (Violas) && res.set->hasSection (Cellos), "violins, violas and celli all present");

    for (int s = 0; s < kNumSections; ++s)
        std::printf ("  section %d: notes %d..%d, soft %zu / loud %zu recordings\n", s, res.set->lowest[(size_t) s], res.set->highest[(size_t) s],
                     res.set->byLayer[(size_t) s][0].size(), res.set->byLayer[(size_t) s][1].size());

    double swell = 0; int n = 0;
    for (auto& z : res.set->zones) { swell += (z.settle - z.onset) / z.fileRate; ++n; }
    std::printf ("  average recorded bow swell: %.0f ms (the engine skips this for a fast attack)\n", 1000.0 * swell / std::max (1, n));

    const float sr = 48000.0f;
    StringSynth synth;
    synth.prepare (sr);
    SynthParams p; p.engine = 1; p.reverb = 0.0f;
    synth.setParams (p);
    synth.setSampleSet (res.set);

    // attack + sustain + loop + velocity response across the range
    float prevLevel = 0.0f;
    for (int note : { 40, 52, 60, 67, 76, 84 })
    {
        for (float vel : { 0.25f, 0.95f })
        {
            synth.reset();
            const int len = (int) (9.0f * sr);
            std::vector<float> l ((size_t) len), r ((size_t) len);
            synth.noteOn (note, vel);
            synth.render (l.data(), r.data(), len);
            synth.noteOff (note);
            const float sus = rmsOf (l, r, (size_t) (0.5f * sr), (size_t) (1.5f * sr));
            const float late = rmsOf (l, r, (size_t) (8.0f * sr), (size_t) (8.9f * sr));
            size_t rise = 0;
            for (size_t i = 0; i < (size_t) sr; i += 48)
                if (rmsOf (l, r, i, i + 96) >= 0.7f * sus) { rise = i; break; }
            const float riseMs = 1000.0f * (float) rise / sr;
            std::printf ("  note %d vel %.2f: rise-to-70%% %.0f ms, sustain %.3f, after 8 s %.3f\n", note, vel, riseMs, sus, late);
            CHECK (riseMs < 60.0f, "fast attack (note %d, vel %.2f)", note, vel);
            CHECK (late > 0.45f * sus, "still sustaining after 8 s (looped)");
            if (vel > 0.5f) CHECK (sus > prevLevel, "harder = louder (note %d)", note);
            prevLevel = sus;
        }
    }

    // demo render
    if (argc > 2)
    {
        synth.reset();
        p.reverb = 0.25f; synth.setParams (p);
        const int total = (int) (16.0f * sr);
        std::vector<float> L ((size_t) total, 0.0f), R ((size_t) total, 0.0f);
        int pos = 0;
        auto run = [&] (float secs) { const int k = std::min ((int) (secs * sr), total - pos); synth.render (L.data() + pos, R.data() + pos, k); pos += k; };
        for (float v : { 0.15f, 0.45f, 0.75f, 1.0f }) { synth.noteOn (62, v); run (0.9f); synth.noteOff (62); run (0.35f); }
        for (float v : { 0.3f, 0.95f }) { for (int k : { 50, 57, 62, 66, 69 }) synth.noteOn (k, v); run (2.2f); for (int k : { 50, 57, 62, 66, 69 }) synth.noteOff (k); run (0.6f); }
        for (int k = 0; k < 6; ++k) { synth.noteOn (k % 2 ? 69 : 62, 0.9f); run (0.18f); synth.noteOff (k % 2 ? 69 : 62); run (0.12f); }
        run (16.0f);

        juce::AudioBuffer<float> buf (2, total);
        buf.copyFrom (0, 0, L.data(), total);
        buf.copyFrom (1, 0, R.data(), total);
        juce::WavAudioFormat wav;
        const juce::File out (juce::String::fromUTF8 (argv[2]));
        out.deleteFile();
        if (auto stream = std::unique_ptr<juce::FileOutputStream> (out.createOutputStream()))
        {
            std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (stream.get(), sr, 2, 16, {}, 0));
            if (w) { stream.release(); w->writeFromAudioSampleBuffer (buf, 0, total); }
        }
        std::printf ("Wrote %s\n", out.getFullPathName().toRawUTF8());
    }

    std::printf ("\n%s (%d failure%s)\n", failures ? "SAMPLE CHECK FAILED" : "SAMPLE CHECK PASSED", failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
