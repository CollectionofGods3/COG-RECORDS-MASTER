# Research: local feedback, vocal separation/tuning, and plugins

This is an investigation. Two narrow pieces of it are now implemented in code
(neither has been built or run yet): the desktop can optionally launch a
user-supplied local `llama-cli` to map written feedback onto the existing
allow-listed whole-mix actions (`Source/desktop/LocalAiRunner.h`, strictly
validated, never executed, no bundled model), and the Android prototype has an
experimental DSP vocal treatment (`Source/dsp/VocalSeparation.h`,
`Source/dsp/VocalTreatment.h` — stereo center extraction plus monophonic pitch
snap, not ML separation). No AI model, ML separator or third-party plugin has
been installed or integrated, and neither new path has been validated on real
audio or devices. Audio and feedback currently stay local. Review terms and
hardware requirements before choosing or distributing any dependency; this
document is not legal advice.

## Feedback understanding

[llama.cpp](https://github.com/ggml-org/llama.cpp) is an MIT-licensed local inference
engine and a candidate for parsing feedback into a restricted, typed list of mastering
adjustments. A language-model runtime alone is not a trained model: each model/weights
file requires separate licence, provenance, size, and hardware review. Qwen2.5-0.5B-Instruct GGUF Q4_0 is a candidate (about 429 MB on disk;
its [model card](https://huggingface.co/Qwen/Qwen2.5-0.5B-Instruct-GGUF) lists
Apache-2.0). No model has been integrated or tested. Runtime memory is larger than
file size. The official model SHA-256 for that file is
`7671c0c304e6ce5a7fc577bcb12aba01e2c155cc2efd29b2213c95b18edaf6ed` at upstream
revision `9217f5db79a29953eb74d5343926648285ec7e67`. A matching GitHub release
mirror was identified, but its binary asset could not be fetched in this sandbox
because the redirected asset host is unavailable, so this exact candidate remains
untested. A practical alternative is to obtain the file on another computer from the
official model publisher, then import and verify it locally; no audio or feedback needs
to be uploaded. Alternatively a build environment with access to the publisher could
acquire and verify it before packaging, subject to licence review. Downloads should require informed permission, pin hashes and
allow offline operation. The model should never execute commands or choose arbitrary
plugins; validate output against small bounded DSP changes, report uncertainty and ask
clarifying questions. `Source/desktop/LocalModelPlan.h` is the strict JSON validation
boundary; `Source/desktop/LocalAiRunner.h` now wires it to an optional
user-configured llama.cpp subprocess in the desktop UI (argument-array launch,
timeout, allow-list only). It still does not bundle or download a model, does not
listen to audio, and has only synthetic fake-process tests that have not been run. Listen to every revision; avoid claiming the model heard issues it
only inferred from text. Persistent, editable, resettable preferences are not model
training; any true training would need a separate design and consent.

A different, security-fine-tuned Qwen-based GGUF was obtainable via five PyPI model
shards and verified against its publisher's SHA-256. It ran with llama.cpp CPU locally,
but it is **not the official candidate above**, was not suitable for mixing:
`experiments/local_ai_probe.py` passed only 2 of 10 small constrained-output tests.
It marked every request unsupported, including simple "more bass", and produced
inappropriate actions even while marking some requests unsupported. The validation boundary correctly rejects such output, but a
JSON grammar alone cannot establish semantic correctness. Do not integrate this model.
A broader, versioned test set must check paraphrases, negations, conflicting requests,
instruments, vocals, unsupported asks, prompt injection, and actual report settings;
wrong audible changes need explicit confirmation and a safe unchanged fallback.

## Vocals and ad-libs from a finished mix

A safe prototype needs input decoding, locally run source separation into vocal and
accompaniment stems, confidence-aware pitch detection, a user-confirmable key/scale,
pitch shifting with latency and formant control, remixing, and fresh output checks.
Most separators produce a combined vocal stem: lead and ad-libs may overlap and cannot
necessarily be isolated or tuned independently. False detections, harmonies, intentional
pitch bends, bleed, separation artifacts and unknown key can make correction worse;
provide bypass and audition controls and report when confidence is low. Compare against
reference audio with consent and perform listening tests on varied musical styles.

Experimental groundwork in `Source/dsp/PitchAnalysis.h` estimates monophonic pitch and
suggests a note in an explicitly supplied scale. A synthetic test connects this estimate
to a vendored MIT Signalsmith Stretch pitch shifter: a 30-cent-sharp test tone was
estimated at 447.88 Hz, planned at -30.7 cents and measured at 440.64 Hz afterward.
This tests one *stationary synthetic tone*, not voice, and is not wired into the app.
Note tracking, changing pitch smoothly, separating/handling harmonies, formant and
stereo integrity, artifact review, real songs, and latency remain untested.

The [Spleeter authors' paper](https://joss.theoj.org/papers/10.21105/joss.02154.pdf)
states that their code **and pretrained models** are MIT, trained on Deezer internal
datasets (not MUSDB18). Their paper cannot grant rights to the user's recordings.
An independent ONNX export of the 4-stem model was obtained from the
[SAVANT model repository](https://github.com/anatocismusglobal/savant-models) commit
`be9b3bd38cad2c2ad6c03720cab4732f2ebad7fd`; its 78,662,679-byte ONNX file has SHA-256
`3c81ecc707d7367e6fa39c807bded2acd8d16e87632a8bba57ca6efc7e5c12ab`.
The repository says it is a format conversion of the Deezer checkpoint and labels it
MIT. Independently verify conversion provenance, licensing/required notices and model
parity before distribution. The model was downloaded only to temporary development
storage, not bundled or installed in the app. It is not the vocal-specific two-stem
model; quality and behavior may differ.

`experiments/spleeter_probe.py` performs a **research-only** CPU ONNX and STFT experiment
using that exact hash, synthetic tones and silence. It uses short overlapped frames and
a ratio mask; this is not verified against upstream 512-frame inference. A two-second
synthetic probe ran in 0.25 seconds here (not on the user's computer), produced finite
output, silence remained silent, and vocals + residual reconstructed the input within
`1.5e-8`. Reconstruction is algebraic and does **not** establish that vocals were
correctly isolated, that the model conversion is correct, or that seam quality is good.
It is not included in the app. It needs listening tests on legally authorized multitrack
references, objective separation measurements, crossfades, sample-rate conversion,
streamed disk-backed processing, RAM measurements and Windows testing.

For an initial real-voice probe, `experiments/vocal_fixture_probe.py` also combined
single sung-note WAVs from the MIT-licensed
[vocobox human-voice-dataset](https://github.com/vocobox/human-voice-dataset) with
artificial tones (not a real instrumental). Fixtures `A3-4.wav` and `A4-3.wav`
were used only in temporary development storage. On this sandbox, input versus
reference SI-SDR was -4.12 dB and 2.65 dB respectively; estimated vocal versus
reference was -3.31 dB and 16.08 dB. These two cases show strongly differing
results and **do not establish suitability or listening quality**. The residual was
constructed by subtraction, so accurate reconstruction is not proof of separation.
Data from one singer is not evidence for real arrangements, harmonies or ad-libs.

[SCNet](https://github.com/starrytong/SCNet/issues/35) is another candidate: its author
states the released weights are MIT and permits redistribution in an MIT tool with
attribution. Follow-up questions about commercial use and training-data rights remain
unanswered in that discussion; confirm the exact checkpoint and seek legal advice before
shipping. Separating lead from overlapping ad-libs remains unsolved.

[Open-Unmix](https://github.com/sigsep/open-unmix-pytorch) is one candidate for local
four-stem separation, but its default umxl weights are explicitly non-commercial; check
other variants' weights, training data and distribution rights separately. A Demucs
contributor stated its [pretrained weights were for scientific purposes and not covered
by the code's MIT license](https://github.com/facebookresearch/demucs/issues/327); do not
bundle or auto-download those weights for this product without appropriate rights.
[Signalsmith Stretch](https://github.com/Signalsmith-Audio/signalsmith-stretch) is an
MIT pitch/time library, not by itself a vocal separator or automatic pitch corrector.
Its headers are vendored for the synthetic test only; no desktop integration exists.

## Plugins and marketplaces

The app is a plugin itself but **does not currently host other plugins**. A future host
would need safe discovery, explicit user approval, crash isolation, state restoration,
latency handling, channel/layout negotiation, offline processing, licensing and tests.
No source can establish a universal "best" plugin for every song. Avoid automated
untrusted downloads or installers and respect vendor-specific activation and terms.
[Plugin Boutique](https://help.pluginboutique.com/hc/en-us/articles/6233252289428-How-can-I-download-the-trial-version-of-a-plugin)
says even trials require a registered account. Steinberg's newer
[VST 3 licensing FAQ](https://steinbergmedia.github.io/vst3_dev_portal/pages/FAQ/Licensing.html)
describes the SDK's MIT terms, but SDK permission does not license individual plugins
or waive JUCE's separate terms. Exact SDK version and all other dependencies must be
checked before shipping.

## Low-memory Windows target

The reported test PC has 4 GB installed RAM (3.66 GB usable), an i3-4130T CPU,
Intel HD 4400 integrated graphics, and Windows 10 22H2. Assume CPU inference and
budget for Windows, the mastering buffers and other applications; do not assume
that the displayed graphics memory is available as additional independent RAM.
Avoid loading the language model and separation model simultaneously. Explore a
small quantized model with a hard context/memory budget and validate its reliability
on the actual PC; file size alone is not total runtime memory. Limit audio model
working memory through overlapped chunks and stream intermediate audio to temporary
storage, with cancellation, cleanup, resource checks and clear slow-processing status.
These are design goals, not measured compatibility or performance guarantees.
[Open-Unmix's FAQ](https://github.com/sigsep/open-unmix-pytorch/blob/master/docs/faq.md)
recommends short (~30-second) excerpts on machines below 8 GB; a production chunked
implementation still needs audible seam, peak-memory, quality and licensing tests.
The existing mastering engine also holds full audio buffers in memory and must be
profiled or redesigned for long songs on this machine. No model has been approved for distribution or integrated into the product. The
experimental model tests above were run in a Linux development sandbox, not on the
user's Windows machine.

## Proposed desktop integration and Windows acceptance

1. Select a model with confirmed provenance, verify its pinned hash, and make any
   download or import explicit and optional. Load a CPU-only model at a time. Never
   upload music or feedback. Keep the deterministic mastering path available if models
   are absent or the machine cannot run them.
2. Process a copy of the chosen mix through a separator in short, overlapping chunks
   and write temporary vocal and backing streams; resample safely and align latency.
   The original file remains read-only. Expose a vocal-processing bypass and make
   clear that lead and ad-libs may be combined and harmonies may confuse detection.
3. Ask the user for key/scale or require confirmation; analyze short monophonic segments
   with conservative confidence and correction limits. Smooth transitions, bypass
   uncertainty, preserve timing, and compare before/after on real authorized audio.
   Recombine, then run the usual mastering and fresh loudness/peak checks. The preview
   is still temporary and the final WAV is written only after approval without overwrite.
4. Run optional text inference on a worker, then validate its restricted typed output,
   show the planned changes, ask for confirmation on ambiguity, and rerender the
   preview from the original or approved processing chain. The model never picks a
   plugin or executes code. Stored feedback preferences remain opt-in and resettable.
5. On the actual Windows 10 machine, measure per-stage working set/peak commit, disk
   and processing time for short and full songs, test cancellation, missing models,
   playback, silence, MP3 decode, correct cleanup and no-overwrite on supported drives,
   and listen to separated and tuned examples. No sandbox benchmark substitutes for
   this. If memory is insufficient, reduce chunk size or run stages sequentially;
   if quality is unsafe, bypass and explain rather than force a correction.

## Android target

Android is now an additional requested target, not a replacement for Windows.
See [Android development plan](ANDROID_DEVELOPMENT.md). Shared audio-buffer
rendering and metering were extracted into `Source/engine/AudioCore.h`; decoding,
file management, target iteration, reporting and a UI remain desktop/CLI-specific.
The Android prototype now includes an experimental vocal treatment stage
(center-extraction separation plus monophonic scale snap with a peak guard and
re-measured checks) but no on-device AI inference; it has not been compiled for
Android or heard on real vocals.

The first Android test device is a Huawei Y5 2019. Huawei lists 2 GB RAM and
Android 9/EMUI 9 for one South African variant; exact installed OS, ABI and free
storage need confirmation. This is a stricter resource target than the Windows
PC. The app and models have not been measured or tested on that device.

### Additional vocal-correction candidate (not integrated)

[MobileAutoTune](https://github.com/qmy1990/MobileAutoTune), inspected at commit
`d83715531a39ac1d22ebf9b72b719b6505f72792`, describes a C++ offline pitch
correction pipeline with an MIT-licensed project and separately licensed
third-party dependencies (including Signalsmith and RNNoise). Its offline WAV
interface is documented as 48 kHz mono/stereo input, downmixed to mono, with
bounded-memory processing. The repository describes a test on a much newer
Snapdragon 8 Gen 2 device, not the Y5 2019. Its own documentation says the
algorithm is for a single voice and does not separate accompaniment or infer the
song's melody. It is not a solution for overlapping lead and ad-libs in a final
mix. No code, model or package has been integrated, and its quality, safety,
third-party notices and suitability for commercial distribution would need
independent review and authorized real-vocal listening tests before any use.
