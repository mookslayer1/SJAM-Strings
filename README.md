# SJAM Strings

A string-section instrument for MainStage/Logic (AU) and VST3 hosts by **SJAM Audio**:
**fast attack, long sustain, smooth when played softly, and more bite the harder you play.**

Download: **[latest installer](https://github.com/mookslayer1/SJAM-Strings/releases/latest)**. Open the `.dmg` and
double-click `Install SJAM Strings.pkg`. It installs the AU, the VST3 and the samples in one go.

## Two engines + Test Mode
| | Engine | How it works |
|---|---|---|
| **A** | Modelled | A violin built from physics: bowed-string waveguide (friction bow, rosin grain), finger-rocking vibrato, closed-loop tuning, and a **violin body fitted from real recordings**. Solo by default; 2-4 players for a section. No samples. |
| **B** | Sampled | VSCO 2 CE violin/viola/cello section sustains (CC0), auto-looped with level riding, layered across the keyboard like a real section. |
| **A+B** | Layered | Both together, level-matched. |

**Test Mode** shows the A / B / A+B switch. Both engines always receive notes, so you can switch mid-chord. The switch
crossfades over 40 ms and all three are level-matched. The `Engine (A/B)` parameter can be mapped to a MainStage button.

## Playing it
- **Velocity**: how hard the bow lands (initial bite).
- **Aftertouch** (channel or poly): bow pressure and speed. Press in fast for a quick, biting attack; ease in for a swell; keep shaping the tone while the note sustains.
- **Mod wheel**: vibrato depth (down = straight tone, up = intense). Until you touch it, the Vibrato knob sets the depth.

## Measured against a real violin
The modelled engine is calibrated against the VSCO 2 CE solo violin recordings (CC0, 20 notes p and f):

| | Real violin | v1.0 | v1.1 |
|---|---|---|---|
| Vibrato depth / rate | ~6-29 cents, 4.5-6 Hz | 5 cents | ~23 cents, 4.9-5.8 Hz with natural drift |
| Vibrato "shimmer" (harmonic level wobble) | 3.2 dB | 0-0.5 dB | 2.8 dB |
| Harmonic-to-noise ratio | 28 dB | 44 dB (too clean) | 26 dB |
| Long-term spectral balance | reference | fundamental-heavy | matched (flat residual) |

How the body was made: vibrato sweeps each harmonic of a real violin across the body's resonances, so 30 notes x 40
harmonics give ~770,000 measurements of the body's response. `tools/bodyfit.py` solves for the response that explains
them all (96 points/octave); the plug-in builds a 2048-tap minimum-phase filter from it at the host's sample rate.

## How "smooth soft / bitey hard" is done
- **Velocity / aftertouch → tone filter**: soft notes are dark; hard notes open up by over 2 octaves, plus a short "bow catch" flash on the attack.
- **Velocity → bow pressure + contact point** (modelled engine): more pressure and closer to the bridge as you dig in, within the stable Helmholtz region.
- **Velocity → sample start** (sampled engine): soft notes start *after* the recorded bow has settled, skipping the scratch and the slow swell. Hard notes keep up to ~25 ms of the real bow catch.
- **Soft/loud recording crossfade** by velocity.
- **Smooth**: a dynamic EQ dips 3.6 kHz harder when bow noise gets harsh, plus a gentle top shelf.

## Tests
- `Tests/OfflineTests.cpp` is plain C++ (no JUCE). It checks attack time per velocity, brightness rising with velocity, soft notes carrying less scratch, sustain/looping, click-free loops and A/B switching, and CPU use.
- `Tests/SampleCheck.cpp` loads the real VSCO samples with the plug-in's own loader on CI, checks attack/loop/velocity across the range and renders a demo.

```
c++ -O2 -std=c++17 -I Source Tests/OfflineTests.cpp -o sjam_tests && ./sjam_tests .
```

## Build
```
cmake -B build -DCMAKE_BUILD_TYPE=Release   # downloads JUCE 8.0.4 automatically
cmake --build build --config Release
```
CI (GitHub Actions, macOS) builds a universal AU + VST3, fetches the samples, validates the AU with `auval`, packages
the `.pkg`/`.dmg` and publishes it as a GitHub Release.

## Credits
String samples: [VSCO 2 Community Edition](https://github.com/sgossner/VSCO-2-CE) by Versilian Studios, CC0.
