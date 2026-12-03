// SJAM Strings - small DSP building blocks (no JUCE dependency)
#pragma once

#include <cmath>
#include <cstdint>
#include <algorithm>
#include <vector>

namespace sjam
{
constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 2.0f * kPi;

inline float clampf (float v, float lo, float hi) { return std::min (hi, std::max (lo, v)); }
inline float lerpf (float a, float b, float t) { return a + (b - a) * t; }
inline float dbToGain (float db) { return std::pow (10.0f, db * 0.05f); }
inline float midiToHz (float note) { return 440.0f * std::pow (2.0f, (note - 69.0f) / 12.0f); }
inline float smoothstep (float e0, float e1, float x)
{
    const float t = clampf ((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// Cheap deterministic random numbers (xorshift)
struct Rng
{
    uint32_t s = 0x9E3779B9u;
    explicit Rng (uint32_t seed = 0x9E3779B9u) : s (seed ? seed : 1u) {}
    uint32_t next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    float uni() { return (next() >> 8) * (1.0f / 16777216.0f); }      // 0..1
    float bi() { return uni() * 2.0f - 1.0f; }                          // -1..1
};

// One-pole smoother for parameters
struct Smoother
{
    float y = 0.0f, a = 0.0f;
    void setTime (float seconds, float sr) { a = seconds <= 0.0f ? 0.0f : std::exp (-1.0f / (seconds * sr)); }
    void reset (float v) { y = v; }
    float process (float target) { y = target + (y - target) * a; return y; }
};

// Topology-preserving-transform state variable filter (Zavalishin)
struct Svf
{
    float ic1 = 0.0f, ic2 = 0.0f;
    float g = 0.0f, k = 1.0f, a1 = 0.0f, a2 = 0.0f, a3 = 0.0f;

    void set (float cutoffHz, float q, float sr)
    {
        cutoffHz = clampf (cutoffHz, 10.0f, sr * 0.45f);
        g = std::tan (kPi * cutoffHz / sr);
        k = 1.0f / std::max (0.05f, q);
        a1 = 1.0f / (1.0f + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
    }
    void reset() { ic1 = ic2 = 0.0f; }

    // returns low-pass; band-pass/high-pass via out params
    inline float process (float x, float* bp = nullptr, float* hp = nullptr)
    {
        const float v3 = x - ic2;
        const float v1 = a1 * ic1 + a2 * v3;
        const float v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2.0f * v1 - ic1;
        ic2 = 2.0f * v2 - ic2;
        if (bp) *bp = v1;
        if (hp) *hp = x - k * v1 - v2;
        return v2;
    }
};

// RBJ biquad (transposed direct form II)
struct Biquad
{
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    float z1 = 0, z2 = 0;

    void reset() { z1 = z2 = 0.0f; }

    inline float process (float x)
    {
        const float y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }

    void setPeak (float f, float q, float gainDb, float sr)
    {
        const float A = std::pow (10.0f, gainDb / 40.0f);
        const float w = kTwoPi * clampf (f, 10.0f, sr * 0.45f) / sr;
        const float alpha = std::sin (w) / (2.0f * q);
        const float cw = std::cos (w);
        const float a0 = 1.0f + alpha / A;
        b0 = (1.0f + alpha * A) / a0;
        b1 = (-2.0f * cw) / a0;
        b2 = (1.0f - alpha * A) / a0;
        a1 = (-2.0f * cw) / a0;
        a2 = (1.0f - alpha / A) / a0;
    }

    void setHighShelf (float f, float gainDb, float sr)
    {
        const float A = std::pow (10.0f, gainDb / 40.0f);
        const float w = kTwoPi * clampf (f, 10.0f, sr * 0.45f) / sr;
        const float cw = std::cos (w), sw = std::sin (w);
        const float alpha = sw / 2.0f * std::sqrt (2.0f); // S = 1
        const float sA = 2.0f * std::sqrt (A) * alpha;
        const float a0 = (A + 1) - (A - 1) * cw + sA;
        b0 = A * ((A + 1) + (A - 1) * cw + sA) / a0;
        b1 = -2 * A * ((A - 1) + (A + 1) * cw) / a0;
        b2 = A * ((A + 1) + (A - 1) * cw - sA) / a0;
        a1 = 2 * ((A - 1) - (A + 1) * cw) / a0;
        a2 = ((A + 1) - (A - 1) * cw - sA) / a0;
    }

    void setHighPass (float f, float q, float sr)
    {
        const float w = kTwoPi * clampf (f, 10.0f, sr * 0.45f) / sr;
        const float alpha = std::sin (w) / (2.0f * q);
        const float cw = std::cos (w);
        const float a0 = 1.0f + alpha;
        b0 = (1.0f + cw) / 2.0f / a0;
        b1 = -(1.0f + cw) / a0;
        b2 = (1.0f + cw) / 2.0f / a0;
        a1 = (-2.0f * cw) / a0;
        a2 = (1.0f - alpha) / a0;
    }
};

// Exponential-segment ADSR (attack is linear so it stays fast and click-free)
struct Adsr
{
    enum Stage { Idle, Attack, Decay, Sustain, Release };
    Stage stage = Idle;
    float value = 0.0f;
    float attackInc = 0.0f, decayCoef = 0.0f, releaseCoef = 0.0f, sustain = 1.0f;
    float sr = 44100.0f;

    void setSampleRate (float s) { sr = s; }
    void set (float attackS, float decayS, float sustainLevel, float releaseS)
    {
        attackInc = 1.0f / std::max (1.0f, attackS * sr);
        decayCoef = std::exp (-1.0f / std::max (1.0f, decayS * sr / 4.6f));
        releaseCoef = std::exp (-1.0f / std::max (1.0f, releaseS * sr / 4.6f)); // ~ -40 dB at releaseS
        sustain = sustainLevel;
    }
    void noteOn() { stage = Attack; }
    void noteOff() { if (stage != Idle) stage = Release; }
    void kill() { stage = Idle; value = 0.0f; }
    bool active() const { return stage != Idle; }

    inline float process()
    {
        switch (stage)
        {
            case Attack:
                value += attackInc;
                if (value >= 1.0f) { value = 1.0f; stage = Decay; }
                break;
            case Decay:
                value = sustain + (value - sustain) * decayCoef;
                if (std::abs (value - sustain) < 1.0e-4f) { value = sustain; stage = Sustain; }
                break;
            case Sustain:
                value = sustain;
                break;
            case Release:
                value *= releaseCoef;
                if (value < 1.0e-5f) { value = 0.0f; stage = Idle; }
                break;
            case Idle: default: value = 0.0f; break;
        }
        return value;
    }
};

// Fractional delay line with 4-point Hermite interpolation
struct DelayLine
{
    std::vector<float> buf;
    int mask = 0, w = 0;

    void allocate (int minSize)
    {
        int n = 1;
        while (n < minSize) n <<= 1;
        buf.assign ((size_t) n, 0.0f);
        mask = n - 1;
        w = 0;
    }
    void clear() { std::fill (buf.begin(), buf.end(), 0.0f); }
    inline void push (float x) { buf[(size_t) w] = x; w = (w + 1) & mask; }

    // read 'delay' samples behind the most recently written sample (delay >= 1)
    inline float read (float delay) const
    {
        const float rp = (float) w - 1.0f - delay;
        int i = (int) std::floor (rp);
        const float f = rp - (float) i;
        const float xm1 = buf[(size_t) ((i - 1) & mask)];
        const float x0 = buf[(size_t) (i & mask)];
        const float x1 = buf[(size_t) ((i + 1) & mask)];
        const float x2 = buf[(size_t) ((i + 2) & mask)];
        const float c1 = 0.5f * (x1 - xm1);
        const float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
        const float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
        return ((c3 * f + c2) * f + c1) * f + x0;
    }
};

// 4-point Hermite interpolation on a raw array
inline float hermite (const float* d, int n, double pos)
{
    int i = (int) pos;
    const float f = (float) (pos - (double) i);
    auto at = [d, n] (int k) { return d[std::min (std::max (k, 0), n - 1)]; };
    const float xm1 = at (i - 1), x0 = at (i), x1 = at (i + 1), x2 = at (i + 2);
    const float c1 = 0.5f * (x1 - xm1);
    const float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
    const float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
    return ((c3 * f + c2) * f + c1) * f + x0;
}
} // namespace sjam
