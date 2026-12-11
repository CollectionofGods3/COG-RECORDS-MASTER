# MP3 regression fixtures

These are synthetic two-second sine waves generated for this project, not songs.
The stereo files have 440 Hz left and 660 Hz right at 44.1 kHz; the mono file is
440 Hz at 48 kHz. The source amplitude was 4500/32768. They were encoded with
FFmpeg/libmp3lame as follows:

- `stereo-cbr-no-xing.mp3`: 128 kbps CBR, `-write_xing 0` (no duration tag).
- `stereo-vbr-no-xing.mp3`: `-q:a 2 -write_xing 0`; the old decoder truncated this to 0.6 seconds.
- `stereo-vbr.mp3`: `-q:a 2`, with a title metadata tag.
- `mono-cbr.mp3`: 96 kbps CBR, with encoder duration/gapless metadata.
