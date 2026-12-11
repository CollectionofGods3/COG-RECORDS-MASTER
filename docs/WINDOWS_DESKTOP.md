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
   can decode the file. A WAV mix is preferable to a lossy MP3 when available.
2. The app suggests a new output filename beside the input. Use **Save as...** if you
   prefer another existing folder and a different new filename. The desktop workflow
   never intentionally overwrites an existing output; choose a new name if it exists.
3. Select a sound preset and a loudness reference. **Transparent / Streaming -14 LUFS**
   is a reasonable starting point. The ceiling is -1 dBTP; output is 24-bit WAV.
4. Select **MASTER MY SONG** and keep the app open until it finishes. Processing is
   local and can take several minutes. The report shows where the file was saved and
   the engine's loudness and true-peak checks. If the app reports a failure or the
   checks did not pass, do not treat the output as a completed master.
5. Listen at a safe volume and compare with your original. Check the result with an
   independent meter and check any lossy encodes before distribution. These automatic
   settings cannot guarantee a release-ready result for every mix.

The safe no-overwrite save needs a filesystem that supports hard links, as on a typical
local NTFS drive. If your external drive or network share does not support them, save
the output to a local supported drive first. If the input is silent, too short, has more
than two channels, or cannot reach the chosen target, the report explains the failure.
