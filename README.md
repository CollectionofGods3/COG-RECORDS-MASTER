# Apex Master

A mastering plugin (VST3 / AU / Standalone) plus a command-line tool that share one DSP engine.
It takes a finished stereo mix and turns it into a release-ready master that lands on a
streaming loudness target without clipping when the stores encode it.

```
in ─► Input Trim ─► Subsonic HPF (LR4) ─► Tone EQ ─► Glue Comp ─► Analog Color (4x OS)
   ─► DC block ─► Stereo (M/S width + mono bass) ─► Limiter Drive ─► True-Peak Limiter ─► out
                                                              └─► BS.1770 / R128 meter
```

| Stage | What it does |
|---|---|
| Subsonic HPF | 24 dB/oct Linkwitz-Riley. Removes rumble that wastes limiter headroom. |
| Tone EQ | Low shelf, mid bell and "Air" high shelf (RBJ biquads, double-precision state). |
| Glue Comp | Stereo-linked, soft 6 dB knee. The sidechain is high-passed at 90 Hz so the kick doesn't pump the mix. Parallel mix. |
| Analog Color | Asymmetric tanh saturation (even + odd harmonics) at 4x oversampling. When it's off the stage is bit-transparent; switching it on crossfades over 20 ms. |
| Stereo | M/S width and mono-below-X Hz (bass stays centred so it translates to club systems and vinyl). |
| True-Peak Limiter | 1.5 ms look-ahead, linked. The gain computer is a sliding-minimum hold plus a matched box filter, so it can't overshoot and attacks smoothly. Peaks are detected with 8x × 32-tap interpolation, which is stricter than the 4x in BS.1770. |
| Meter | Momentary, short-term and integrated LUFS (gated), LRA (EBU 3342), max true peak, and how far you are from the target. |

## Delivery targets (Target menu / `--target`)

| Platform | Integrated | Ceiling |
|---|---|---|
| Spotify / YouTube / Tidal / Amazon | −14 LUFS | −1 dBTP |
| Apple Music | −16 LUFS | −1 dBTP |
| SoundCloud / competitive | −11 LUFS | −1 dBTP |
| Club / DJ | −9 LUFS | −1 dBTP |
| Broadcast (EBU R128) | −23 LUFS | −1 dBTP |

Deliver to your distributor (DistroKid, TuneCore, CD Baby and so on) as **24-bit WAV at
44.1 kHz or 48 kHz**, the same rate you mixed at. Only use 16-bit when a store insists. The
CLI adds TPDF dither automatically when you choose 16-bit.

## Command-line tool: master a whole song in one command

```bash
apex-master-cli mix.wav master.wav --preset "Punch" --target -14
```

It runs repeated passes, adjusting the limiter drive until the integrated loudness is within
0.1 LU of the target. Then it re-reads the written file and prints a pass/fail
distribution check. Options:
`--preset`, `--list-presets`, `--target`, `--ceiling`, `--bits 16|24|32`, `--set param=value`,
`--analyze`, `--no-autogain`.

Presets: Transparent, Warm Analog, Bright & Open, Punch (Hip-Hop/Afrobeats), Vocal Forward, Loud & Dense.

## Build

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release -j
```
On Linux, install these first: `pkg-config libasound2-dev libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxext-dev libxrender-dev libxcomposite-dev libfreetype-dev libfontconfig1-dev libgl1-mesa-dev`.
JUCE 8.0.4 is fetched automatically. Push to GitHub and `.github/workflows/build.yml` builds
the macOS (VST3 + AU, universal), Windows (VST3) and Linux binaries.

## Verification (`tests/verify.py`)

An independent reference checks the engine: pyloudnorm for BS.1770 loudness and scipy for 8x
true peak.

| Case | Measured | True peak |
|---|---|---|
| Transparent → −14 | −13.95 LUFS | −1.39 dBTP |
| Punch → −14 | −13.95 LUFS | −2.35 dBTP |
| Warm → −16 | −15.95 LUFS | −4.68 dBTP |
| Loud → −9 (16-bit) | −8.90 LUFS | −0.99 dBTP |
| Bright → −11 | −10.90 LUFS | −1.01 dBTP |
| Null test (neutral settings) | residual −147 dB | – |

## License note
JUCE is dual-licensed: AGPLv3, or a commercial licence (free tier up to $50k revenue). Get the
right licence before you sell the plugin.
