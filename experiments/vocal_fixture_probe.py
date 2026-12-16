#!/usr/bin/env python3
"""Evaluate the experimental separator on an isolated sung note + artificial backing.

Pass an authorized mono 44.1 kHz vocal WAV and the pinned Spleeter ONNX model.
No files are written. Scores are not a music benchmark: one singer and artificial
accompaniment cannot establish real-song quality or safety for pitch correction.
"""
import argparse
import time

import numpy as np
import onnxruntime as ort
import soundfile as sf
from spleeter_probe import RATE, EXPECTED, separate, sha256


def si_sdr(estimate, reference):
    estimate = estimate.astype(np.float64).ravel()
    reference = reference.astype(np.float64).ravel()
    estimate -= estimate.mean()
    reference -= reference.mean()
    energy = reference @ reference
    if energy < 1e-12:
        raise ValueError("reference is silent")
    target = reference * ((estimate @ reference) / energy)
    residual = estimate - target
    return 10 * np.log10(max(target @ target, 1e-15) / max(residual @ residual, 1e-15))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("model")
    parser.add_argument("vocal_wav")
    args = parser.parse_args()
    if sha256(args.model) != EXPECTED:
        raise SystemExit("Model hash mismatch; refusing to load.")
    vocal, rate = sf.read(args.vocal_wav, dtype="float32", always_2d=True)
    if rate != RATE or vocal.shape[1] != 1 or not 0 < len(vocal) <= 10 * RATE or not np.isfinite(vocal).all():
        raise SystemExit("Expected a finite mono 44.1 kHz WAV of 10 seconds or less.")
    if np.max(np.abs(vocal)) < .001:
        raise SystemExit("Vocal fixture is silent.")
    vocal = vocal[:, 0] * np.float32(.15 / np.max(np.abs(vocal)))
    t = np.arange(len(vocal), dtype=np.float32) / RATE
    # Deterministic artificial backing. Stereo differences keep this from being
    # a trivial centered-vs-side channel separation. Not representative of music.
    backing = np.stack([.06*np.sin(2*np.pi*110*t) + .04*np.sin(2*np.pi*330*t),
                        .05*np.sin(2*np.pi*110*t) + .03*np.sin(2*np.pi*550*t)])
    voice = np.stack([vocal, vocal])
    mix = (voice + backing).astype(np.float32)
    options = ort.SessionOptions()
    options.intra_op_num_threads = 2
    options.inter_op_num_threads = 1
    model = ort.InferenceSession(args.model, sess_options=options, providers=["CPUExecutionProvider"])
    start = time.monotonic()
    predicted, residual = separate(mix, model)
    print(f"{len(vocal)/RATE:.2f}s audio; processing {time.monotonic()-start:.2f}s")
    print(f"Input vs isolated reference SI-SDR: {si_sdr(mix, voice):.2f} dB")
    print(f"Estimated vocal vs reference SI-SDR: {si_sdr(predicted, voice):.2f} dB")
    print(f"Peak reconstruction error: {np.max(np.abs(predicted+residual-mix)):.2g}")
    print("Research only: no inference about whole songs, harmonies, ad-libs or audible quality.")


if __name__ == "__main__":
    main()
