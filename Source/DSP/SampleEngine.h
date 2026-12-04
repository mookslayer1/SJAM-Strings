// SJAM Strings - sampled engine: string-section sustains with auto-loops,
// velocity-controlled sample start (skips bow scratch on soft notes) and layer crossfades.
#pragma once

#include "DspUtils.h"
#include <array>
#include <memory>
#include <string>

namespace sjam
{
enum Section { Cellos = 0, Violas = 1, Violins = 2, kNumSections = 3 };

struct Zone
{
    int section = Violins;
    int root = 60;              // MIDI note of the recording
    int layer = 0;              // 0 = soft, 1 = loud
    float fileRate = 44100.0f;
    std::vector<float> L, R;    // R may equal L for mono files
    // analysis results (in samples)
    int onset = 0;              // first audible sample
    int settle = 0;             // where the bow has settled into the sustain
    int loopStart = 0, loopEnd = 0;
    float gain = 1.0f;          // loudness normalisation
    // level riding: per-10 ms gain that evens out the recording's slow swell and drift
    std::vector<float> levelComp;
    int compWin = 441;
    bool valid = false;
    std::string name;
};

// Analyse a freshly loaded zone: onset, attack length, sustain loudness and a
// crossfaded loop so notes can be held indefinitely.
inline void prepareZone (Zone& z, float softLayerLevel = 0.55f)
{
    const int n = (int) z.L.size();
    if (z.R.size() != z.L.size()) z.R = z.L;
    if (n < (int) (0.6f * z.fileRate)) { z.valid = false; return; }

    const float fs = z.fileRate;
    std::vector<float> mono ((size_t) n);
    float peak = 0.0f;
    for (int i = 0; i < n; ++i)
    {
        mono[(size_t) i] = 0.5f * (z.L[(size_t) i] + z.R[(size_t) i]);
        peak = std::max (peak, std::abs (mono[(size_t) i]));
    }
    if (peak <= 1.0e-6f) { z.valid = false; return; }

    // onset: first sample above -36 dB of peak, backed off slightly
    int onset = 0;
    for (int i = 0; i < n; ++i)
        if (std::abs (mono[(size_t) i]) > peak * 0.016f) { onset = i; break; }
    onset = std::max (0, onset - (int) (0.002f * fs));

    // RMS in 10 ms windows of a low-passed copy (so broadband bow scratch can't fake "loudness")
    const int win = std::max (32, (int) (0.010f * fs));
    const int nw = n / win;
    std::vector<float> rms ((size_t) nw);
    {
        const float a = std::exp (-kTwoPi * 1500.0f / fs);
        float y1 = 0.0f, y2 = 0.0f;
        double acc = 0.0;
        for (int i = 0; i < nw * win; ++i)
        {
            y1 = (1.0f - a) * mono[(size_t) i] + a * y1;
            y2 = (1.0f - a) * y1 + a * y2;
            acc += y2 * y2;
            if ((i + 1) % win == 0) { rms[(size_t) (i / win)] = (float) std::sqrt (acc / win); acc = 0.0; }
        }
    }

    // sustain level = median RMS of the body of the note
    const int w0 = std::min (nw - 1, (onset + (int) (0.35f * fs)) / win);
    std::vector<float> body (rms.begin() + w0, rms.end());
    std::vector<float> sorted = body;
    std::sort (sorted.begin(), sorted.end());
    const float sustainRms = sorted.empty() ? peak * 0.3f : sorted[sorted.size() / 2];

    // settle point: start of the first 60 ms that stays above 80% of the sustain level
    // (the end of the bow "swell"; a short scratch burst at the onset doesn't count).
    // Section recordings wander in level, so cap the swell at half a second.
    int settleW = std::min (nw - 1, (onset + (int) (0.5f * fs)) / win);
    for (int w = onset / win; w + 6 < nw && w < settleW; ++w)
    {
        bool steady = true;
        for (int k = 0; k < 6 && steady; ++k) steady = rms[(size_t) (w + k)] >= 0.8f * sustainRms;
        if (steady) { settleW = w; break; }
    }
    z.onset = onset;
    z.settle = std::max (onset, settleW * win);

    // end of usable sustain: last window still above 60% of sustain loudness (low-passed)
    int endW = nw - 1;
    for (int w = nw - 1; w > settleW; --w)
        if (rms[(size_t) w] >= 0.6f * sustainRms) { endW = w; break; }

    int loopEnd = std::min (n - 4, endW * win - (int) (0.03f * fs));
    int loopStart = z.settle + (int) (0.45f * fs);
    if (loopEnd - loopStart < (int) (0.5f * fs))
        loopStart = std::max (z.settle + (int) (0.05f * fs), loopEnd - (int) (0.5f * fs));

    int xfade = std::min ((int) (0.25f * fs), (loopEnd - loopStart) / 3);
    if (loopStart - xfade < z.settle) xfade = std::max (64, loopStart - z.settle);

    // nudge loop start (±6 ms) to where the waveform best matches the loop end
    {
        const int search = (int) (0.006f * fs), cmp = std::min ((int) (0.012f * fs), xfade);
        double best = -1.0e30;
        int bestOff = 0;
        for (int off = -search; off <= search; ++off)
        {
            const int a = loopStart + off - cmp, b = loopEnd - cmp;
            if (a < 0 || b < 0) continue;
            double s = 0.0;
            for (int i = 0; i < cmp; ++i) s += mono[(size_t) (a + i)] * mono[(size_t) (b + i)];
            if (s > best) { best = s; bestOff = off; }
        }
        loopStart += bestOff;
    }

    if (loopEnd - loopStart < 64 || loopStart - xfade < 0) { z.valid = false; return; }

    // equal-power crossfade baked into the end of the loop: the last 'xfade' samples
    // blend into the material just before loopStart, so the jump back is seamless
    for (auto* ch : { &z.L, &z.R })
    {
        auto& d = *ch;
        for (int i = 0; i < xfade; ++i)
        {
            const float t = (float) i / (float) xfade;
            const int dst = loopEnd - xfade + i;
            const int src = loopStart - xfade + i;
            d[(size_t) dst] = d[(size_t) dst] * std::cos (t * kPi * 0.5f) + d[(size_t) src] * std::sin (t * kPi * 0.5f);
        }
    }
    // the interpolator reads a few samples past loopEnd: make them the ones after loopStart
    for (auto* ch : { &z.L, &z.R })
        for (int k = 0; k < 4 && loopEnd + k < n; ++k)
            (*ch)[(size_t) (loopEnd + k)] = (*ch)[(size_t) (loopStart + k)];
    z.loopStart = loopStart;
    z.loopEnd = loopEnd;

    // Level riding map: smooth the loudness over ~150 ms (keeps bowing/vibrato texture),
    // then store the gain that brings each moment to the sustain level. Real section
    // recordings (especially soft ones) swell for ~1 s and drift; live playing wants steady.
    {
        const int smoothW = 15;
        z.compWin = win;
        z.levelComp.assign ((size_t) nw, 1.0f);
        for (int w = 0; w < nw; ++w)
        {
            double acc = 0.0; int c = 0;
            for (int k = std::max (0, w - smoothW / 2); k <= std::min (nw - 1, w + smoothW / 2); ++k) { acc += rms[(size_t) k]; ++c; }
            const float local = (float) (acc / std::max (1, c));
            z.levelComp[(size_t) w] = clampf (sustainRms / std::max (1.0e-6f, local), 0.5f, 3.0f);
        }
        // the audio is crossfaded into the loop seam, so the gain map must be too
        // (otherwise the jump back to loopStart steps the gain = click)
        const std::vector<float> orig = z.levelComp;
        auto at = [&] (int sample) { return orig[(size_t) std::min (nw - 1, std::max (0, sample / win))]; };
        for (int i = 0; i < xfade; i += win / 4)
        {
            const float t = (float) i / (float) xfade;
            const int dstW = (loopEnd - xfade + i) / win;
            if (dstW < 0 || dstW >= nw) continue;
            z.levelComp[(size_t) dstW] = at (loopEnd - xfade + i) * (1.0f - t) + at (loopStart - xfade + i) * t;
        }
        // windows at/after the seam continue from loopStart (the gain is interpolated between windows)
        const int lastW = (loopEnd - 1) / win;
        if (lastW >= 0 && lastW < nw) z.levelComp[(size_t) lastW] = at (loopStart - 1);
        for (int k = 1; k <= 2 && lastW + k < nw; ++k)
            z.levelComp[(size_t) (lastW + k)] = at (loopStart - 1 + k * win);
    }

    // normalise sustain loudness so neighbouring zones match; soft layer sits lower
    const float target = 0.12f * (z.layer == 0 ? softLayerLevel : 1.0f);
    z.gain = target / std::max (1.0e-5f, sustainRms);
    z.valid = true;
}

struct SampleSet
{
    std::vector<Zone> zones;
    // index lists per section/layer, sorted by root
    std::array<std::array<std::vector<int>, 2>, kNumSections> byLayer;
    std::array<int, kNumSections> lowest { 127, 127, 127 }, highest { 0, 0, 0 };

    void index()
    {
        for (auto& s : byLayer) for (auto& l : s) l.clear();
        lowest = { 127, 127, 127 }; highest = { 0, 0, 0 };
        for (int i = 0; i < (int) zones.size(); ++i)
        {
            const auto& z = zones[(size_t) i];
            if (! z.valid) continue;
            byLayer[(size_t) z.section][(size_t) z.layer].push_back (i);
            lowest[(size_t) z.section] = std::min (lowest[(size_t) z.section], z.root);
            highest[(size_t) z.section] = std::max (highest[(size_t) z.section], z.root);
        }
        for (auto& s : byLayer)
            for (auto& l : s)
                std::sort (l.begin(), l.end(), [this] (int a, int b) { return zones[(size_t) a].root < zones[(size_t) b].root; });
        // a section with only one layer uses it for both
        for (auto& s : byLayer)
        {
            if (s[0].empty()) s[0] = s[1];
            if (s[1].empty()) s[1] = s[0];
        }
    }

    bool hasSection (int s) const { return ! byLayer[(size_t) s][0].empty(); }
    bool empty() const { return ! (hasSection (0) || hasSection (1) || hasSection (2)); }

    int nearest (int section, int layer, int note) const
    {
        const auto& l = byLayer[(size_t) section][(size_t) layer];
        int best = -1, bestD = 1000;
        for (int idx : l)
        {
            // prefer recordings at or slightly above the note (shifting down sounds more natural)
            int d = zones[(size_t) idx].root - note;
            d = d >= 0 ? d * 2 : -d * 2 + 1;
            if (d < bestD) { bestD = d; best = idx; }
        }
        return best;
    }
};

// Which sections play a note, and how loud: celli low, violas middle, violins high,
// overlapping like a real section so the hand-offs are seamless.
inline std::array<float, kNumSections> sectionWeights (const SampleSet& set, int note)
{
    std::array<float, kNumSections> w {
        1.0f - smoothstep (52.0f, 62.0f, (float) note),                                       // celli
        smoothstep (45.0f, 53.0f, (float) note) * (1.0f - smoothstep (70.0f, 80.0f, (float) note)), // violas
        smoothstep (55.0f, 64.0f, (float) note)                                               // violins
    };
    for (int s = 0; s < kNumSections; ++s)
    {
        if (! set.hasSection (s)) { w[(size_t) s] = 0.0f; continue; }
        // stay inside each section's recorded range (allow a few semitones of stretch)
        if (note < set.lowest[(size_t) s] - 2 || note > set.highest[(size_t) s] + 5) w[(size_t) s] = 0.0f;
    }
    float sum = 0.0f;
    for (float x : w) sum += x * x;
    if (sum < 1.0e-6f)
    {
        // nothing covers this note: use the closest section that exists
        int best = -1, bestD = 1000;
        for (int s = 0; s < kNumSections; ++s)
            if (set.hasSection (s))
            {
                const int d = note < set.lowest[(size_t) s] ? set.lowest[(size_t) s] - note
                            : (note > set.highest[(size_t) s] ? note - set.highest[(size_t) s] : 0);
                if (d < bestD) { bestD = d; best = s; }
            }
        if (best >= 0) w[(size_t) best] = 1.0f;
        return w;
    }
    const float norm = 1.0f / std::sqrt (sum);
    for (float& x : w) x *= norm;
    return w;
}

struct SampleSettings
{
    float attackS = 0.010f;
    float releaseS = 0.45f;
    float bite = 0.6f;
    float skipSoftS = 0.04f;    // how far past the settled point soft notes start
};

struct SampleVoice
{
    struct Stream
    {
        int zone = -1;
        double pos = 0.0;
        float gain = 0.0f;
        float panL = 1.0f, panR = 1.0f;
        double baseInc = 1.0;   // playback rate before pitch bend
    };
    static constexpr int kMaxStreams = 4; // 2 sections x 2 layers
    std::array<Stream, kMaxStreams> streams;
    int numStreams = 0;

    Adsr env;
    float sr = 44100.0f;
    int note = -1;
    float velocity = 0.0f;
    // live dynamic (aftertouch) rides the level relative to the note-on velocity
    float dynGain = 1.0f, dynGainTarget = 1.0f, dynCoef = 0.999f;
    void setDynamic (float d) { dynGainTarget = (0.45f + 0.55f * clampf (d, 0.0f, 1.0f)) / (0.45f + 0.55f * velocity); }
    float age = 0.0f;
    bool held = false;

    void prepare (float sampleRate) { sr = sampleRate; env.setSampleRate (sr); dynCoef = std::exp (-1.0f / (0.035f * sr)); }
    bool active() const { return env.active(); }

    void start (const SampleSet& set, int midiNote, float vel, const SampleSettings& st)
    {
        note = midiNote;
        velocity = vel;
        dynGain = dynGainTarget = 1.0f;
        age = 0.0f;
        held = true;
        numStreams = 0;

        const float atk = std::max (0.002f, st.attackS * (1.15f - 0.4f * vel));
        env.set (atk, 0.15f, 1.0f, st.releaseS);
        env.noteOn();

        // velocity crossfade between the soft and loud recordings
        const float m = smoothstep (0.25f, 0.9f, vel);
        const float layerGain[2] = { std::cos (m * kPi * 0.5f), std::sin (m * kPi * 0.5f) };

        auto weights = sectionWeights (set, midiNote);
        // keep the two strongest sections
        std::array<int, kNumSections> order { 0, 1, 2 };
        std::sort (order.begin(), order.end(), [&] (int a, int b) { return weights[(size_t) a] > weights[(size_t) b]; });

        for (int k = 0; k < 2; ++k)
        {
            const int s = order[(size_t) k];
            if (weights[(size_t) s] < 0.05f) continue;
            const int softZone = set.nearest (s, 0, midiNote);
            const int loudZone = set.nearest (s, 1, midiNote);
            const bool oneLayer = softZone == loudZone;     // section recorded at one dynamic only
            for (int layer = 0; layer < (oneLayer ? 1 : 2); ++layer)
            {
                const float lg = oneLayer ? 1.0f : layerGain[layer];
                if (lg < 0.02f) continue;
                const int zi = layer == 0 ? softZone : loudZone;
                if (zi < 0 || numStreams >= kMaxStreams) continue;
                const Zone& z = set.zones[(size_t) zi];

                // Start point: soft notes start past the bow's settle point (no scratch, smooth),
                // hard notes keep more of the real attack (bite). Never the slow swell.
                // keep at most ~25 ms of the real bow catch, and only on hard notes
                const float attackLen = (float) (z.settle - z.onset);
                const float hard = std::pow (clampf (vel * (0.4f + 0.6f * st.bite), 0.0f, 1.0f), 2.0f);
                const float keepSamples = std::min (attackLen, 0.025f * z.fileRate * hard);
                double start = (double) z.settle - keepSamples;
                start += (1.0f - vel) * st.skipSoftS * z.fileRate;
                start = std::min (start, (double) z.loopStart - 1.0);

                auto& str = streams[(size_t) numStreams++];
                str.zone = zi;
                str.pos = std::max ((double) z.onset, start);
                // velocity also sets level (on top of the soft/loud recordings)
                str.gain = weights[(size_t) s] * lg * z.gain * (0.45f + 0.55f * vel);
                // celli slightly left, violins slightly right, like a stage layout
                const float pan = s == Cellos ? 0.62f : (s == Violas ? 0.5f : 0.4f);
                str.panL = std::cos (pan * kPi * 0.5f) * 1.41f;
                str.panR = std::sin (pan * kPi * 0.5f) * 1.41f;
                str.baseInc = std::pow (2.0, (midiNote - z.root) / 12.0) * (double) z.fileRate / (double) sr;
            }
        }
    }

    void stop() { held = false; env.noteOff(); }
    void kill() { env.kill(); note = -1; numStreams = 0; }

    inline void tick (const SampleSet& set, float& outL, float& outR, float pitchRatio)
    {
        const float e = env.process();
        if (! env.active()) { note = -1; outL = outR = 0.0f; return; }
        age += 1.0f / sr;

        float l = 0.0f, r = 0.0f;
        for (int k = 0; k < numStreams; ++k)
        {
            auto& s = streams[(size_t) k];
            const Zone& z = set.zones[(size_t) s.zone];
            const int n = (int) z.L.size();
            const float a = hermite (z.L.data(), n, s.pos);
            const float b = hermite (z.R.data(), n, s.pos);
            // level riding (interpolated between 10 ms points)
            float comp = 1.0f;
            if (! z.levelComp.empty())
            {
                const double wp = s.pos / (double) z.compWin;
                const int w0 = std::min ((int) wp, (int) z.levelComp.size() - 1);
                const int w1 = std::min (w0 + 1, (int) z.levelComp.size() - 1);
                comp = lerpf (z.levelComp[(size_t) w0], z.levelComp[(size_t) w1], (float) (wp - (double) w0));
            }
            const float g = s.gain * comp;
            l += a * g * s.panL;
            r += b * g * s.panR;

            s.pos += s.baseInc * (double) pitchRatio;
            if (s.pos >= (double) z.loopEnd) s.pos -= (double) (z.loopEnd - z.loopStart);
        }
        dynGain = dynGainTarget + (dynGain - dynGainTarget) * dynCoef;
        outL = l * e * dynGain;
        outR = r * e * dynGain;
    }
};
} // namespace sjam
