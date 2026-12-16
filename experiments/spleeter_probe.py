#!/usr/bin/env python3
"""Research-only ONNX separation probe, not the desktop pipeline.

Uses a hash-pinned third-party Spleeter export supplied on disk. No files are
written and no audio is uploaded. Requires numpy, scipy, and onnxruntime.
It checks tensor plumbing and mixture reconstruction on synthetic tones; it
cannot establish separation quality, conversion parity, or suitability for
vocals. This is intentionally NOT used by the desktop application.
"""
import argparse
import hashlib
import os
import time

import numpy as np
import onnxruntime as ort
from scipy import signal

EXPECTED = "3c81ecc707d7367e6fa39c807bded2acd8d16e87632a8bba57ca6efc7e5c12ab"
RATE, FFT, HOP, BINS, FRAMES = 44100, 4096, 1024, 1536, 64


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as source:
        while True:
            chunk = source.read(1024 * 1024)
            if not chunk:
                return h.hexdigest()
            h.update(chunk)


def separate(mix, session):
    if mix.ndim != 2 or mix.shape[0] != 2 or not 0 < mix.shape[1] <= 10 * RATE:
        raise ValueError("research probe accepts at most 10 seconds, stereo, 44.1 kHz")
    if not np.isfinite(mix).all():
        raise ValueError("non-finite input")
    # scipy's STFT divides by Hann window sum. Spleeter's STFT is unscaled.
    _, _, spectrum = signal.stft(mix, fs=RATE, nperseg=FFT, noverlap=FFT-HOP,
                                 boundary="zeros", padded=True, axis=-1)
    magnitude = np.abs(spectrum[:, :BINS, :]).transpose(0, 2, 1) * (FFT / 2)
    total_frames = magnitude.shape[1]
    vocal_sum = np.zeros_like(magnitude)
    weights = np.zeros(total_frames, dtype=np.float32)
    # Half-overlap time windows and average overlapping estimates. This has NOT
    # been matched to upstream 512-frame inference or checked for audible seams.
    for start in range(0, total_frames, FRAMES // 2):
        count = min(FRAMES, total_frames - start)
        x = np.zeros((1, 2, FRAMES, BINS), dtype=np.float32)
        x[0, :, :count, :] = magnitude[:, start:start + count, :]
        outputs = session.run(["vocals", "drums", "bass", "other"], {"mix": x})
        if any(y.shape != x.shape or not np.isfinite(y).all() for y in outputs):
            raise ValueError("invalid model output")
        # Outputs are estimated magnitudes; approximate a soft ratio mask.
        energies = [np.maximum(y, 0) ** 2 for y in outputs]
        denominator = np.maximum(sum(energies), 1e-12)
        mask = energies[0] / denominator
        vocal_sum[:, start:start + count, :] += mask[0, :, :count, :]
        weights[start:start + count] += 1
    full_mask = np.zeros_like(spectrum.real)
    full_mask[:, :BINS, :] = (vocal_sum / weights[None, :, None]).transpose(0, 2, 1)
    _, vocals = signal.istft(spectrum * full_mask, fs=RATE, nperseg=FFT,
                             noverlap=FFT-HOP, input_onesided=True, boundary=True,
                             time_axis=-1, freq_axis=-2)
    vocals = vocals[:, :mix.shape[1]]
    if vocals.shape != mix.shape or not np.isfinite(vocals).all():
        raise ValueError("invalid reconstructed output")
    return vocals, mix - vocals


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("model", help="local pinned Spleeter ONNX model")
    args = parser.parse_args()
    if sha256(args.model) != EXPECTED:
        raise SystemExit("Model hash mismatch; refusing to load.")
    options = ort.SessionOptions()
    options.intra_op_num_threads = 2
    options.inter_op_num_threads = 1
    session = ort.InferenceSession(os.path.abspath(args.model), sess_options=options,
                                   providers=["CPUExecutionProvider"])
    t = np.arange(2 * RATE, dtype=np.float32) / RATE
    mix = np.stack([.12 * np.sin(2*np.pi*220*t) + .05 * np.sin(2*np.pi*659*t),
                    .1 * np.sin(2*np.pi*220*t) + .04 * np.sin(2*np.pi*659*t)])
    start = time.monotonic()
    vocals, residual = separate(mix, session)
    seconds = time.monotonic() - start
    error = np.max(np.abs((vocals + residual) - mix))
    assert error < 1e-6 and np.sqrt(np.mean(vocals * vocals)) > 1e-6
    silence, _ = separate(np.zeros((2, RATE), np.float32), session)
    assert np.max(np.abs(silence)) == 0
    print(f"Synthetic 2s probe: {seconds:.2f}s; reconstruction error {error:.2g}; "
          f"estimated vocal RMS {np.sqrt(np.mean(vocals*vocals)):.5f}; silence OK")
    print("This does not measure vocal separation quality or Windows performance.")


if __name__ == "__main__":
    main()
