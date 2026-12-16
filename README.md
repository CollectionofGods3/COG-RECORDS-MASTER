# Apex Master

A local song-mastering desktop app, mastering plugin (VST3 / AU / Standalone), and
command-line tool sharing one DSP engine, owned by Collection Of Gods PTY Ltd for COG Records, its record label.
It processes a finished mono or stereo mix with EQ, compression, stereo processing and a
true-peak-aware limiter. Loudness and peak readings are estimates; check the final file and
any lossy encodes independently before distribution.

```
in ─► Input Trim ─► Subsonic HPF (LR4) ─► Tone EQ ─► Glue Comp ─► Analog Color (4x OS)
   ─► DC block ─► Stereo (M/S width + mono bass) ─► Limiter Drive ─► True-Peak Limiter ─► out
                                                              └─► loudness / peak meter
```

| Stage | What it does |
|---|---|
| Subsonic HPF | 24 dB/oct Linkwitz-Riley; reduces rumble. |
| Tone EQ | Low shelf, mid bell and air high shelf (RBJ biquads, double-precision state). |
| Glue Comp | Stereo-linked, soft 6 dB knee; 90 Hz sidechain high-pass and parallel mix. |
| Analog Color | Asymmetric tanh saturation at 4x oversampling. When off, the stage uses an integer-delayed dry path; switching on crossfades over 20 ms. |
| Stereo | M/S width and mono-below-X Hz. |
| Limiter | Linked 1.5 ms look-ahead, with an 8x interpolated input peak estimate and a sample-level safety clip. Changes in gain and clipping can create new inter-sample peaks; measure the output. |
| Meter | Momentary, short-term and gated integrated loudness, estimated LRA and maximum true peak. The loudness calculations are based on BS.1770 / EBU R128, but full standards compliance has not been established. |

## Suggested delivery references

The plugin's **Target** menu changes the displayed loudness reference; it does **not**
automatically change the drive or ceiling. The suggested drive change is approximate,
especially when limiting. The CLI `--target` takes a numeric LUFS value instead.
These are starting points, not guaranteed platform requirements; check current distributor
guidelines and your own encoded files.

| Reference | Integrated | Suggested ceiling |
|---|---|---|
| Streaming | −14 LUFS | −1 dBTP |
| Apple Music | −16 LUFS | −1 dBTP |
| Competitive | −11 LUFS | −1 dBTP |
| Club / DJ | −9 LUFS | −1 dBTP |
| Broadcast EBU R128 | −23 LUFS | −1 dBTP |

A −1 dBTP ceiling reduces headroom risk but does not guarantee a lossy encode will not
clip. Deliver the bit depth and sample rate requested by your distributor; 24-bit WAV at
44.1 or 48 kHz is a common choice. The CLI adds TPDF dither for 16-bit output.

## Desktop song mastering

The **Apex Master Desktop** app lets you choose a finished mono or stereo song and make a
local preview using the CLI engine. Play the preview before explicitly approving and
saving a 24-bit WAV. Temporary preview audio is written locally and normally removed on
exit; no audio is uploaded. A summary appears before approval and is saved alongside the
approved file. Optional local star ratings guide future preset/target selection. Written
feedback can trigger limited, explicitly described rule-based whole-mix revisions; it
is not general natural-language understanding or learning from free text. Optionally,
a local llama.cpp model can interpret written feedback into the same narrow allow-list
of whole-mix actions; the output is strictly validated and never executed, and nothing
is uploaded (see the [Windows desktop guide](docs/WINDOWS_DESKTOP.md)). The desktop app
does not do stem mixing, vocal tuning, plugin hosting or AI audio training. A DAW is not
required. See the [Windows desktop guide](docs/WINDOWS_DESKTOP.md) for details and
limitations. The app is pre-release; listen and independently check every result.

## Command-line tool

```bash
apex-master-cli mix.wav master.wav --preset "Punch" --target -14
apex-master-cli mix.wav --analyze
apex-master-cli --list-presets
```

The CLI attempts up to eight passes, adjusting limiter drive between −24 and +30 dB. It
stops early when within 0.1 LU, but limiting, short or quiet input, and drive bounds can
prevent convergence. It re-reads the encoded file and checks its estimated true peak and
loudness. The distribution check accepts loudness within 0.5 LU and a peak up to 0.05 dB
above the requested ceiling; for stricter delivery, set additional headroom. A failed
check returns a nonzero exit code, but the successfully written output is retained for
inspection. `--no-autogain` runs one pass and skips the loudness target check.

Options: `--preset name|number`, `--target LUFS` (−70 to 0), `--ceiling dBTP` (−20 to 0),
`--bits 16|24|32`, `--set param=value` (repeatable), `--analyze`, `--no-autogain`,
`--no-overwrite`.
For example, `--set midQ=0.8 --set limDrive=3`. The parameter IDs and ranges are in
`Source/PluginProcessor.cpp`; CLI `limDrive` additionally permits −24 to +30 dB, and
`limCeiling` permits −20 to 0 dB. Explicit `--ceiling` takes precedence over
`--set limCeiling=...`.

Input must be non-empty mono or stereo audio; mastering requires at least 44.1 kHz
(analysis supports 8–384 kHz). Surround input is rejected rather than silently discarded.
Output is WAV (16/24-bit PCM or 32-bit float) or FLAC (16/24-bit). 32-bit FLAC is not
supported. The CLI currently holds entire audio files in memory. It rejects the input
path or an output symlink as the destination, writes to a temporary file alongside the
destination, and replaces any existing destination only after writing and re-reading it.
Back up important masters before overwriting them. With `--no-overwrite` (used by the
desktop app), the CLI atomically creates a new output without replacing an existing path;
this requires a filesystem that supports hard links. On unsupported filesystems, save to
a supported local drive instead.

Exit codes: `0` success, `1` input/output error, `2` invalid arguments, `3` true-peak
check failed, `4` loudness target could not be met or measured. `--analyze` only measures
the input and does not enforce distribution checks.

Presets: Transparent, Warm Analog, Bright & Open, Punch (Hip-Hop/Afrobeats), Vocal Forward, Loud & Dense.

## Build and test

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release -j
python3 -m pip install -r tests/requirements.txt
ctest --test-dir build -C Release --output-on-failure
```

JUCE 8.0.4 is fetched automatically, or a local `JUCE/` checkout is used. On Linux,
install `pkg-config libasound2-dev libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev
libxext-dev libxrender-dev libxcomposite-dev libfreetype-dev libfontconfig1-dev
libgl1-mesa-dev`. The processor test requires a display; on headless Linux install `xvfb`
and `xauth` and run `xvfb-run -a ctest --test-dir build -C Release --output-on-failure`.
Set `-DBUILD_TESTING=OFF` at configure time to build without the test targets or Python.

Tests include allocation and block-size checks for the DSP, plugin processor state/layout
and automation smoke tests, a desktop-to-engine job test, CLI safety and format regressions,
vocal separation/treatment synthetic tests, local-AI response validation tests, mobile
export copy/verification tests, and independent loudness
and peak comparisons using pyloudnorm and scipy. CI runs all tests on Linux and the C++
tests on macOS and Windows. These tests are not a substitute for standards certification,
real-host testing, or checking lossy encodes.

## Testing in a DAW

See [the DAW testing guide](docs/DAW_TESTING.md) for installing the CI artifacts, safe
listening precautions and a repeatable plugin test checklist. CI processor tests do not
replace testing the actual plugin in a host.

## Licensing

The project source is proprietary to Collection Of Gods PTY Ltd; see [LICENSE](LICENSE).
COG Records is its record label. This notice does not license third-party components.
JUCE is separately licensed under AGPLv3 or commercial terms. Before distributing a
proprietary build, obtain an appropriate JUCE commercial license and review all
third-party obligations and the exact legal owner name with qualified counsel. See
[JUCE licensing notes](docs/JUCE_LICENSING.md) for current tiers and official references.

### Android (experimental)

A touch-oriented prototype and an unverified Projucer Android project are in
development; there is no tested Android build or APK yet. The prototype now has
approval-gated export through the system document picker with byte-for-byte
read-back verification (provider behavior still needs device validation), plus an
experimental vocal tune control that extracts a stereo center "vocal focus" and
snaps it toward a chosen key — center extraction, not ML source separation, and
not validated on real vocals. The current preview limits are not validated on the
Huawei Y5 2019. See [the development plan](docs/ANDROID_DEVELOPMENT.md).
