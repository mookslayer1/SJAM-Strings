# SJAM Strings

A string-section instrument for MainStage/Logic (AU) and VST3 hosts by **SJAM Audio**:
**fast attack, long sustain, smooth when played softly, and more bite the harder you play.**

Download: **[latest installer](https://github.com/mookslayer1/SJAM-Strings/releases/latest)**. Open the `.dmg` and
double-click `Install SJAM Strings.pkg`. It installs the AU, the VST3 and the samples in one go.

## Two engines + Test Mode
| | Engine | How it works |
|---|---|---|
| **A** | Modelled | Bowed-string digital waveguides (friction bow model), 4 detuned players per note, delayed vibrato, closed-loop tuning, violin-family body resonances. No samples. |
| **B** | Sampled | VSCO 2 CE violin/viola/cello section sustains (CC0), auto-looped, layered across the keyboard like a real section. |

**Test Mode** shows an A/B switch. Both engines always receive notes, so you can flip mid-chord. The switch crossfades
over 40 ms and the two engines are level-matched. The `Engine (A/B)` parameter can be mapped to a MainStage button.

## How "smooth soft / bitey hard" is done
- **Velocity → tone filter**: soft notes sit around 1.7 kHz; hard notes open up by ~2 octaves, plus a short "bow catch" flash on the attack.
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
