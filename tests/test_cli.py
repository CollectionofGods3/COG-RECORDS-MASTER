"""CLI safety and output-peak regressions; usage: python test_cli.py /path/to/cli."""
import os
import json
import re
import subprocess
import sys
import tempfile
import unittest

import numpy as np
import soundfile as sf
from scipy.signal import resample_poly

CLI = os.path.abspath(sys.argv.pop(1))


class CliTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.src = os.path.join(self.tmp.name, "in.wav")
        self.out = os.path.join(self.tmp.name, "out.wav")
        rate = 48000
        t = np.arange(rate) / rate
        sf.write(self.src, 0.2 * np.sin(2 * np.pi * 440 * t), rate, subtype="PCM_24")

    def run_cli(self, *args):
        return subprocess.run([CLI, *map(str, args)], text=True, capture_output=True)

    def test_rejects_bad_arguments_and_preserves_output(self):
        with open(self.out, "wb") as f:
            f.write(b"existing master")
        cases = [("--set", "midQ=0"), ("--set", "midQ=nan"),
                 ("--set", "midQ=wat"), ("--set", "midQ"),
                 ("--target", "oops"), ("--ceiling", "inf"), ("--bits", "15")]
        for args in cases:
            with self.subTest(args=args):
                r = self.run_cli(self.src, self.out, *args)
                self.assertEqual(r.returncode, 2, r.stderr)
                with open(self.out, "rb") as f:
                    self.assertEqual(f.read(), b"existing master")
        with open(self.src, "rb") as f:
            original = f.read()
        r = self.run_cli(self.src, self.src, "--no-autogain")
        self.assertNotEqual(r.returncode, 0)
        with open(self.src, "rb") as f:
            self.assertEqual(f.read(), original)
        # A hard link has a different spelling but still names the input inode.
        alias = os.path.join(self.tmp.name, "alias.wav")
        os.link(self.src, alias)
        r = self.run_cli(self.src, alias, "--no-autogain")
        self.assertNotEqual(r.returncode, 0)
        with open(self.src, "rb") as f:
            self.assertEqual(f.read(), original)

    @unittest.skipIf(os.name == "nt", "POSIX permissions and symlink behavior")
    def test_failed_write_preserves_existing_file(self):
        if os.geteuid() == 0:
            self.skipTest("root can write to read-only directories")
        directory = os.path.join(self.tmp.name, "read-only")
        os.mkdir(directory)
        destination = os.path.join(directory, "master.wav")
        with open(destination, "wb") as f:
            f.write(b"existing master")
        os.chmod(directory, 0o555)
        try:
            r = self.run_cli(self.src, destination, "--no-autogain")
            self.assertNotEqual(r.returncode, 0, r.stdout + r.stderr)
            with open(destination, "rb") as f:
                self.assertEqual(f.read(), b"existing master")
        finally:
            os.chmod(directory, 0o755)

    @unittest.skipIf(os.name == "nt", "POSIX symlink behavior")
    def test_input_symlink_cannot_overwrite_target(self):
        alias = os.path.join(self.tmp.name, "alias.wav")
        os.symlink(self.src, alias)
        with open(self.src, "rb") as f:
            original = f.read()
        r = self.run_cli(alias, self.src, "--no-autogain")
        self.assertNotEqual(r.returncode, 0)
        with open(self.src, "rb") as f:
            self.assertEqual(f.read(), original)

    def test_machine_report_matches_processing(self):
        r = self.run_cli(self.src, self.out, "--no-autogain", "--preset", "Warm", "--set", "limDrive=3", "--machine-report")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        lines = [line for line in r.stdout.splitlines() if line.startswith("APEX_MACHINE_REPORT:")]
        self.assertEqual(len(lines), 1, r.stdout)
        data = json.loads(lines[0].split(":", 1)[1])
        self.assertEqual(data["schema"], 1)
        self.assertEqual(data["preset"], "Warm Analog")
        self.assertEqual(data["bits"], 24)
        self.assertEqual(data["format"], "WAV")
        self.assertAlmostEqual(data["settings"]["limDrive"], 3.0)
        self.assertAlmostEqual(data["settings"]["lowGain"], 1.5)
        self.assertTrue(data["input"]["loudnessAvailable"])
        self.assertFalse(data["loudnessChecked"])
        self.assertNotIn(self.src, lines[0])
        self.assertNotIn(self.out, lines[0])

    def test_no_overwrite_option(self):
        with open(self.out, "wb") as f:
            f.write(b"existing master")
        r = self.run_cli(self.src, self.out, "--no-autogain", "--no-overwrite")
        self.assertNotEqual(r.returncode, 0)
        with open(self.out, "rb") as f:
            self.assertEqual(f.read(), b"existing master")
        os.remove(self.out)
        r = self.run_cli(self.src, self.out, "--no-autogain", "--no-overwrite")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertEqual(sf.info(self.out).samplerate, 48000)

    def test_unsupported_channels_and_format(self):
        sf.write(self.src, np.zeros((48000, 3)), 48000)
        r = self.run_cli(self.src, self.out)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("mono/stereo", r.stderr)
        sf.write(self.src, np.zeros(48000), 48000)
        r = self.run_cli(self.src, self.out.replace(".wav", ".flac"), "--no-autogain", "--bits", "32")
        self.assertEqual(r.returncode, 2, r.stderr)
        self.assertIn("32-bit FLAC", r.stderr)

    def test_silence_and_short_audio(self):
        for samples in (np.zeros(48000), np.ones(1000) * 0.2):
            sf.write(self.src, samples, 48000, subtype="FLOAT")
            r = self.run_cli(self.src, self.out)
            self.assertEqual(r.returncode, 4, r.stderr)
            self.assertFalse(os.path.exists(self.out))
            r = self.run_cli(self.src, self.out, "--no-autogain")
            self.assertEqual(r.returncode, 0, r.stderr)
            os.remove(self.out)

    def test_unreachable_target_is_failure(self):
        r = self.run_cli(self.src, self.out, "--target", "0")
        self.assertEqual(r.returncode, 4, r.stdout + r.stderr)
        self.assertIn("[FAIL] integrated", r.stdout)
        self.assertTrue(os.path.exists(self.out))

    def test_wav_and_flac_depths(self):
        for ext, bits in (("wav", 16), ("wav", 24), ("wav", 32), ("flac", 16), ("flac", 24)):
            out = os.path.join(self.tmp.name, f"output.{ext}")
            r = self.run_cli(self.src, out, "--bits", bits, "--no-autogain")
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertEqual(sf.info(out).subtype, "FLOAT" if bits == 32 else f"PCM_{bits}")

    def test_end_of_file_peak_is_measured(self):
        x = np.zeros(48000, dtype=np.float32)
        i = np.arange(47996, 48000)
        x[i] = 0.8 * np.sin(2 * np.pi * 0.25 * i + np.pi / 4)
        sf.write(self.src, x, 48000, subtype="FLOAT")
        r = self.run_cli(self.src, "--analyze")
        self.assertEqual(r.returncode, 0, r.stderr)
        measured = float(re.search(r"true peak\s+([-\d.]+)", r.stdout).group(1))
        reference = 20 * np.log10(np.max(np.abs(resample_poly(x, 8, 1))))
        self.assertAlmostEqual(measured, reference, delta=0.2)

    def test_independent_output_peaks(self):
        for rate, channels in ((44100, 1), (48000, 2), (96000, 1)):
            n = rate
            i = np.arange(n)
            x = (i % (rate // 10) < rate // 500) * 0.95 * np.sin(2 * np.pi * 0.247 * i + 0.7)
            if channels == 2:
                x = np.column_stack((x, np.roll(x, 11)))
            sf.write(self.src, x, rate, subtype="FLOAT")
            r = self.run_cli(self.src, self.out, "--no-autogain", "--set", "limDrive=12")
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            y, _ = sf.read(self.out, always_2d=True)
            reference = 20 * np.log10(np.max(np.abs(resample_poly(y, 8, 1, axis=0))))
            self.assertLessEqual(reference, -0.85, r.stdout)


if __name__ == "__main__":
    unittest.main()
