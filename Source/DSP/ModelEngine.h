// SJAM Strings - modelled engine: bowed-string waveguides played as a small section
#pragma once

#include "DspUtils.h"
#include <array>

namespace sjam
{
// One bowed string (velocity-wave digital waveguide with a friction "bow table",
// after McIntyre/Schumacher/Woodhouse and Smith).
struct BowedString
{
    DelayLine neck, bridge;
    float filtState = 0.0f, filtPole = 0.6f, filtGain = 0.95f;
    float sr = 44100.0f;
    float lastOut = 0.0f;
    static constexpr float kLossCornerHz = 2600.0f;

    // Extra delay (in samples) the loop adds at frequency f: loss-filter phase delay + read offset.
    float loopCompensation (float f) const
    {
        const float w = kTwoPi * f / sr;
        const float phase = std::atan2 (filtPole * std::sin (w), 1.0f - filtPole * std::cos (w));
        // measured residual of the interpolated reads + bow junction (slightly sample-rate dependent)
        const float readOffset = 1.7f - 0.4f * std::log2 (sr / 48000.0f);
        return phase / w + readOffset;
    }

    void prepare (float sampleRate, float lowestHz)
    {
        sr = sampleRate;
        const int maxLen = (int) (sr / lowestHz) + 16;
        neck.allocate (maxLen);
        bridge.allocate (maxLen);
        setLossCorner (kLossCornerHz);
        reset();
    }

    // Loop loss filter corner in Hz (fixed in Hz so the tone is the same at any sample rate).
    // Higher = more upper harmonics survive = brighter string.
    void setLossCorner (float hz) { filtPole = std::exp (-kTwoPi * hz / sr); }
    void reset() { neck.clear(); bridge.clear(); filtState = 0.0f; lastOut = 0.0f; }

    // Seed both travelling waves with a fundamental-period sine so the bow locks
    // straight onto the fundamental instead of briefly catching an upper partial.
    void seed (float period, float amp)
    {
        for (auto* d : { &neck, &bridge })
            for (size_t i = 0; i < d->buf.size(); ++i)
            {
                const float ph = std::fmod ((float) i / period, 1.0f);
                d->buf[i] = amp * std::sin (kTwoPi * ph);
            }
    }

    static inline float bowTable (float dv, float slope)
    {
        const float s = std::abs (dv * slope) + 0.75f;
        const float s2 = s * s;
        return std::min (1.0f, 1.0f / (s2 * s2));
    }

    // loopLen: total loop length in samples; beta: bow position from bridge (0..0.5)
    // slope: friction table slope (lower = more bow pressure)
    inline float tick (float bowVel, float loopLen, float beta, float slope)
    {
        const float bridgeLen = std::max (1.0f, loopLen * beta);
        const float neckLen = std::max (1.0f, loopLen - bridgeLen);

        const float bridgeOut = bridge.read (bridgeLen);
        filtState = (1.0f - filtPole) * filtGain * bridgeOut + filtPole * filtState;
        const float bridgeRefl = -filtState;
        const float nutRefl = -neck.read (neckLen);
        const float stringVel = bridgeRefl + nutRefl;
        const float dv = bowVel - stringVel;
        const float newVel = bowVel != 0.0f ? dv * bowTable (dv, slope) : 0.0f;

        neck.push (bridgeRefl + newVel);
        bridge.push (nutRefl + newVel);
        lastOut = bridgeOut;
        return bridgeOut;
    }
};

struct ModelSettings
{
    float attackS = 0.010f;
    float releaseS = 0.45f;
    float bite = 0.6f;          // how much velocity adds pressure/brightness/bite
    float vibrato = 0.5f;       // 0..1
    float width = 0.7f;         // stereo spread of players
    int players = 4;            // players per note (1..4)
};

// One note played by a small section of bowed strings
struct ModelVoice
{
    static constexpr int kMaxPlayers = 4;
    std::array<BowedString, kMaxPlayers> str;
    struct PlayerState
    {
        float detune = 1.0f;     // frequency ratio
        float vibRate = 5.5f, vibPhase = 0.0f;
        float pressJit = 0.0f, betaJit = 0.0f;
        float pan = 0.5f, delaySamples = 0.0f;
        float gainL = 0.7f, gainR = 0.7f;
        float comp = 3.0f;       // tuning compensation for this player's loop
        // closed-loop tuning: measures the period actually played and trims the loop
        Svf trackFilt;
        float trackPrev = 0.0f, phaseAcc = 0.0f, trim = 0.0f;
        int crossings = 0;
    };
    std::array<PlayerState, kMaxPlayers> ps;

    Adsr bowEnv;
    Biquad brillL, brillR;
    float sr = 44100.0f;
    int note = -1;
    float velocity = 0.0f;
    float freq = 440.0f;
    float age = 0.0f;           // seconds since note-on
    bool held = false;
    float releaseLevelAtOff = 0.0f;
    Rng rng;

    void prepare (float sampleRate, uint32_t seed)
    {
        sr = sampleRate;
        rng = Rng (seed);
        for (auto& s : str) s.prepare (sr, 25.0f);
        bowEnv.setSampleRate (sr);
        brillL.setHighShelf (2000.0f, 12.0f, sr);
        brillR.setHighShelf (2000.0f, 12.0f, sr);
    }

    bool active() const { return bowEnv.active() || note >= 0; }

    void start (int midiNote, float vel, const ModelSettings& st)
    {
        note = midiNote;
        velocity = vel;
        freq = midiToHz ((float) midiNote);
        age = 0.0f;
        held = true;

        // fast attack, a touch quicker when played hard
        const float atk = std::max (0.002f, st.attackS * (1.15f - 0.4f * vel));
        bowEnv.set (atk, 0.12f, 0.92f, st.releaseS);
        bowEnv.noteOn();

        const int n = std::max (1, std::min (kMaxPlayers, st.players));
        for (int i = 0; i < kMaxPlayers; ++i)
        {
            auto& p = ps[(size_t) i];
            const float cents = (n == 1) ? 0.0f : rng.bi() * 6.0f;   // natural section spread
            p.detune = std::pow (2.0f, cents / 1200.0f);
            p.vibRate = 5.0f + rng.uni() * 1.1f;
            p.vibPhase = rng.uni() * kTwoPi;
            p.pressJit = rng.bi() * 0.06f;
            p.betaJit = rng.bi() * 0.015f;
            p.delaySamples = rng.uni() * 0.004f * sr;              // players don't start perfectly together
            const float spread = (n == 1) ? 0.0f : ((float) i / (float) (n - 1) - 0.5f) * st.width;
            p.pan = 0.5f + spread;
            p.gainL = std::cos (p.pan * kPi * 0.5f);
            p.gainR = std::sin (p.pan * kPi * 0.5f);
            // harder playing = brighter string (more harmonics survive each round trip)
            str[(size_t) i].setLossCorner (lossCornerFor (vel, st));
            p.comp = str[(size_t) i].loopCompensation (freq * p.detune);
            p.trackFilt.reset();
            p.trackFilt.set (freq * p.detune * 1.3f, 0.7f, sr);
            p.trackPrev = 0.0f; p.phaseAcc = 0.0f; p.crossings = 0;
            if (i >= n || std::abs (str[(size_t) i].lastOut) < 1.0e-4f) p.trim = 0.0f;
            if (i < n && std::abs (str[(size_t) i].lastOut) < 1.0e-4f)
            {
                str[(size_t) i].reset();
                str[(size_t) i].seed (sr / (freq * p.detune), 0.1f);
            }
        }
    }

    void stop() { held = false; bowEnv.noteOff(); }
    void kill() { bowEnv.kill(); note = -1; for (auto& s : str) s.reset(); }

    // The string itself stays bright and stable; velocity brightness is shaped afterwards
    // by the per-voice tone filter, which is predictable on every note.
    static float lossCornerFor (float vel, const ModelSettings& st)
    {
        return 6500.0f + 1000.0f * clampf (vel * st.bite, 0.0f, 1.0f);
    }

    // Renders one sample (stereo, adds into l/r). Returns false when finished.
    inline void tick (float& outL, float& outR, float pitchRatio, float extraBite, const ModelSettings& st)
    {
        const float env = bowEnv.process();
        if (! bowEnv.active())
        {
            // let the strings ring out a little after the bow is lifted, then stop
            note = -1;
            outL = outR = 0.0f;
            return;
        }

        const float dt = 1.0f / sr;
        age += dt;

        const float v = clampf (velocity + extraBite * 0.35f, 0.0f, 1.0f);
        const float biteAmt = st.bite;

        // Bow pressure: soft notes = light bow (round, smooth), hard notes = more pressure (more harmonics)
        // Top octave needs a lighter bow to stay on the fundamental
        const float high = clampf (((float) note - 82.0f) / 14.0f, 0.0f, 1.0f);
        // moderate, narrow pressure range keeps every note in steady Helmholtz motion
        const float basePressure = (0.30f + biteAmt * 0.14f * v) * (1.0f - 0.45f * high);
        // Attack "bite": a brief pressure spike on hard notes only (the bow catching the string)
        const float bite = biteAmt * v * v * 0.28f * (1.0f - 0.6f * high) * std::exp (-age / 0.035f);
        // Bow position: soft = further from the bridge (darker), hard = nearer the bridge (brighter)
        const float beta = lerpf (0.15f, 0.13f, biteAmt * v) + 0.05f * high;
        // Bow speed: kept inside the model's stable (Helmholtz) region; loudness comes from 'level'
        const float bowVel = (0.06f + 0.05f * v) * env;
        const float level = 0.45f + 0.55f * v;

        // delayed vibrato: starts ~0.18 s in, fades in over ~0.4 s
        const float vibAmt = st.vibrato * smoothstep (0.18f, 0.6f, age);
        const float vibCents = 11.0f * vibAmt;

        const int n = std::max (1, std::min (kMaxPlayers, st.players));
        // closed-loop tuning only where the model drifts (upper register); low strings are already in tune
        const float trackGain = 0.15f * smoothstep (64.0f, 76.0f, (float) note);
        float l = 0.0f, r = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            auto& p = ps[(size_t) i];
            p.vibPhase += kTwoPi * p.vibRate * dt;
            if (p.vibPhase > kTwoPi) p.vibPhase -= kTwoPi;

            float bv = bowVel;
            if (p.delaySamples > 0.0f) { p.delaySamples -= 1.0f; bv = 0.0f; }

            const float vib = std::pow (2.0f, vibCents * std::sin (p.vibPhase) / 1200.0f);
            const float f = freq * p.detune * vib * pitchRatio;
            const float targetPeriod = sr / f;
            const float loopLen = std::max (4.0f, targetPeriod - p.comp - p.trim);
            const float pressure = clampf (basePressure + bite + p.pressJit * 0.5f, 0.05f, 0.82f);
            const float slope = 5.0f - 4.0f * pressure;
            const float b = clampf (beta + p.betaJit, 0.06f, 0.3f);

            const float y = str[(size_t) i].tick (bv, loopLen, b, slope);

            // --- pitch tracker: count target cycles elapsed between upward zero crossings
            const float inc = 1.0f / targetPeriod;
            p.phaseAcc += inc;
            const float t = p.trackFilt.process (y);
            if (p.trackPrev < 0.0f && t >= 0.0f)
            {
                const float frac = p.trackPrev / (p.trackPrev - t);           // crossing position inside this sample
                const float phaseAtCross = p.phaseAcc - (1.0f - frac) * inc;  // target cycles in the measured cycle
                if (++p.crossings > 3 && age > 0.09f && phaseAtCross > 0.8f && phaseAtCross < 1.25f)
                {
                    const float errSamples = (phaseAtCross - 1.0f) * targetPeriod; // + = playing flat
                    p.trim = clampf (p.trim + trackGain * errSamples, -0.04f * targetPeriod, 0.04f * targetPeriod);
                }
                p.phaseAcc = (1.0f - frac) * inc;
            }
            p.trackPrev = t;
            l += y * p.gainL;
            r += y * p.gainR;
        }
        // the envelope also shapes the output, so seeded strings fade in over the attack time
        const float norm = env * level / std::sqrt ((float) n);
        // Bridge "brilliance" lift: gives the velocity filter real top end to reveal on hard notes
        outL = brillL.process (l * norm);
        outR = brillR.process (r * norm);
    }
};
} // namespace sjam
