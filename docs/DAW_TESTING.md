# Testing Apex Master in a DAW

This is a pre-release test procedure, not a distribution certification. Work on a copy of
a project and a copy of the audio. Start with your monitors or headphones at a low level;
insert an output safety limiter **after** Apex Master, avoid live monitoring, and stop
playback immediately if you hear excessive noise or level. Do not test on irreplaceable
sessions or send the output to performers' headphones.

## Get and install the plugin

1. Open the repository's GitHub **Actions** page, choose a run on the branch and download
   the artifact for your operating system. You must have repository access. Artifacts are
   temporary CI builds, not signed installers; note the run/commit tested. Choose a
   successful build for your platform. Linux is not yet verified if its job failed.
2. Extract the archive and locate **Apex Master.vst3** (a bundle: keep the entire file or
   directory intact). On macOS, you can instead use **Apex Master.component** for AU if
   your DAW supports it. Do not copy individual files out of a bundle.
3. With your DAW closed, install the appropriate bundle in a standard plugin folder:
   - Windows VST3: `C:\Program Files\Common Files\VST3\` (may require administrator access).
   - macOS VST3: `~/Library/Audio/Plug-Ins/VST3/`; AU: `~/Library/Audio/Plug-Ins/Components/`.
   - Linux VST3, once a Linux build passes: `~/.vst3/`.
4. Open the DAW, scan or rescan plugins in its settings, and look for **Apex Master**
   under audio effects. The current binary's vendor may appear as **Apex Audio**; the
   plugin identifiers have not been changed as part of the ownership notice.

Use builds only from a source you trust. macOS or Windows may warn that the CI build is
unsigned or unnotarized; follow your operating system's guidance for verifying a trusted
build rather than disabling system-wide protections. Not every DAW supports every format:
Logic Pro uses AU, while many other DAWs support VST3. If the plugin fails to scan, note
the DAW/version, OS, format, architecture and exact warning. Remove the test bundle to
uninstall it; do not delete unrelated plugins.

## Repeatable test

Record the DAW and version, OS and version, plugin format and CI commit, audio interface,
sample rate, buffer size, and any error message or screenshot with each result.

1. Create a new project with a short stereo mix at moderate level. Start with 48 kHz and a
   512-sample buffer. Insert Apex Master as an **audio effect** on the mix or a bus, with
   the safety limiter after it. Confirm the editor opens and meters respond during playback.
2. Start with the Transparent preset and limiter drive at 0 dB. Check that both channels
   play without unexpected noise or a large jump in level. Test bypass and resume; because
   the signal chain includes filters and a limiter, do not expect a bit-exact null.
3. Change each control gently, try a few presets, and observe that playback remains stable.
   Test the meter reset and target menu: the target is a reference, not automatic gain.
4. Save the project, close and reopen the DAW, and verify settings and sound are restored.
   Test automation of at least one control and confirm it follows the saved automation.
5. Test a mono track if your DAW supports mono effects, and repeat at 44.1 and 48 kHz.
   Try smaller and larger buffers (for example 128 and 512 samples); listen for clicks,
   dropouts and excessive CPU use. Stop immediately if anything sounds unsafe.
6. Render a short file and inspect it in a separate meter. Check duration and alignment
   against the source with host delay compensation enabled, and measure output true peak
   and loudness independently. Filters and limiting make an exact waveform match
   inappropriate. Test lossy encodes separately if relevant.
7. Test opening and closing the editor repeatedly and removing the plugin. Record crashes,
   missing audio, corrupted settings, peak overshoots or DAW warnings with reproduction steps.

A passing test in one DAW is not evidence that every DAW or platform is compatible. If a
problem occurs, save a minimal reproduction project and note whether it also occurs with a
fresh project and the Transparent preset.
