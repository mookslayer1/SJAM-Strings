// SJAM Strings - violin body: the bridge drives a body whose response is fitted from real
// violin recordings (BodyData.h). Built as a minimum-phase FIR for the host sample rate.
#pragma once

#include "DspUtils.h"
#include "BodyData.h"
#include <complex>

namespace sjam
{
// in-place iterative radix-2 FFT (only used when building the filter, not per sample)
inline void fft (std::vector<std::complex<double>>& a, bool inverse)
{
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i)
    {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap (a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1)
    {
        const double ang = 2.0 * 3.14159265358979323846 / (double) len * (inverse ? 1.0 : -1.0);
        const std::complex<double> wl (std::cos (ang), std::sin (ang));
        for (size_t i = 0; i < n; i += len)
        {
            std::complex<double> w (1.0, 0.0);
            for (size_t k = 0; k < len / 2; ++k)
            {
                const auto u = a[i + k], v = a[i + k + len / 2] * w;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
                w *= wl;
            }
        }
    }
    if (inverse) for (auto& x : a) x /= (double) n;
}

class ViolinBody
{
public:
    static constexpr int kTaps = 2048;

    // response (dB) of the body at frequency f: fitted fine structure x detail + broad balance
    static float responseDb (float f, float detail)
    {
        using namespace bodydata;
        auto tableAt = [] (const float* tab, int n, float firstHz, int ppo, float hz)
        {
            if (hz <= 0.0f) return tab[0] * 0.0f;
            const float pos = std::log2 (hz / firstHz) * (float) ppo;
            if (pos <= 0.0f) return tab[0] * clampf (1.0f + pos / (float) ppo, 0.0f, 1.0f);   // fade out below range
            if (pos >= (float) (n - 1)) return tab[n - 1] * clampf (1.0f - (pos - (float) (n - 1)) / (float) ppo, 0.0f, 1.0f);
            const int i = (int) pos;
            const float t = pos - (float) i;
            return tab[i] + (tab[i + 1] - tab[i]) * t;
        };
        const float fine = tableAt (kFineDb, kNumPoints, kFirstHz, kPointsPerOctave, f);
        float broad;
        {
            const float pos = std::log2 (std::max (f, 1.0f) / kBroadFirstHz) * (float) kBroadPointsPerOctave;
            const float p = clampf (pos, 0.0f, (float) (kBroadNumPoints - 1));
            const int i = std::min ((int) p, kBroadNumPoints - 2);
            broad = kBroadDb[i] + (kBroadDb[i + 1] - kBroadDb[i]) * (p - (float) i);
        }
        return fine * detail + broad;
    }

    // detail 2.5: the fit smooths the body's peaks; 2.5x restores the measured vibrato shimmer (2.8 vs 3.2 dB real)
    void prepare (float sampleRate, float detail = 2.5f)
    {
        sr = sampleRate;
        // design on a fine FFT grid, then minimum phase via the real cepstrum
        const size_t N = 16384;
        std::vector<std::complex<double>> spec (N);
        for (size_t k = 0; k <= N / 2; ++k)
        {
            const float f = (float) k * sr / (float) N;
            double db = responseDb (std::max (f, 20.0f), detail);
            if (f > 0.47f * sr) db -= 40.0 * std::min (1.0, (f - 0.47 * sr) / (0.03 * sr));   // keep clear of Nyquist
            spec[k] = std::log (std::pow (10.0, db / 20.0));
            if (k > 0 && k < N / 2) spec[N - k] = spec[k];
        }
        fft (spec, true);                         // real cepstrum
        for (size_t k = 1; k < N / 2; ++k) spec[k] *= 2.0;
        for (size_t k = N / 2 + 1; k < N; ++k) spec[k] = 0.0;
        fft (spec, false);
        for (auto& x : spec) x = std::exp (x);    // minimum-phase spectrum
        fft (spec, true);                         // impulse response

        taps.assign ((size_t) kTaps, 0.0f);
        const int fadeLen = kTaps / 8;
        for (int i = 0; i < kTaps; ++i)
        {
            float w = 1.0f;
            if (i > kTaps - fadeLen) w = 0.5f + 0.5f * std::cos (kPi * (float) (i - (kTaps - fadeLen)) / (float) fadeLen);
            taps[(size_t) i] = (float) spec[(size_t) i].real() * w;
        }
        // reversed copy so the convolution is a straight dot product over the history buffer
        rev.assign (taps.rbegin(), taps.rend());
        for (auto* h : { &histL, &histR }) h->assign ((size_t) (2 * kTaps), 0.0f);
        pos = 0;
    }

    void reset() { std::fill (histL.begin(), histL.end(), 0.0f); std::fill (histR.begin(), histR.end(), 0.0f); pos = 0; }

    inline void process (float& l, float& r)
    {
        // history is stored twice so the last kTaps samples are always contiguous
        histL[(size_t) pos] = histL[(size_t) (pos + kTaps)] = l;
        histR[(size_t) pos] = histR[(size_t) (pos + kTaps)] = r;
        pos = (pos + 1) % kTaps;
        const float* hl = histL.data() + pos;
        const float* hr = histR.data() + pos;
        const float* c = rev.data();
        // 8 independent accumulators per channel so the compiler can use SIMD lanes
        float al[8] = {}, ar[8] = {};
        for (int i = 0; i < kTaps; i += 8)
            for (int k = 0; k < 8; ++k)
            {
                al[k] += hl[i + k] * c[i + k];
                ar[k] += hr[i + k] * c[i + k];
            }
        l = ((al[0] + al[1]) + (al[2] + al[3])) + ((al[4] + al[5]) + (al[6] + al[7]));
        r = ((ar[0] + ar[1]) + (ar[2] + ar[3])) + ((ar[4] + ar[5]) + (ar[6] + ar[7]));
    }

    const std::vector<float>& impulse() const { return taps; }

private:
    float sr = 48000.0f;
    std::vector<float> taps, rev, histL, histR;
    int pos = 0;
};
} // namespace sjam
