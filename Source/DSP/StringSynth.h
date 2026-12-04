// SJAM Strings - the complete instrument (both engines + shared tone/FX chain). No JUCE dependency.
#pragma once

#include "ModelEngine.h"
#include "SampleEngine.h"
#include "ViolinBody.h"

namespace sjam
{
struct SynthParams
{
    int engine = 0;             // 0 = Modelled, 1 = Sampled, 2 = Layered (A+B)  (Test Mode switch)
    float attackMs = 10.0f;     // fast by default
    float releaseMs = 450.0f;
    float bite = 0.6f;          // how much harder playing adds bite/brightness
    float tone = 0.25f;         // base brightness for soft notes (0..1)
    float smooth = 0.6f;        // anti-scratch amount (0..1)
    float vibrato = 0.6f;       // modelled vibrato depth (0..1 = 0..40 cents); the mod wheel takes over once moved
    float aftertouch = 1.0f;    // how much aftertouch drives the bow (0 = velocity only)
    float width = 0.7f;
    float reverb = 0.22f;       // wet amount
    float outputDb = 0.0f;
    float velCurve = 0.0f;      // -1 soft .. +1 hard response
    int players = 1;            // modelled players per note (1 = solo violin, 2-4 = section)
};

// Per-voice velocity filter: brighter as you play harder, with a short "bow catch" opening
struct ToneFilter
{
    Svf l, r;
    float fenv = 0.0f, fenvCoef = 0.999f;
    float velOct = 0.0f, envOct = 0.0f;
    int counter = 0;

    float bite = 0.6f;
    void setDynamic (float d) { velOct = 4.3f * bite * std::pow (clampf (d, 0.0f, 1.0f), 1.15f); }
    void start (float vel, float biteAmt, float sr)
    {
        l.reset(); r.reset();
        bite = biteAmt;
        setDynamic (vel);
        envOct = 1.2f * bite * vel * vel;           // only hard notes get the transient flash
        fenv = 1.0f;
        fenvCoef = std::exp (-1.0f / (0.22f * sr));
        counter = 0;
    }
    inline void process (float& a, float& b, float baseHz, float extraOct, float sr)
    {
        if ((counter++ & 15) == 0)
        {
            const float hz = baseHz * std::pow (2.0f, velOct + envOct * fenv + extraOct);
            l.set (hz, 0.62f, sr);
            r.set (hz, 0.62f, sr);
        }
        fenv *= fenvCoef;
        a = l.process (a);
        b = r.process (b);
    }
};

// Compact 8-line feedback-delay-network hall
struct Hall
{
    static constexpr int N = 8;
    std::array<DelayLine, N> d;
    std::array<float, N> len {}, lp {};
    DelayLine pre;
    float sr = 44100.0f, fb = 0.8f, damp = 0.3f;

    void prepare (float sampleRate)
    {
        sr = sampleRate;
        const float base[N] = { 1201, 1453, 1617, 1789, 1951, 2129, 2297, 2459 };
        for (int i = 0; i < N; ++i)
        {
            len[(size_t) i] = base[i] * sr / 44100.0f;
            d[(size_t) i].allocate ((int) len[(size_t) i] + 8);
            lp[(size_t) i] = 0.0f;
        }
        pre.allocate ((int) (0.05f * sr) + 8);
        setDecay (2.3f);
    }
    void setDecay (float rt60)
    {
        const float avg = 1830.0f * sr / 44100.0f;
        fb = std::pow (10.0f, -3.0f * avg / (rt60 * sr));
        damp = 0.35f;
    }
    void clear() { for (auto& x : d) x.clear(); pre.clear(); lp.fill (0.0f); }

    inline void process (float inL, float inR, float& outL, float& outR)
    {
        pre.push (0.5f * (inL + inR));
        const float x = pre.read (0.02f * sr);
        std::array<float, N> o;
        for (int i = 0; i < N; ++i)
        {
            float y = d[(size_t) i].read (len[(size_t) i]);
            lp[(size_t) i] += (1.0f - damp) * (y - lp[(size_t) i]);
            o[(size_t) i] = lp[(size_t) i];
        }
        // Householder mixing
        float sum = 0.0f;
        for (float v : o) sum += v;
        sum *= 2.0f / (float) N;
        for (int i = 0; i < N; ++i)
            d[(size_t) i].push (x + fb * (o[(size_t) i] - sum));
        outL = (o[0] - o[2] + o[4] - o[6]) * 0.5f;
        outR = (o[1] - o[3] + o[5] - o[7]) * 0.5f;
    }
};

class StringSynth
{
public:
    static constexpr int kVoices = 16;

    // Level calibration so both engines sound equally loud in Test Mode (fair A/B)
    static constexpr float kModelLevel = 0.46f;   // re-matched after the fitted violin body
    static constexpr float kSampleLevel = 1.0f;

    void prepare (float sampleRate)
    {
        sr = sampleRate;
        for (int i = 0; i < kVoices; ++i)
        {
            mv[(size_t) i].prepare (sr, 0x1234u + (uint32_t) i * 7919u);
            sv[(size_t) i].prepare (sr);
        }
        hall.prepare (sr);
        body.prepare (sr);
        for (auto* g : { &gainA, &gainB }) g->setTime (0.04f, sr);
        gainA.reset (engineGainA (params.engine));
        gainB.reset (engineGainB (params.engine));
        dynGain.setTime (0.02f, sr);
        dynGain.reset (0.0f);
        updateStaticFilters();
        reset();
    }

    void reset()
    {
        for (auto& v : mv) v.kill();
        for (auto& v : sv) v.kill();
        hall.clear();
        body.reset();
        dipL.reset(); dipR.reset(); shelfL.reset(); shelfR.reset(); hpL.reset(); hpR.reset();
        detBand.reset();
        sustainDown = false;
    }

    void setParams (const SynthParams& p)
    {
        const bool smoothChanged = p.smooth != params.smooth;
        params = p;
        modelSt.attackS = params.attackMs * 0.001f;
        modelSt.releaseS = params.releaseMs * 0.001f;
        modelSt.bite = params.bite;
        updateVibrato();
        modelSt.width = params.width;
        modelSt.players = params.players;
        sampleSt.attackS = modelSt.attackS;
        sampleSt.releaseS = modelSt.releaseS;
        sampleSt.bite = params.bite;
        if (smoothChanged) updateStaticFilters();
    }
    const SynthParams& getParams() const { return params; }

    // The sample set is swapped by the host wrapper while processing is suspended
    void setSampleSet (std::shared_ptr<const SampleSet> s)
    {
        for (auto& v : sv) v.kill();
        samples = std::move (s);
    }
    bool hasSamples() const { return samples && ! samples->empty(); }

    // ---------------------------------------------------------------- MIDI
    void noteOn (int note, float vel01)
    {
        const float v = applyCurve (vel01);
        // retriggering a ringing note: let the old one release naturally
        for (int i = 0; i < kVoices; ++i)
        {
            if (mv[(size_t) i].note == note && mv[(size_t) i].held) { mv[(size_t) i].stop(); mSustained[(size_t) i] = false; }
            if (sv[(size_t) i].note == note && sv[(size_t) i].held) { sv[(size_t) i].stop(); sSustained[(size_t) i] = false; }
        }

        // Both engines always receive notes, so flipping A/B mid-chord keeps sounding
        {
            const int i = pickVoice (true);
            mv[(size_t) i].start (note, v, modelSt);
            mTone[(size_t) i].start (v, params.bite, sr);
            if (channelAt > 0.0f) applyDynamic (i, true, v, channelAt);
            mStamp[(size_t) i] = ++clock;
            mSustained[(size_t) i] = false;
        }
        if (hasSamples())
        {
            const int i = pickVoice (false);
            sv[(size_t) i].start (*samples, note, v, sampleSt);
            sTone[(size_t) i].start (v, params.bite, sr);
            if (channelAt > 0.0f) applyDynamic (i, false, v, channelAt);
            sStamp[(size_t) i] = ++clock;
            sSustained[(size_t) i] = false;
        }
    }

    void noteOff (int note)
    {
        for (int i = 0; i < kVoices; ++i)
        {
            if (mv[(size_t) i].note == note && mv[(size_t) i].held)
            {
                if (sustainDown) mSustained[(size_t) i] = true; else mv[(size_t) i].stop();
            }
            if (sv[(size_t) i].note == note && sv[(size_t) i].held)
            {
                if (sustainDown) sSustained[(size_t) i] = true; else sv[(size_t) i].stop();
            }
        }
    }

    void sustainPedal (bool down)
    {
        sustainDown = down;
        if (! down)
            for (int i = 0; i < kVoices; ++i)
            {
                if (mSustained[(size_t) i]) { mv[(size_t) i].stop(); mSustained[(size_t) i] = false; }
                if (sSustained[(size_t) i]) { sv[(size_t) i].stop(); sSustained[(size_t) i] = false; }
            }
    }

    void allNotesOff()
    {
        sustainDown = false;
        for (auto& v : mv) if (v.held) v.stop();
        for (auto& v : sv) if (v.held) v.stop();
        mSustained.fill (false);
        sSustained.fill (false);
    }

    void pitchBend (float semitones) { bendRatio = std::pow (2.0f, semitones / 12.0f); }
    // Mod wheel = vibrato depth (0 = straight tone, full = intense ~40 cents). Until the wheel is
    // touched, the Vibrato knob sets the depth.
    void modWheel (float v01) { mod = clampf (v01, 0.0f, 1.0f); modTouched = true; updateVibrato(); }

    // Aftertouch = bow pressure/speed. Press in quickly for a fast, biting attack; ease in for a
    // swell; keep shaping the tone while the note sustains. Velocity still sets the initial bow catch.
    void channelPressure (float v01)
    {
        channelAt = clampf (v01, 0.0f, 1.0f);
        for (int i = 0; i < kVoices; ++i)
        {
            if (mv[(size_t) i].held) applyDynamic (i, true, mv[(size_t) i].velocity, channelAt);
            if (sv[(size_t) i].held) applyDynamic (i, false, sv[(size_t) i].velocity, channelAt);
        }
    }
    void polyPressure (int note, float v01)
    {
        const float at = clampf (v01, 0.0f, 1.0f);
        for (int i = 0; i < kVoices; ++i)
        {
            if (mv[(size_t) i].held && mv[(size_t) i].note == note) applyDynamic (i, true, mv[(size_t) i].velocity, at);
            if (sv[(size_t) i].held && sv[(size_t) i].note == note) applyDynamic (i, false, sv[(size_t) i].velocity, at);
        }
    }
    void expression (float v01) { expr = clampf (v01, 0.0f, 1.0f); }

    // ---------------------------------------------------------------- audio
    void render (float* outL, float* outR, int numSamples)
    {
        const float targetA = engineGainA (params.engine), targetB = engineGainB (params.engine);
        const float baseHz = 800.0f * std::pow (2.0f, params.tone * 2.5f);    // soft-note brightness ~0.8 .. 4.5 kHz
        const float modOct = 0.0f;
        const float out = dbToGain (params.outputDb - 3.0f);   // -3 dB master trim for live headroom
        const float wet = params.reverb;
        const float exprGain = 0.25f + 0.75f * expr;

        for (int n = 0; n < numSamples; ++n)
        {
            const float gm = gainA.process (targetA), gs = gainB.process (targetB);

            float ml = 0.0f, mr = 0.0f, sl = 0.0f, sr_ = 0.0f;

            if (gm > 1.0e-4f || targetA > 0.0f)
            {
                for (int i = 0; i < kVoices; ++i)
                {
                    auto& v = mv[(size_t) i];
                    if (! v.bowEnv.active()) continue;
                    float a, b;
                    v.tick (a, b, bendRatio, 0.0f, modelSt);
                    mTone[(size_t) i].process (a, b, baseHz, modOct, sr);
                    ml += a; mr += b;
                }
                // the violin body, fitted from real recordings (modelled engine only: samples have their own)
                body.process (ml, mr);
            }

            if (hasSamples() && (gs > 1.0e-4f || targetB > 0.0f))
            {
                for (int i = 0; i < kVoices; ++i)
                {
                    auto& v = sv[(size_t) i];
                    if (! v.active()) continue;
                    float a, b;
                    v.tick (*samples, a, b, bendRatio);
                    sTone[(size_t) i].process (a, b, baseHz * 1.6f, modOct, sr);
                    sl += a; sr_ += b;
                }
            }

            float l = (ml * kModelLevel * gm + sl * kSampleLevel * gs) * exprGain;
            float r = (mr * kModelLevel * gm + sr_ * kSampleLevel * gs) * exprGain;

            // ---- smoothing: dynamic de-harsh around 3.5 kHz + gentle top shelf
            float bp;
            detBand.process (0.5f * (l + r), &bp);
            bandEnv = std::max (bp * bp, bandEnv * envCoef);
            fullEnv = std::max (0.25f * (l + r) * (l + r), fullEnv * envCoef);
            if ((dynCounter++ & 31) == 0)
            {
                const float ratio = std::sqrt (bandEnv / std::max (1.0e-9f, fullEnv));
                const float harsh = clampf ((ratio - 0.22f) / 0.3f, 0.0f, 1.0f);
                const float cutDb = -(2.5f + 5.0f * harsh) * params.smooth;
                const float g = dynGain.process (cutDb);
                dipL.setPeak (3600.0f, 1.1f, g, sr);
                dipR.setPeak (3600.0f, 1.1f, g, sr);
            }
            l = shelfL.process (dipL.process (hpL.process (l)));
            r = shelfR.process (dipR.process (hpR.process (r)));

            // ---- hall
            float rl, rr;
            hall.process (l, r, rl, rr);
            l = l + wet * rl * 0.6f;
            r = r + wet * rr * 0.6f;

            // ---- output with a soft safety limiter
            outL[n] = softClip (l * out);
            outR[n] = softClip (r * out);
        }
    }

    // for meters / UI
    float engineBlend() const { return gainB.y / std::max (1.0e-4f, gainA.y + gainB.y); }
    int activeVoices() const
    {
        int c = 0;
        for (auto& v : mv) c += v.bowEnv.active() ? 1 : 0;
        return c;
    }

private:
    // A / B / A+B: layered mode sits each engine ~3 dB down so the sum matches either alone
    static float engineGainA (int e) { return e == 1 ? 0.0f : (e == 2 ? 0.707f : 1.0f); }
    static float engineGainB (int e) { return e == 0 ? 0.0f : (e == 2 ? 0.707f : 1.0f); }

    void updateVibrato() { modelSt.vibratoCents = 40.0f * (modTouched ? mod : params.vibrato); }

    void applyDynamic (int i, bool model, float vel, float at)
    {
        // aftertouch takes over from velocity; a floor keeps notes audible before you press in
        const float d = lerpf (vel, std::max (at, vel * 0.3f), params.aftertouch);
        if (model) { mv[(size_t) i].setDynamic (d); mTone[(size_t) i].setDynamic (d); }
        else { sv[(size_t) i].setDynamic (d); sTone[(size_t) i].setDynamic (d); }
    }

    float applyCurve (float v) const
    {
        v = clampf (v, 0.0f, 1.0f);
        return std::pow (v, std::pow (2.0f, -params.velCurve));
    }

    static inline float softClip (float x)
    {
        if (x > 1.5f) return 1.0f;
        if (x < -1.5f) return -1.0f;
        return x - (4.0f / 27.0f) * x * x * x;
    }

    int pickVoice (bool model)
    {
        int best = -1;
        uint64_t oldest = UINT64_MAX;
        // 1) a free voice
        for (int i = 0; i < kVoices; ++i)
        {
            const bool act = model ? mv[(size_t) i].bowEnv.active() : sv[(size_t) i].active();
            if (! act) return i;
        }
        // 2) the oldest released voice, 3) otherwise the oldest voice
        for (int pass = 0; pass < 2 && best < 0; ++pass)
            for (int i = 0; i < kVoices; ++i)
            {
                const bool held = model ? mv[(size_t) i].held : sv[(size_t) i].held;
                const uint64_t st = model ? mStamp[(size_t) i] : sStamp[(size_t) i];
                if ((pass == 0 && held) ) continue;
                if (st < oldest) { oldest = st; best = i; }
            }
        if (model) mv[(size_t) best].kill(); else sv[(size_t) best].kill();
        return best;
    }

    void updateStaticFilters()
    {
        shelfL.setHighShelf (8500.0f, -3.5f * params.smooth, sr);
        shelfR.setHighShelf (8500.0f, -3.5f * params.smooth, sr);
        hpL.setHighPass (32.0f, 0.7f, sr);
        hpR.setHighPass (32.0f, 0.7f, sr);
        detBand.set (3600.0f, 1.2f, sr);
        envCoef = std::exp (-1.0f / (0.03f * sr));
    }

    float sr = 44100.0f;
    SynthParams params;
    ModelSettings modelSt;
    SampleSettings sampleSt;
    std::shared_ptr<const SampleSet> samples;

    std::array<ModelVoice, kVoices> mv;
    std::array<SampleVoice, kVoices> sv;
    std::array<ToneFilter, kVoices> mTone, sTone;
    std::array<uint64_t, kVoices> mStamp {}, sStamp {};
    std::array<bool, kVoices> mSustained {}, sSustained {};
    uint64_t clock = 0;
    bool sustainDown = false;
    float bendRatio = 1.0f, mod = 0.0f, expr = 1.0f;

    Smoother gainA, gainB, dynGain;
    ViolinBody body;
    float channelAt = 0.0f;
    bool modTouched = false;
    Biquad dipL, dipR, shelfL, shelfR, hpL, hpR;
    Svf detBand;
    float bandEnv = 0.0f, fullEnv = 0.0f, envCoef = 0.999f;
    int dynCounter = 0;
    Hall hall;
};
} // namespace sjam
