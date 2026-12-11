"""Independent verification of apex-master-cli output.

1. Synthesises a test mix (kick, bass, chords, hats, transients with inter-sample peaks).
2. Runs the CLI for several targets/presets.
3. Re-measures every output with pyloudnorm (BS.1770) and a scipy 8x true-peak estimate,
   and checks the null test (Transparent preset, no drive => near-identical audio).
Usage: python3 tests/verify.py <path-to-apex-master-cli>
"""
import subprocess, sys, os, tempfile
import numpy as np, soundfile as sf, pyloudnorm as pyln
from scipy.signal import resample_poly

cli = sys.argv[1]
fs = 48000
rng = np.random.default_rng(7)
t = np.arange(int(fs * 20)) / fs

def env(period, decay):
    ph = np.mod(t, period)
    return np.exp(-ph / decay)

kick = np.sin(2 * np.pi * (50 + 80 * env(0.5, 0.03)) * t) * env(0.5, 0.18)
bass = 0.35 * np.sin(2 * np.pi * 55 * t) * (0.6 + 0.4 * env(0.5, 0.25))
chord = sum(0.12 * np.sin(2 * np.pi * f * t + p) for f, p in [(220, 0), (277.18, 1), (329.63, 2), (440, .5)])
hats = 0.15 * rng.standard_normal(t.size) * env(0.125, 0.012)
hats = np.diff(hats, prepend=0)
# Quarter-fs-ish tone bursts create classic inter-sample overs.
isp = 0.5 * np.sin(2 * np.pi * (fs / 4) * t + np.pi / 4) * (np.mod(t, 2.0) < 0.05)
L = kick + bass + chord + hats + isp
R = kick + bass + np.roll(chord, 240) + np.roll(hats, 37) + isp
mix = np.stack([L, R], 1)
mix *= 0.5 / np.max(np.abs(mix))

meter = pyln.Meter(fs)
def tp_db(x):
    up = resample_poly(x, 8, 1, axis=0)
    return 20 * np.log10(np.max(np.abs(up)))

tmp = tempfile.TemporaryDirectory()
d = tmp.name
src = os.path.join(d, "mix.wav")
sf.write(src, mix, fs, subtype="PCM_24")
print(f"source: {meter.integrated_loudness(mix):.2f} LUFS, TP {tp_db(mix):.2f} dBTP")

fails = 0
cases = [(-14, "Transparent", 24), (-14, "Punch", 24), (-16, "Warm", 24), (-9, "Loud", 16), (-11, "Bright", 24)]
for target, preset, bits in cases:
    out = os.path.join(d, f"out_{preset}_{-target}.wav")
    r = subprocess.run([cli, src, out, "--target", str(target), "--preset", preset, "--bits", str(bits)],
                       capture_output=True, text=True)
    if r.returncode != 0:
        raise RuntimeError(f"CLI failed for {preset} (exit {r.returncode}):\n{r.stdout}\n{r.stderr}")
    y, _ = sf.read(out)
    lufs, tp = meter.integrated_loudness(y), tp_db(y)
    ok = abs(lufs - target) <= 0.5 and tp <= -1.0 + 0.1 and r.returncode == 0
    fails += not ok
    print(f"[{'PASS' if ok else 'FAIL'}] {preset:12s} target {target:4d}: pyloudnorm {lufs:6.2f} LUFS, "
          f"8x TP {tp:6.2f} dBTP, {bits}-bit, exit {r.returncode}")

# Null test: Transparent preset at unity, quiet source so limiter never engages.
quiet = os.path.join(d, "quiet.wav"); sf.write(quiet, mix * 0.3, fs, subtype="FLOAT")
out = os.path.join(d, "null.wav")
src_lufs = meter.integrated_loudness(mix * 0.3)
r = subprocess.run([cli, quiet, out, "--no-autogain", "--preset", "Transparent",
                    "--set", "hpfFreq=10", "--set", "monoBelow=0", "--bits", "32"], capture_output=True, text=True)
if r.returncode != 0:
    raise RuntimeError(f"CLI failed for null test (exit {r.returncode}):\n{r.stdout}\n{r.stderr}")
y, _ = sf.read(out)
x = mix * 0.3
# The chain's only intended changes with these settings are its minimum-phase subsonic HPF
# (LR4 @ 10 Hz) and DC block (12 dB/oct @ 5 Hz). Apply identical filters to the reference.
from scipy.signal import butter, sosfilt
ref = x
for fc in (10, 10, 5):
    ref = sosfilt(butter(2, fc, 'hp', fs=fs, output='sos'), ref, axis=0)
xh, yh = ref[fs:-fs], y[fs:-fs]
resid = 20 * np.log10(np.sqrt(np.mean((yh - xh) ** 2)) / np.sqrt(np.mean(xh ** 2)))
print(f"[{'PASS' if resid < -60 else 'FAIL'}] null test residual {resid:.1f} dB relative (full band, vs. reference with same HPF)")
fails += resid >= -60
tmp.cleanup()
sys.exit(1 if fails else 0)
