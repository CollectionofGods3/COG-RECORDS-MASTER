# Android development plan (not an Android release)

Android is a new target in addition to Windows. The existing desktop executable,
its command-line child process, and hard-link-based export must not be assumed to
work on a phone. There is an unfinished mobile UI and Projucer project, but no
verified Android build or validated Android model runtime. This plan does not promise that vocal separation,
pitch correction or AI will fit or perform well on a particular phone.

## First test device: Huawei Y5 2019

The user identified a Huawei Y5 2019. Huawei's
[South African specification](https://consumer.huawei.com/za/phones/y5-2019/specs/)
lists the AMN-LX2B variant with 2 GB RAM, MediaTek MT6761 and EMUI 9.0 based on
Android 9. Other variants, software updates, free storage and the installed OS
ABI must be checked on the user's phone. Design for Android 9 compatibility unless
actual device information changes the target; a 64-bit CPU does not by itself
prove the installed Android system can run a 64-bit app.

This is a much tighter memory target than the Windows PC. Explore CPU execution,
loading at most one model/stage at a time, short overlapping chunks and disk-backed
intermediates; measure RAM, storage, battery, time and thermal effects on the device.
Use a clear unsupported/low-memory result rather than silently switching to cloud
processing or risking a crash. These are design goals, not tested support.

The current desktop engine uses several full-length buffers. For example, a
three-minute 48 kHz stereo float buffer is 69,120,000 bytes; four such buffers
are 276,480,000 bytes (about 264 MiB), before decoder/encoder, limiter state,
model weights and runtime, operating system or any extra buffers. The renderer now processes its DSP in 1024-frame blocks and releases previous
full-length outputs before allocating the next pass or verification buffer. It
still keeps full-length input and output buffers, and MP3 decoding uses a separate
full-length vector. `Source/engine/MemoryEstimate.h` calculates a conservative
four-buffer planning reference with checked arithmetic, not the exact current
allocation or an upper bound, and it is not wired into a mobile app.

One local Linux experiment using a 45-second 48 kHz stereo WAV and a single Warm
pass measured process peak RSS of 56,024 KiB before vs. 39,024 KiB after the
change; the output SHA-256 was identical. Those numbers are not Android or
long-song measurements. Streaming, decoder memory, allocator behavior and
actual device performance still need work.

## Shared core

`Source/engine/AudioCore.h` contains the audio-buffer render and measurement
functions. The CLI workflow has been extracted to `MasteringEngine.cpp`, a
synchronous in-process API returning per-call logs, errors and a structured report.
Local Linux tests exercise CLI parity, concurrent independent outputs, input
preservation and no-overwrite; those tests do not prove Android compatibility.
The interface still takes CLI-style arguments and local filesystem paths. It now
supports cooperative cancellation and stage callbacks, but not Android URI access
or platform lifecycle handling by itself.

Callers may set a maximum input frame count; WAV-like files are checked using
reader metadata before buffer allocation, and MP3 is checked incrementally on
actual decoded samples. Zero means unlimited. This is an early length guard, NOT
a peak-memory limit. The caller must choose a suitable value using device-specific
measurements, account for sample rate, channels, decoder and other allocations,
and handle failure. A caught C++ allocation failure is reported, but an OS may
terminate a process before an allocation failure can be handled. The experimental
mobile shell uses a temporary frame limit; it is not evidence of phone safety. A
failed or cancelled render must never be presented as an approved preview.

Cancellation is checked during decode, analysis, rendering, writing and verification;
exit code 5 means cancellation before the private-file commit. The publish step
is a commit point: a request arriving after that point does not revoke a file.
A blocked I/O call is not interruptible. Stage callbacks run on the worker thread,
are not percentages and must not throw or access UI directly. The shell discards a
private preview when cancellation arrives too late for the engine but before the
UI accepts it. The tests simulate cancellation at each phase, not Android lifecycle
or slow/broken provider behavior.

The current mastering implementation keeps multiple complete buffers in memory.
Before claiming long-song support on Android, measure peak memory and redesign
buffering/processing where needed. Mobile device RAM, thermal limits, battery,
background suspension and processing time can impose constraints.

## Private mobile session building blocks

`Source/mobile/PrivateImport.h` copies a caller-supplied stream into a unique
app-private temporary directory with a mandatory encoded-file size limit and
best-effort cancellation. `PreviewSession.h` connects this import to the shared
engine and produces verified private previews, requiring a caller-supplied frame
limit. Their unit tests run on Linux against local streams and MP3s, not Android
document providers.

`Source/mobile/Main.cpp` is an unfinished touch-oriented prototype with picker,
background import/render, cooperative cancel, stage messages and playback. It
uses JUCE's `getURLResult`, accepts file/content schemes, and attempts to use the
Android private cache directory. It cancels work and stops playback on suspend,
and joins its worker during destruction; a blocked I/O call can still delay shutdown.
The mobile UI has local optional ratings, written-feedback revision, a switch/reset
for deterministic saved preferences, and an experimental vocal-tune control
(chromatic or a chosen major/minor key). Supported phrases apply bounded
whole-mix changes only; there is no AI inference or model training on the phone.
Preview length is capped at 4,194,304 frames (about 87 seconds at 48 kHz); the
encoded import limit is 64 MiB. These are arbitrary development limits, not
validated safety limits or intended final product limits. These newer changes
have not been compiled or tested on any platform; the Android cache JNI branch
previously passed a compile-only check against desktop JNI headers. None of these
checks build Android code, and layouts, picker, playback, export, vocal treatment
and lifecycle are untested on a device.

## Approved export flow (implemented, provider behavior unvalidated)

Export is enabled in the prototype behind explicit approval:

1. The listener must press Play at least once after a preview is created; the
   save button stays disabled until then. A confirmation dialog warns that the
   destination provider may use the network, that an interrupted save can leave
   an empty or partial document, that failed output checks or unapplied written
   feedback are shown as warnings, and that nothing is overwritten silently.
2. The destination is chosen with JUCE's Android save chooser, which issues
   `ACTION_CREATE_DOCUMENT` (system create-document UI). The app suggests a
   random file name to reduce collisions; it does not control what the provider
   does with an existing name. The chosen URI must be a `content:` URI and must
   differ from the input URI; otherwise the save is rejected with a warning that
   the picker may already have created a document.
3. `Source/mobile/ExportCopy.h` copies the approved private preview to the
   destination and then reopens the destination to verify the byte length and
   every byte against the preview. Write, flush, close, open and read failures
   are treated as failures with a warning that a partial document may need manual
   removal. The app never deletes a destination on failure because provider
   ownership cannot be proven.
4. `Source/mobile/AndroidExport.h` performs the provider I/O with direct JNI on
   the worker thread. This is deliberate: JUCE 8.0.4's generic content-URI
   `OutputStream` returns success from `write()` even when the Java call throws,
   and its `flush()`/`close()` expose no status, so it cannot be used as evidence
   that a provider write succeeded.

Limitations that only a device test can address: whether a given provider honors
create-new semantics, whether a read-back immediately after write reflects durable
storage, provider sync latency, partial-document cleanup, and behavior when the
app is suspended mid-save. Byte-for-byte read-back verifies the bytes at that
instant, not long-term storage or a non-malicious provider.

## Experimental vocal separation and tuning (implemented, unvalidated)

When the vocal-tune control is enabled, `Source/dsp/VocalSeparation.h` extracts a
mono "vocal focus" from the mix (mid channel with a 140 Hz high-pass) and
`Source/dsp/VocalTreatment.h` estimates monophonic pitch on that focus, snaps it
toward the chosen scale within a 60-cent window, and remixes only the difference
back into both channels. A peak guard scales the difference down so the
pre-treatment sample peak is never exceeded, and the distribution checks
(true peak, integrated loudness) are re-measured and re-recorded in the report
after the treated file replaces the preview through a verified temp-file swap.

This is center extraction plus a monophonic tuner, NOT machine-learning source
separation: centered bass, kick and snare leak into the focus, side-panned vocals
are not extracted, and harmony, ad-libs, vibrato and formants are outside the
model. `experiments/spleeter_probe.py` remains research-only. The treatment path
has synthetic unit tests that have not been run yet; real-vocal quality, musical
artifacts of the segment overlap-add and phone CPU/battery cost are untested.

The prototype attempts to accept only appropriate picker URLs, use a genuinely
app-private cache root, run work away from the UI thread, and stop and join its
worker before destroying a session; these properties need Android tests. Generic streams may conceal an I/O error as
EOF, especially if the provider gives no file length; audio validation does not
prove a transfer is complete. The picker can also expose cloud-backed providers,
whose own network behavior is outside the app's control. Normal destruction
cleans the session, but crash recovery and secure deletion are not implemented.
Approved export now exists in code but its provider semantics, interruption
behavior and lifecycle interactions remain unvalidated device requirements;
reliable playback and measurable progress also remain open.

## Local workflow and privacy

- Import music through the platform's system picker. Android can return a content
  URI rather than an ordinary filesystem path; read it using the platform API and,
  where needed, copy it into private temporary storage. Never modify the source.
- Render asynchronously with progress, error handling and cancellation. Use a
  private temporary preview, handle interruptions and clean up owned temporary
  files; communicate that a crash may leave temporary copies behind.
- Provide playback, factual checks and optional local feedback. Only export after
  explicit approval. Use the platform's document/save APIs and a verified
  no-overwrite strategy appropriate for each storage provider; do not silently
  overwrite the input or an existing destination. If that guarantee cannot be
  established, fail safely and explain the limitation.
- Keep audio, feedback and inference on the device. Make any model download/import
  optional and explicit, verify hashes, and show model storage requirements and
  licensing. Account for operating-system backups and any destination the user
  chooses. A file picker doesn't require access to a user's entire media library.
- Do not execute arbitrary third-party plugins or model-suggested commands. Keep
  AI suggestions bounded and reviewable, with a safe no-change fallback.
- Touch-friendly controls, screen rotation, accessibility, headphone/output-device
  changes, loss of audio focus, and Android lifecycle behavior need design and tests.

## Build and tests

JUCE supports Android using the SDK and NDK, but its pinned 8.0.4 CMake API
does not support Android app targets. `ApexMasterAndroid.jucer` is an **unverified**
Projucer Android-exporter project. It specifies Android 9/API 28 minimum and both
32-bit and 64-bit ARM ABIs; the installed OS ABI must still be checked. Its
package ID is provisional. The project requests no internet, broad media or
microphone permissions and sets `allowBackup=false`; the generated manifest and
actual backup behavior must be inspected. The prototype uses Android's cache
directory, which is normally excluded from Auto Backup; this has not been tested.
A document provider itself may still access a network.

To attempt an exploratory build, place JUCE 8.0.4 at `JUCE/`, install a compatible
Projucer, JDK, Android SDK/NDK and Android Studio, open `ApexMasterAndroid.jucer`
in Projucer, configure the SDK paths, save/generate its Android project, then open
`Builds/Android` in Android Studio and build a **debug** APK. Exact toolchain
versions and generated Gradle/manifest behavior have not been verified. Generated
projects are ignored; never commit signing credentials. `APEX_BUILD_MOBILE_PROTOTYPE=ON`
adds a desktop CMake target for compilation checks, not Android packaging.

This environment lacks a JDK, Android SDK/NDK, Projucer and Linux GUI development
headers, so neither project generation nor APK/full GUI compilation was possible.
The new CI configuration has not run. `.github/workflows/android-prototype.yml`
is a proposed manual-only debug build using JUCE 8.0.4, JDK 17, Android API 34,
NDK 26.2.11394342 and CMake 3.22.1 (the versions generated by this JUCE
Projucer); it has not been validated or executed. It also checks the compiled APK's
API level, ARM ABIs, permissions and backup flag. It would upload a short-lived
**prototype** artifact, not a release. A successful build would still not constitute
a release or replace device testing. Release signing, JUCE licensing, app identity,
privacy and Play Store requirements must be addressed separately.

On the target device, test offline mode, MP3/WAV input, preview playback,
approval-only saving, non-overwrite behavior on the selected storage provider,
interruptions, low disk space, long-song memory use, cancellation and local-data
cleanup. Test separation and tuning separately on authorized reference music,
including lead/ad-lib overlap and harmonies. Benchmark any model independently,
loading only the models required for the current stage. Do not label features
complete or release-ready based on synthetic tests or a desktop build.
