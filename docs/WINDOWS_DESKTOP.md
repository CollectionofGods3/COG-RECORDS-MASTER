# Master a song with Apex Master Desktop on Windows

This is a **pre-release local desktop app**. You do not need a DAW, internet connection
or upload service to process a song. It runs the existing mastering engine on your own
computer and writes a new 24-bit WAV; the original mix is not intentionally changed.

## Get the app

After a GitHub Actions build that includes `ApexMasterDesktop` has passed on Windows:

1. Open the repository's **Actions** page and select the successful run and its Windows
   artifact. You need access to the repository. Older artifacts may only contain the
   plugin and will not contain the desktop app.
2. Download and extract the artifact. Find `Apex Master Desktop.exe` and
   `apex-master-cli.exe` in its desktop application folder. Keep **both executables in
   the same folder**; the desktop app needs the CLI as its local mastering engine.
3. Run `Apex Master Desktop.exe`. This is an unsigned pre-release CI build, so Windows may
   warn about an unknown publisher. Verify the build and source with your team and follow
   Windows security guidance; do not disable system-wide protection.

## Master a song

1. Make a backup of your mix and choose **Choose song**. Use a finished mono or stereo
   mix at 44.1 kHz or higher. WAV, AIFF, FLAC and MP3 input are supported if the engine
   can decode the file. MP3s are decoded locally; a damaged or incomplete download may
   still fail. WAV is preferable when available, but is not required. Mastering cannot
   restore audio quality already lost during MP3 encoding.
2. Select a sound preset and loudness reference. **Transparent / Streaming -14 LUFS**
   is a reasonable starting point. Select **CREATE PREVIEW** and keep the app open.
   The app writes a temporary local WAV; it does not yet create a final master.
3. Select **Play** to listen, then **Stop** if needed. Review the summary and checks.
   If playback cannot open the output device, check the system output and press Play
   again. Playback must be started before **Approve and save** becomes available.
4. Optionally enter a star rating and/or written feedback and select **Save feedback**.
   A small built-in rule set can revise the whole mix for phrases such as "more bass",
   "less bright", "louder", and "less compression". It starts a new local preview and
   reports the exact setting changes. It is **not an AI model** and cannot interpret
   arbitrary requests, identify specific instruments, or tune vocals/ad-libs. If any part
   of the request is unclear or unsupported, it saves the feedback but makes no changes;
   rephrase it or change the available controls. The app preserves the old preview if a
   new render fails and warns before manually replacing an unsaved preview.
5. If satisfied, select **Approve and save...** and choose a new WAV filename. If checks
   failed, a further warning asks whether to save anyway. If unapplied feedback is still
   in the text box, a warning reminds you it was not applied. Only after approval and filename selection
   does the app create a final 24-bit WAV and try to save a sibling summary. Neither an
   existing output nor the original is intentionally overwritten.
6. Listen at a safe volume and compare with your original. Check the result with an
   independent meter and check any lossy encodes before distribution. These automatic
   settings cannot guarantee a release-ready result for every mix.

Preview audio is stored in a temporary folder on the local computer. The app removes its
own temporary directory on normal exit, but an app crash or forced shutdown can leave
files behind. Operating system backups or security tools may retain copies. No audio is
uploaded. Choosing another song or closing the app warns before discarding an unsaved
preview. The summary is displayed during preview and saved only after final approval.
A measurement-based summary cannot diagnose a mix; the app does not yet separate or tune
vocals/ad-libs, add third-party plugins, or remix individual tracks.

The safe no-overwrite save needs a filesystem that supports hard links, as on a typical
local NTFS drive. If your external drive or network share does not support them, save
the output to a local supported drive first. If the input is silent, too short, has more
than two channels, or cannot reach the chosen target, the report explains the failure.

## Optional feedback and local preferences

After a preview is created, choose a rating from one to five stars and/or describe your
feedback, then select **Save feedback**. Entries are stored locally in
`%APPDATA%\ApexMaster\feedback.json` on Windows, not sent to a server. Written notes
are interpreted only for the specific whole-mix phrases described above; the app does
not train on or generalize from free text. Avoid including sensitive information; the
file is not encrypted and may be backed up or synced.
Existing ratings from earlier versions remain readable.

With **Use local rating and written preferences for future previews** enabled, the app considers past star
ratings when feedback is saved, when you next choose a song, or when you start the app.
A recommendation changes the controls for the next preview, not the audio already rendered. A pair needs at least two ratings
averaging above three stars. The rule uses a neutral prior and is preference selection,
not AI training. Unrated text and ratings of customized previews do not affect preset recommendations.
You can change the controls,
turn off automatic selection, or select **Clear feedback** to remove local entries.
Clearing does not delete songs or summaries.

The same switch also enables bounded deterministic whole-mix adjustments based on
recognized past written requests for the selected preset and target. The app renders
a baseline first and keeps it if the adjusted preview fails. The report identifies
any applied changes. This does not use AI, train a model, isolate instruments, or
tune vocals. This new integration and its tests have not yet been built or run.

## Optional local AI interpretation (llama.cpp)

Instead of the built-in phrase rules, the desktop app can ask a **local llama.cpp
model** to map your written feedback to the same narrow allow-list of whole-mix
actions (bass, brightness, compression, loudness — up or down). Nothing is
uploaded and nothing the model prints is ever executed as a command, filename or
plugin.

Setup (once):

1. Download a llama.cpp release build for Windows CPU from the llama.cpp GitHub
   releases page and extract it. You need `llama-cli.exe` (any recent build with
   `--json-schema` support).
2. Download a small instruction-tuned GGUF model you trust (for example a
   0.5B–1.5B Q4 quant). Check the model's licence and provenance yourself; the
   project does not bundle or endorse a model.
3. In the app, enable **Use local AI (llama.cpp)**. The first time it asks you to
   choose the `llama-cli` executable and then a `.gguf` file. The choices are
   stored in `%APPDATA%\ApexMaster\local-ai.json`.

Behavior and limits:

- Interpretation runs on a background thread with a 120-second timeout; a hung or
  over-producing process is killed and reported, never treated as success.
- The response must be strict JSON matching a fixed schema; it is validated by
  `Source/desktop/LocalModelPlan.h` and then passed through the same deterministic
  planner as manual phrases, so the same bounded, reported setting changes apply.
  Invalid, unknown, conflicting or vocal-related output is rejected with no audio
  change. The feedback text itself is passed as a single process argument, never
  through a shell.
- A 4 GB RAM machine can run a small quantized model, but interpretation can take
  tens of seconds per request and quality on tiny models is uneven. If the local AI
  fails, the feedback is still saved and the report explains why no change was
  made; turn the toggle off to return to the built-in phrase rules.
- This is inference over your written note only. It does not listen to audio,
  identify instruments or vocals, train, or improve with use. Local AI is desktop
  only; the Android prototype does not include it. This integration and its
  synthetic tests have not yet been built or run.
