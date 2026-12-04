// SJAM Strings - offline DSP tests and demo renders (plain C++, no JUCE).
// Build: c++ -O2 -std=c++17 -I Source Tests/OfflineTests.cpp -o sjam_tests
// Run:   ./sjam_tests [outputDir]
#include "DSP/StringSynth.h"
#include <chrono>
#include <cstdio>
#include <fstream>
#include <string>

using namespace sjam;

static int failures = 0;
#define CHECK(cond, ...) do { if (! (cond)) { ++failures; std::printf ("  FAIL: "); std::printf (__VA_ARGS__); std::printf ("\n"); } \
                              else { std::printf ("  ok:   "); std::printf (__VA_ARGS__); std::printf ("\n"); } } while (0)

static void writeWav (const std::string& path, const std::vector<float>& l, const std::vector<float>& r, int sr)
{
    std::ofstream f (path, std::ios::binary);
    const uint32_t n = (uint32_t) l.size(), dataBytes = n * 4;
    auto w32 = [&] (uint32_t v) { f.write ((const char*) &v, 4); };
    auto w16 = [&] (uint16_t v) { f.write ((const char*) &v, 2); };
    f.write ("RIFF", 4); w32 (36 + dataBytes); f.write ("WAVE", 4);
    f.write ("fmt ", 4); w32 (16); w16 (1); w16 (2); w32 ((uint32_t) sr); w32 ((uint32_t) sr * 4); w16 (4); w16 (16);
    f.write ("data", 4); w32 (dataBytes);
    for (uint32_t i = 0; i < n; ++i)
        for (float x : { l[i], r[i] })
        {
            const int16_t s = (int16_t) std::lrint (clampf (x, -1.0f, 1.0f) * 32767.0f);
            f.write ((const char*) &s, 2);
        }
}

struct Render { std::vector<float> l, r; };

static Render renderNote (StringSynth& s, int note, float vel, float holdS, float tailS, float sr)
{
    Render out;
    const int hold = (int) (holdS * sr), tail = (int) (tailS * sr);
    out.l.resize ((size_t) (hold + tail)); out.r.resize (out.l.size());
    s.noteOn (note, vel);
    s.render (out.l.data(), out.r.data(), hold);
    s.noteOff (note);
    s.render (out.l.data() + hold, out.r.data() + hold, tail);
    return out;
}

static std::vector<float> envelope (const Render& x, float sr, float winS = 0.002f)
{
    const int win = std::max (1, (int) (winS * sr));
    std::vector<float> e (x.l.size() / (size_t) win);
    for (size_t w = 0; w < e.size(); ++w)
    {
        double s = 0;
        for (int i = 0; i < win; ++i) { const size_t k = w * (size_t) win + (size_t) i; s += x.l[k] * x.l[k] + x.r[k] * x.r[k]; }
        e[w] = (float) std::sqrt (s / (2 * win));
    }
    return e;
}

// time (s) for the envelope to first reach 'frac' of its sustained level
static float riseTime (const Render& x, float sr, float frac, float sustainFromS, float sustainToS)
{
    const float winS = 0.002f;
    auto e = envelope (x, sr, winS);
    double s = 0; int c = 0;
    for (size_t w = (size_t) (sustainFromS / winS); w < (size_t) (sustainToS / winS) && w < e.size(); ++w) { s += e[w]; ++c; }
    const float sus = (float) (s / std::max (1, c));
    for (size_t w = 0; w < e.size(); ++w) if (e[w] >= frac * sus) return (float) w * winS;
    return 99.0f;
}

// Brightness (share of energy above 1.5 kHz) and scratch (share in the 2.5-5 kHz band), via filters
static void spectrum (const Render& x, float sr, float fromS, float lenS, float& centroid, float& harshShare)
{
    Biquad hp, bpLo;
    hp.setHighPass (1500.0f, 0.707f, sr);
    bpLo.setHighPass (2500.0f, 0.707f, sr);
    Svf lp; lp.set (5000.0f, 0.707f, sr);
    const size_t n0 = (size_t) (fromS * sr), n1 = std::min (x.l.size(), (size_t) ((fromS + lenS) * sr));
    double e = 0, eh = 0, eb = 0;
    for (size_t i = 0; i < n1; ++i)
    {
        const float v = 0.5f * (x.l[i] + x.r[i]);
        const float h = hp.process (v);
        const float b = lp.process (bpLo.process (v));
        if (i >= n0) { e += v * v; eh += h * h; eb += b * b; }
    }
    centroid = (float) (eh / std::max (1e-12, e));      // reported as a 0..1 brightness share
    harshShare = (float) (eb / std::max (1e-12, e));
}

// Click detector: second-difference peaks in 5 ms windows; a click is a window whose peak is
// far above the note's typical window peak (bowed strings are naturally "pulsy", so compare like with like)
static float clickScore (const std::vector<float>& x, size_t from, size_t to, float sr)
{
    const size_t win = (size_t) (0.005f * sr);
    std::vector<float> peaks;
    for (size_t w = from; w + win < to; w += win)
    {
        float m = 0.0f;
        for (size_t i = w + 2; i < w + win; ++i) m = std::max (m, std::abs (x[i] - 2.0f * x[i - 1] + x[i - 2]));
        peaks.push_back (m);
    }
    if (peaks.empty()) return 0.0f;
    std::vector<float> sorted = peaks;
    std::sort (sorted.begin(), sorted.end());
    const float typical = sorted[sorted.size() * 9 / 10];
    return sorted.back() / std::max (1.0e-9f, typical);
}

static float rms (const Render& x, float fromS, float toS, float sr)
{
    double s = 0; int c = 0;
    for (size_t i = (size_t) (fromS * sr); i < (size_t) (toS * sr) && i < x.l.size(); ++i) { s += x.l[i] * x.l[i] + x.r[i] * x.r[i]; ++c; }
    return (float) std::sqrt (s / std::max (1, 2 * c));
}

// Build a fake "recorded" sample set: steady string-like tones (band-limited saw) with a slow
// bow swell, a scratchy noise burst at the onset and a darker soft layer, so the sampled
// engine's mechanics can be tested without the real files.
static std::shared_ptr<SampleSet> makeSyntheticSamples (float fileRate, bool bothLayers = true)
{
    auto set = std::make_shared<SampleSet>();
    Rng rng (7);
    const int secs = 6;
    struct Spec { int section, root; };
    std::vector<Spec> specs;
    for (int r = 36; r <= 67; r += 5) specs.push_back ({ Cellos, r });
    for (int r = 48; r <= 79; r += 5) specs.push_back ({ Violas, r });
    for (int r = 55; r <= 86; r += 5) specs.push_back ({ Violins, r });
    for (auto sp : specs)
        for (int layer = 0; layer < (bothLayers ? 2 : 1); ++layer)
        {
            Zone z; z.section = sp.section; z.root = sp.root; z.layer = layer; z.fileRate = fileRate;
            const int pre = (int) (0.05f * fileRate);
            const int n = secs * (int) fileRate;
            const int end = n - (int) (0.8f * fileRate);
            z.L.assign ((size_t) n, 0.0f); z.R.assign ((size_t) n, 0.0f);
            const float f = midiToHz ((float) sp.root);
            const int harmonics = std::min (40, (int) (12000.0f / f));
            const float tilt = (layer || ! bothLayers) ? 1.0f : 1.8f;   // soft layer = darker spectrum
            Svf scratchFilt; scratchFilt.set (4000.0f, 0.7f, fileRate);
            // each recording has its own vibrato, like a real section
            const float vibRate = 4.8f + rng.uni() * 1.4f, vibPh = rng.uni() * kTwoPi;
            double ph1 = rng.uni(), ph2 = rng.uni();
            for (int i = pre; i < end; ++i)
            {
                const float t = (float) (i - pre) / fileRate;
                const float vib = std::pow (2.0f, 9.0f * std::sin (kTwoPi * vibRate * t + vibPh) / 1200.0f);
                ph1 += f * vib / fileRate;
                ph2 += f * 1.002f * vib / fileRate;
                ph1 -= std::floor (ph1); ph2 -= std::floor (ph2);
                float x = 0.0f, y = 0.0f;
                for (int h = 1; h <= harmonics; ++h)
                {
                    const float amp = 1.0f / std::pow ((float) h, tilt);
                    x += amp * std::sin (kTwoPi * (float) (ph1 * h) + (float) (sp.root * h));
                    y += amp * std::sin (kTwoPi * (float) (ph2 * h) + (float) h);   // second player, slightly sharp
                }
                const float swell = smoothstep (0.0f, 0.35f, t);   // slow bow swell, like real sustains
                const float tailFade = 1.0f - smoothstep ((float) (end - pre) / fileRate - 0.1f, (float) (end - pre) / fileRate, t);
                float bp; scratchFilt.process (rng.bi(), &bp);
                const float scratch = (t < 0.09f ? (1.0f - t / 0.09f) : 0.0f) * bp * 0.6f;
                const float lvl = (layer ? 0.25f : 0.12f) * tailFade;
                z.L[(size_t) i] = (0.8f * (x + 0.25f * y) * swell + scratch) * lvl;
                z.R[(size_t) i] = (0.8f * (x + 0.3f * y) * swell + scratch) * lvl;
            }
            z.name = "synthetic";
            prepareZone (z);
            set->zones.push_back (std::move (z));
        }
    set->index();
    return set;
}

int main (int argc, char** argv)
{
    const std::string outDir = argc > 1 ? argv[1] : ".";
    const float sr = 48000.0f;

    std::printf ("SJAM Strings offline tests\n");

    // ------------------------------------------------------------------ modelled engine
    std::printf ("\n[Modelled engine]\n");
    {
        StringSynth s; s.prepare (sr);
        SynthParams p; p.engine = 0; p.reverb = 0.0f; s.setParams (p);

        // A real violin's brightness varies a lot from note to note (body resonances), so these
        // checks average five notes across the range, as measured on the reference recordings.
        float prevBright = 0.0f, softHarsh = 0.0f, hardHarsh = 0.0f, softRms = 0, hardRms = 0;
        const float vels[3] = { 0.2f, 0.6f, 1.0f };
        const int notes[5] = { 57, 62, 67, 74, 81 };
        for (int k = 0; k < 3; ++k)
        {
            float bright = 0, harsh = 0, level = 0, worstRise = 0;
            for (int note : notes)
            {
                s.reset();
                auto r = renderNote (s, note, vels[k], 2.6f, 0.4f, sr);
                worstRise = std::max (worstRise, riseTime (r, sr, 0.7f, 0.5f, 1.1f));
                float c, h; spectrum (r, sr, 0.6f, 1.8f, c, h);
                bright += c / 5.0f; harsh += h / 5.0f; level += rms (r, 0.5f, 1.1f, sr) / 5.0f;
            }
            std::printf ("  vel %.1f: slowest rise-to-70%% %.1f ms, brightness %.3f, scratch-band share %.3f, rms %.3f\n",
                         vels[k], worstRise * 1000.0f, bright, harsh, level);
            CHECK (bright > prevBright, "brightness increases with velocity (%.3f > %.3f)", bright, prevBright);
            CHECK (worstRise < 0.06f, "fast attack at vel %.1f on every note (%.1f ms; real violin forte ~35 ms)", vels[k], worstRise * 1000.0f);
            prevBright = bright;
            if (k == 0) { softHarsh = harsh; softRms = level; }
            if (k == 2) { hardHarsh = harsh; hardRms = level; }
        }
        CHECK (softHarsh < hardHarsh, "soft notes carry less scratch-band energy than hard (%.3f < %.3f)", softHarsh, hardHarsh);
        CHECK (softHarsh < 0.08f, "soft notes no scratchier than a real violin played softly (%.3f < 0.08)", softHarsh);
        CHECK (hardRms / softRms > 1.6f, "velocity changes level (x%.2f)", hardRms / softRms);

        // sustain: level after 4 s vs after 0.5 s
        s.reset();
        auto longNote = renderNote (s, 55, 0.7f, 5.0f, 0.8f, sr);
        const float a = rms (longNote, 0.5f, 1.0f, sr), b = rms (longNote, 4.4f, 4.9f, sr);
        CHECK (b > 0.8f * a, "holds a steady sustain (%.3f -> %.3f)", a, b);
        const float tail = rms (longNote, 5.7f, 5.8f, sr);
        CHECK (tail < 0.02f * a, "releases cleanly (tail %.5f)", tail);

    }

    // ------------------------------------------------------------------ sampled engine (synthetic samples)
    std::printf ("\n[Sampled engine, synthetic test recordings]\n");
    {
        auto set = makeSyntheticSamples (44100.0f);
        int valid = 0; for (auto& z : set->zones) valid += z.valid ? 1 : 0;
        CHECK (valid == (int) set->zones.size(), "all %d zones analysed and looped", valid);

        StringSynth s; s.prepare (sr);
        SynthParams p; p.engine = 1; p.reverb = 0.0f; s.setParams (p);
        s.setSampleSet (set);
        CHECK (s.hasSamples(), "sample set loaded");

        // brightness response of the engine itself (single-layer set so recordings don't differ)
        StringSynth s1; s1.prepare (sr); s1.setParams (p);
        s1.setSampleSet (makeSyntheticSamples (44100.0f, false));
        float prevC = 0;
        for (float v : { 0.2f, 0.6f, 1.0f })
        {
            s.reset(); s1.reset();
            auto r1 = renderNote (s1, 64, v, 2.0f, 0.6f, sr);
            auto r = renderNote (s, 64, v, 2.0f, 0.6f, sr);
            const float rise = riseTime (r, sr, 0.7f, 0.5f, 1.1f);
            float c, h; spectrum (r1, sr, 0.3f, 1.5f, c, h);
            std::printf ("  vel %.1f: rise-to-70%% %.1f ms, brightness %.3f\n", v, rise * 1000.0f, c);
            CHECK (rise < 0.045f, "fast attack at vel %.1f even though the recording swells slowly (%.1f ms)", v, rise * 1000.0f);
            CHECK (c > prevC, "brightness increases with velocity (%.3f > %.3f)", c, prevC);
            prevC = c;
        }

        // where each velocity starts inside the recording
        SampleSettings sst;
        double softStart = 0, hardStart = 0; bool softPastSettle = true;
        for (float v : { 0.2f, 1.0f })
        {
            SampleVoice voice; voice.prepare (sr); voice.start (*set, 64, v, sst);
            for (int k = 0; k < voice.numStreams; ++k)
            {
                const auto& st = voice.streams[(size_t) k];
                const auto& z = set->zones[(size_t) st.zone];
                if (v < 0.5f) { softStart += st.pos / voice.numStreams; softPastSettle &= st.pos >= z.settle; }
                else hardStart += st.pos / voice.numStreams;
            }
        }
        CHECK (softPastSettle, "soft notes start after the bow has settled (skips scratch and swell)");
        CHECK (hardStart < softStart, "hard notes keep more of the real bow attack (start %.0f ms earlier)", (softStart - hardStart) / 44.1);

        // loop: hold 8 s (recordings are 6 s) and check for clicks at the loop point
        s.reset();
        auto held = renderNote (s, 60, 0.7f, 8.0f, 0.5f, sr);
        const float score = clickScore (held.l, (size_t) (1.0f * sr), (size_t) (7.9f * sr), sr);
        CHECK (rms (held, 7.0f, 7.8f, sr) > 0.7f * rms (held, 1.0f, 1.8f, sr), "sustains past the end of the recording (looped)");
        CHECK (score < 2.5f, "no clicks at the loop points (worst spike %.2fx the typical)", score);
    }

    // ------------------------------------------------------------------ A/B switch
    std::printf ("\n[Test Mode A/B switch]\n");
    {
        auto set = makeSyntheticSamples (44100.0f);
        StringSynth s; s.prepare (sr);
        SynthParams p; p.engine = 0; p.reverb = 0.0f; s.setParams (p);
        s.setSampleSet (set);
        const int n = (int) (3.0f * sr);
        std::vector<float> l ((size_t) n), r ((size_t) n);
        for (int note : { 55, 62, 67, 71 }) s.noteOn (note, 0.7f);
        s.render (l.data(), r.data(), n / 2);
        p.engine = 1; s.setParams (p);                     // flip while the chord is held
        s.render (l.data() + n / 2, r.data() + n / 2, n / 2);
        Render x { l, r };
        const float a = rms (x, 1.0f, 1.4f, sr), b = rms (x, 2.2f, 2.8f, sr);
        const float score = clickScore (l, (size_t) (n / 2) - (size_t) (0.4f * sr), (size_t) (n / 2) + (size_t) (0.4f * sr), sr);
        CHECK (b > 0.25f * a && b < 4.0f * a, "held chord keeps sounding through the switch (%.3f -> %.3f)", a, b);
        CHECK (score < 2.5f, "switch is click-free (worst spike %.2fx the typical)", score);
    }

    // ------------------------------------------------------------------ aftertouch, mod wheel, layering
    std::printf ("\n[Aftertouch / mod wheel / A+B]\n");
    {
        StringSynth s; s.prepare (sr);
        SynthParams p; p.engine = 0; p.reverb = 0.0f; s.setParams (p);
        const int n = (int) (3.0f * sr), blk = 240;
        std::vector<float> l ((size_t) n), r ((size_t) n);
        s.noteOn (69, 0.5f);
        // press in gradually from nothing to full over 2 s, like leaning into the bow
        for (int pos = 0; pos < n; pos += blk)
        {
            s.channelPressure (std::min (1.0f, (float) pos / (2.0f * sr)));
            s.render (l.data() + pos, r.data() + pos, std::min (blk, n - pos));
        }
        Render x { l, r };
        const float early = rms (x, 0.15f, 0.35f, sr), late = rms (x, 2.3f, 2.9f, sr);
        float cE, hE, cL, hL; spectrum (x, sr, 0.15f, 0.3f, cE, hE); spectrum (x, sr, 2.3f, 0.6f, cL, hL);
        CHECK (late > 2.0f * early, "aftertouch swells the bow (level x%.2f)", late / early);
        CHECK (cL > cE, "pressing harder adds bite/brightness (%.3f -> %.3f)", cE, cL);

        // mod wheel = vibrato depth: compare pitch wobble with wheel down vs up
        auto wobble = [&] (float wheel)
        {
            StringSynth w; w.prepare (sr); w.setParams (p); w.modWheel (wheel);
            const int m = (int) (2.5f * sr);
            std::vector<float> a ((size_t) m), b ((size_t) m);
            w.noteOn (69, 0.7f); w.render (a.data(), b.data(), m);
            // zero-crossing period spread over 1..2.4 s of the band-passed fundamental
            Svf bp; bp.set (440.0f, 2.0f, sr); float prev = 0; double last = -1; std::vector<double> per;
            for (int i = 0; i < m; ++i) { float y; bp.process (a[(size_t) i], &y); if (i > sr && prev < 0 && y >= 0) { double t = i - 1 + prev / (prev - y); if (last > 0) per.push_back (t - last); last = t; } prev = y; }
            double mu = 0; for (double q : per) mu += q; mu /= std::max<size_t> (1, per.size());
            double v = 0; for (double q : per) v += (q - mu) * (q - mu); return (float) (1200.0 * std::sqrt (v / std::max<size_t> (1, per.size())) / mu);
        };
        const float still = wobble (0.0f), deep = wobble (1.0f);
        CHECK (deep > 4.0f * std::max (0.5f, still), "mod wheel controls vibrato (wobble %.1f -> %.1f cents)", still, deep);

        // layered A+B keeps the same loudness as either engine alone
        auto set = makeSyntheticSamples (44100.0f);
        float lv[3];
        for (int e = 0; e < 3; ++e)
        {
            StringSynth t; t.prepare (sr); SynthParams q = p; q.engine = e; t.setParams (q); t.setSampleSet (set);
            const int m = (int) (2.0f * sr);
            std::vector<float> a ((size_t) m), b ((size_t) m);
            for (int k : { 55, 62, 67, 71 }) t.noteOn (k, 0.7f);
            t.render (a.data(), b.data(), m);
            lv[e] = rms (Render { a, b }, 0.8f, 1.9f, sr);
        }
        std::printf ("  levels: A %.3f  B %.3f  A+B %.3f\n", lv[0], lv[1], lv[2]);
        CHECK (lv[2] > 0.6f * std::min (lv[0], lv[1]) && lv[2] < 1.6f * std::max (lv[0], lv[1]), "A+B layered sits at the same loudness");
    }

    // ------------------------------------------------------------------ CPU
    std::printf ("\n[Performance]\n");
    {
        auto set = makeSyntheticSamples (44100.0f);
        StringSynth s; s.prepare (sr);
        SynthParams p; p.engine = 0; s.setParams (p);
        s.setSampleSet (set);
        for (int note : { 43, 50, 55, 59, 62, 67, 71, 74 }) s.noteOn (note, 0.8f);
        const int block = 256, blocks = (int) (sr * 4.0f / block);
        std::vector<float> l ((size_t) block), r ((size_t) block);
        auto t0 = std::chrono::steady_clock::now();
        for (int b = 0; b < blocks; ++b) s.render (l.data(), r.data(), block);
        const double secs = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
        std::printf ("  8 held notes, both engines live: %.1f%% of one core (4 s rendered in %.3f s)\n", 100.0 * secs / 4.0, secs);
        CHECK (secs / 4.0 < 0.35, "real-time capable with headroom");
    }

    // ------------------------------------------------------------------ demo renders (modelled engine)
    if (argc > 1)
    {
        StringSynth s; s.prepare (sr);
        SynthParams p; p.engine = 0; p.reverb = 0.25f; s.setParams (p);
        const int total = (int) (16.0f * sr);
        std::vector<float> L ((size_t) total, 0.0f), R ((size_t) total, 0.0f);
        int pos = 0;
        auto run = [&] (float secs) { const int n = (int) (secs * sr); s.render (L.data() + pos, R.data() + pos, n); pos += n; };
        // 1) same note soft -> hard
        for (float v : { 0.15f, 0.45f, 0.75f, 1.0f }) { s.noteOn (62, v); run (0.9f); s.noteOff (62); run (0.35f); }
        // 2) a soft chord, then the same chord hard
        for (float v : { 0.3f, 0.95f }) { for (int n : { 50, 57, 62, 66, 69 }) s.noteOn (n, v); run (2.2f); for (int n : { 50, 57, 62, 66, 69 }) s.noteOff (n); run (0.6f); }
        // 3) quick stabs to show the attack
        for (int k = 0; k < 6; ++k) { s.noteOn (k % 2 ? 69 : 62, 0.9f); run (0.18f); s.noteOff (k % 2 ? 69 : 62); run (0.12f); }
        run ((float) (total - pos) / sr - 0.001f);
        writeWav (outDir + "/SJAM-Strings-modelled-demo.wav", L, R, (int) sr);
        std::printf ("\nWrote demo to %s\n", (outDir + "/SJAM-Strings-modelled-demo.wav").c_str());
    }

    std::printf ("\n%s (%d failure%s)\n", failures ? "TESTS FAILED" : "ALL TESTS PASSED", failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
