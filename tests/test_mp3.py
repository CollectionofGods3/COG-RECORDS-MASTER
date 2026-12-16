"""Cross-platform MP3 decoding regressions; requires only Python's standard library."""
import hashlib
import json
import math
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
import wave

CLI = os.path.abspath(sys.argv.pop(1))
FIXTURES = Path(__file__).resolve().parent / "fixtures" / "mp3"


class Mp3Tests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(prefix="Apex mp3 test ")
        self.addCleanup(self.tmp.cleanup)
        self.path = Path(self.tmp.name)

    def run_cli(self, *args):
        return subprocess.run([CLI, *map(str, args)], capture_output=True, text=True)

    def test_decode_and_master_mp3_variants(self):
        for name, rate, channels in (("stereo-cbr-no-xing.mp3", 44100, 2),
                                     ("stereo-vbr.mp3", 44100, 2),
                                     ("stereo-vbr-no-xing.mp3", 44100, 2),
                                     ("mono-cbr.mp3", 48000, 1)):
            with self.subTest(file=name):
                source = self.path / ("input song " + name)
                source.write_bytes((FIXTURES / name).read_bytes())
                before = hashlib.sha256(source.read_bytes()).digest()
                output = self.path / (name + ".wav")
                result = self.run_cli(source, output, "--no-autogain", "--no-overwrite", "--machine-report")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertEqual(hashlib.sha256(source.read_bytes()).digest(), before)
                reports = [x for x in result.stdout.splitlines() if x.startswith("APEX_MACHINE_REPORT:")]
                self.assertEqual(len(reports), 1, result.stdout)
                self.assertEqual(json.loads(reports[0].split(":", 1)[1])["format"], "WAV")
                with wave.open(str(output), "rb") as wav:
                    self.assertEqual(wav.getframerate(), rate)
                    self.assertEqual(wav.getnchannels(), channels)
                    self.assertEqual(wav.getsampwidth(), 3)
                    # Untagged MP3s may include encoder padding; don't lose the end.
                    self.assertTrue(1.99 <= wav.getnframes() / rate <= 2.08)
                    wav.setpos(rate // 2)
                    middle = wav.readframes(rate // 10)
                    wav.setpos(int(rate * 1.8))
                    end = wav.readframes(rate // 10)
                    def channel_rms(data, channel):
                        samples = [int.from_bytes(data[i:i + 3], "little", signed=True)
                                   for i in range(channel * 3, len(data), channels * 3)]
                        return math.sqrt(sum(x * x for x in samples) / len(samples))
                    for channel in range(channels):
                        self.assertGreater(channel_rms(middle, channel), 50000)
                        self.assertGreater(channel_rms(end, channel), 50000)
                    if channels == 2:
                        # The channels carry different tones; neither may be duplicated.
                        self.assertNotEqual(middle[0::6], middle[3::6])

    def test_invalid_and_truncated_mp3_do_not_write_output(self):
        original = (FIXTURES / "stereo-vbr.mp3").read_bytes()
        for content in (b"not an mp3", original[:len(original) // 2]):
            with self.subTest(bytes=len(content)):
                source = self.path / "broken.mp3"
                output = self.path / "must-not-exist.wav"
                source.write_bytes(content)
                result = self.run_cli(source, output, "--no-autogain")
                self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertIn("MP3", result.stderr)
                self.assertFalse(output.exists())
                self.assertEqual(source.read_bytes(), content)

    def test_mp3_no_overwrite(self):
        output = self.path / "existing.wav"
        output.write_bytes(b"existing output")
        source = FIXTURES / "stereo-vbr.mp3"
        result = self.run_cli(source, output, "--no-overwrite")
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(output.read_bytes(), b"existing output")


if __name__ == "__main__":
    unittest.main()
