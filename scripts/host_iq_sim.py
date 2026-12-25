#!/usr/bin/env python3
"""Host-side IQ over soundcard math simulation and bench WAV analyzer.

Pure Python standard library (no third-party dependencies).

What this script does
---------------------
1. Parses the real 16-tap AM channel filter rows (10/12/17 kHz) from
   components/tef6686/tef6686.c.
2. Simulates the TEF6686 IQ detector pipeline at 40,612 Hz:
     complex baseband -> real 16-tap FIR -> phase rotation by +/-offset ->
     I = Re, Q = Re(phase - 0x4000) = Im -> 16-bit quantization ->
     optional analog 30 Hz one-pole DC-blocking high-pass.
3. Quantifies:
     - ZERO_IF: 0 Hz notch depth (digital I2S vs analog 30 Hz HPF) and IRR.
     - STEREO_OFFSET (6 kHz / 8 kHz): analog passband integrity and IRR.
     - LOWIF12: 10 kHz DRM30-like passband (7..17 kHz) flatness and OOB
       rejection for the real 10/12/17 kHz filter rows.
     - 16-bit quantization, 16-bit phase accumulator step truncation and
       phase-table quantization effects on IRR, plus analytic mismatch
       sensitivity.
4. With --bench-wav <file.wav>, analyzes a real recorded UAC stereo WAV:
   FFT, DC offset, I/Q phase difference, IRR and 12 kHz peak acceptance.

Run:
    python3 scripts/host_iq_sim.py
    python3 scripts/host_iq_sim.py --bench-wav capture.wav --mode auto
"""

import argparse
import cmath
import json
import math
import random
import re
import struct
import sys
import wave
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TEF_SOURCE = ROOT / "components" / "tef6686" / "tef6686.c"

FS = 40612.0
FS_INT = 40612
ANALOG_HPF_HZ = 30.0
PHASE_FULL = 65536
PHASE_QUARTER = 0x4000
DRM_HALF_BW_HZ = 5000.0
LOWIF_CENTER_HZ = 12000.0


# ---------------------------------------------------------------------------
# Source parsing
# ---------------------------------------------------------------------------

def strip_c_comments(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


def parse_am_taps(path: Path):
    """Parse s_am_widths and s_am_taps from tef6686.c into 16-tap rows."""
    text = strip_c_comments(path.read_text(encoding="utf-8"))
    m_widths = re.search(r"s_am_widths\s*\[[^\]]*\]\s*=\s*\{([^}]*)\}", text, re.S)
    if not m_widths:
        raise RuntimeError(f"s_am_widths not found in {path}")
    widths = [int(x) for x in re.findall(r"\d+", m_widths.group(1))]

    m_taps = re.search(r"s_am_taps\s*\[[^\]]*\]\s*\[[^\]]*\]\s*=\s*\{(.*?)\n\};", text, re.S)
    if not m_taps:
        raise RuntimeError(f"s_am_taps not found in {path}")
    rows = []
    for m_row in re.finditer(r"\{([^{}]*)\}", m_taps.group(1)):
        vals = [int(x) for x in re.findall(r"-?\d+", m_row.group(1))]
        if vals:
            rows.append(vals)
    if len(rows) != 14 or any(len(r) != 8 for r in rows):
        raise RuntimeError(f"unexpected s_am_taps shape: {len(rows)} rows")

    result = {}
    for khz in (10, 12, 17):
        width_code = khz * 10
        if width_code not in widths:
            raise RuntimeError(f"AM width {width_code} not found in s_am_widths")
        row_index = widths.index(width_code)
        row = rows[row_index]
        if sum(row) <= 0:
            raise RuntimeError(f"AM filter row {width_code} has invalid gain")
        taps = row + list(reversed(row))  # matches tef6686.c (i < 8) ? i : 15 - i
        result[khz] = {
            "width_code": width_code,
            "row_index": row_index,
            "taps_8": row,
            "taps_16": taps,
        }
    return result


# ---------------------------------------------------------------------------
# DSP helpers
# ---------------------------------------------------------------------------

def fir_taps_for(taps_info, khz):
    return [float(t) for t in taps_info[khz]["taps_16"]]


def complex_fir(x, taps):
    """Real symmetric FIR on complex sequence, zero initial state."""
    out = [0j] * len(x)
    for k, tap in enumerate(taps):
        if tap == 0.0:
            continue
        for i in range(k, len(x)):
            out[i] += tap * x[i - k]
    return out


def fir_response(taps, freq_hz, fs=FS):
    acc = 0j
    for n, tap in enumerate(taps):
        acc += tap * cmath.exp(-2j * math.pi * freq_hz * n / fs)
    return acc


def fir_response_db(taps, freq_hz, fs=FS):
    dc = sum(taps)
    return 20.0 * math.log10(max(abs(fir_response(taps, freq_hz, fs)) / abs(dc), 1e-15))


def hpf_magnitude_db(freq_hz, fc=ANALOG_HPF_HZ):
    # First-order RC high-pass magnitude |H(f)| = f / sqrt(f^2 + fc^2).
    if freq_hz == 0:
        return -math.inf
    return 10.0 * math.log10((freq_hz * freq_hz) / (freq_hz * freq_hz + fc * fc))


def apply_hpf(x, fc=ANALOG_HPF_HZ, fs=FS):
    """First-order RC high-pass: y[n] = a * (y[n-1] + x[n] - x[n-1])."""
    a = 1.0 / (1.0 + 2.0 * math.pi * fc / fs)
    y = [0.0] * len(x)
    prev_x = 0.0
    prev_y = 0.0
    for i, sample in enumerate(x):
        cur = a * (prev_y + sample - prev_x)
        y[i] = cur
        prev_x = sample
        prev_y = cur
    return y


def quantize_pair(i_samples, q_samples, bits=16, peak_fraction=0.5,
                  dither=False):
    """Scale a pair jointly to int16 with no clipping, then round."""
    peak = max(max((abs(v) for v in i_samples), default=0.0),
               max((abs(v) for v in q_samples), default=0.0))
    if peak <= 0.0:
        return [0] * len(i_samples), [0] * len(q_samples), 0.0
    full_scale = float((1 << (bits - 1)) - 1)
    scale = full_scale * peak_fraction / peak
    lo = -(1 << (bits - 1))
    hi = (1 << (bits - 1)) - 1
    if dither:
        rng = random.Random(12345)
        qi = [max(lo, min(hi, int(math.floor(v * scale + rng.random()))))
              for v in i_samples]
        qq = [max(lo, min(hi, int(math.floor(v * scale + rng.random()))))
              for v in q_samples]
    else:
        qi = [max(lo, min(hi, int(round(v * scale)))) for v in i_samples]
        qq = [max(lo, min(hi, int(round(v * scale)))) for v in q_samples]
    return qi, qq, scale


def fft(x):
    """Iterative radix-2 FFT. len(x) must be a power of two."""
    n = len(x)
    if n == 0 or (n & (n - 1)) != 0:
        raise ValueError("FFT length must be a power of two")
    # bit-reversal permutation
    j = 0
    a = list(x)
    for i in range(1, n):
        bit = n >> 1
        while j & bit:
            j ^= bit
            bit >>= 1
        j ^= bit
        if i < j:
            a[i], a[j] = a[j], a[i]
    length = 2
    while length <= n:
        angle = -2.0 * math.pi / length
        wlen = cmath.exp(1j * angle)
        half = length // 2
        for i in range(0, n, length):
            w = 1.0 + 0j
            for k in range(half):
                u = a[i + k]
                v = a[i + k + half] * w
                a[i + k] = u + v
                a[i + k + half] = u - v
                w *= wlen
        length <<= 1
    return a


def apply_hann(x):
    n = len(x)
    if n <= 1:
        return list(x)
    return [x[i] * 0.5 * (1.0 - math.cos(2.0 * math.pi * i / (n - 1)))
            for i in range(n)]


def dft_at(x, freq_hz, fs=FS):
    """Single-bin DFT (Goertzel-like) for exact frequency measurement."""
    acc = 0j
    w = -2j * math.pi * freq_hz / fs
    step = cmath.exp(w)
    rot = 1.0 + 0j
    for sample in x:
        acc += sample * rot
        rot *= step
    return acc


def phase_step(offset_hz, fs=FS_INT, quantize=True):
    exact = offset_hz * PHASE_FULL / fs
    if quantize:
        # Upstream SetFreqFine uses C integer truncation toward zero.
        val = int(exact)
    else:
        val = exact
    return val, exact


def nco_phase_sequence(n, shift, phase_bits=16):
    """Return phase in turns [0,1) from a 16-bit phase accumulator.

    phase_bits < 16 models a phase lookup-table index with fewer bits.
    """
    mask = (1 << phase_bits) - 1
    acc = 0
    out = []
    for _ in range(n):
        if phase_bits == 16:
            out.append((acc & 0xFFFF) / float(PHASE_FULL))
        else:
            idx = (acc >> (16 - phase_bits)) & mask
            out.append((idx + 0.5) / float(1 << phase_bits))
        acc = (acc + int(shift)) & 0xFFFF
    return out


def run_iq_pipeline(complex_baseband, taps, offset_hz, *,
                    analog_hpf=False, quantize_bits=16, peak_fraction=0.5,
                    phase_bits=16, quantize_shift=True, extra_q_phase_deg=0.0,
                    extra_q_gain=1.0, dither=False):
    """Simulate TEF IQ pipeline.

    Returns dict with float and quantized I/Q, metadata.
    """
    filtered = complex_fir(complex_baseband, taps)
    shift, exact_shift = phase_step(offset_hz, FS_INT, quantize=quantize_shift)
    if not quantize_shift and phase_bits == 16:
        phases = [((n * exact_shift) / PHASE_FULL) % 1.0
                  for n in range(len(filtered))]
    else:
        phases = nco_phase_sequence(len(filtered), shift, phase_bits=phase_bits)
    i_float = []
    q_float = []
    q_extra = math.radians(extra_q_phase_deg)
    for z, turn in zip(filtered, phases):
        rot = cmath.exp(2j * math.pi * turn)
        mixed = z * rot
        i_val = mixed.real
        # Q is I evaluated at phase - 0x4000 (quarter turn); when using
        # separate I/Q values this equals Im(mixed).
        q_val = (mixed * cmath.exp(-1j * math.pi / 2.0)).real
        q_val = q_val * extra_q_gain
        if extra_q_phase_deg:
            # Rotate Q only (models a phase mismatch error).
            # Use analytic relation: Q_err = Im(mixed) * cos + Re(mixed) * sin.
            q_val = (mixed.imag * math.cos(q_extra) +
                     mixed.real * math.sin(q_extra)) * extra_q_gain
        i_float.append(i_val)
        q_float.append(q_val)

    if analog_hpf:
        i_float = apply_hpf(i_float)
        q_float = apply_hpf(q_float)

    i_q = q_q = None
    scale = 1.0
    if quantize_bits:
        i_q, q_q, scale = quantize_pair(i_float, q_float, quantize_bits,
                                       peak_fraction, dither=dither)
    return {
        "i_float": i_float,
        "q_float": q_float,
        "i_quant": i_q,
        "q_quant": q_q,
        "scale": scale,
        "shift": shift,
        "exact_shift": exact_shift,
        "offset_hz_actual": shift * FS / PHASE_FULL,
        "residual_hz": (shift - exact_shift) * FS / PHASE_FULL,
    }


def ofdm_like_signal(n, fs, half_bw_hz=DRM_HALF_BW_HZ, seed=1234,
                     amplitude=1.0):
    """Deterministic DRM30-like complex OFDM approximation via IFFT bins.

    Populates positive and negative baseband frequencies within +/- half_bw.
    Each occupied subcarrier gets a deterministic QPSK-like phase so the
    spectrum is wideband and asymmetric in phase (complex baseband).
    """
    m = 1
    while m < n:
        m <<= 1
    df = fs / m
    rng = random.Random(seed)
    bins = [0j] * m
    max_k = int(half_bw_hz / df)
    # Keep a tiny gap at exact DC so we can also quantify the 30 Hz notch
    # separately from the OFDM carriers; include a low carrier at ~1.5 bins.
    for k in range(-max_k, max_k + 1):
        if k == 0:
            continue
        if abs(k * df) < 60.0:
            continue
        phase = rng.randrange(0, 4) * (math.pi / 2.0)
        bins[k % m] = cmath.exp(1j * phase)
    # Inverse DFT via conjugate trick: IFFT(x) = conj(FFT(conj(x)))/m
    spectrum = fft([v.conjugate() for v in bins])
    out = [v.conjugate() / m * amplitude for v in spectrum]
    # Normalize RMS to ~amplitude (1.0 => RMS 1.0)
    rms = math.sqrt(sum(abs(v) ** 2 for v in out) / len(out))
    if rms > 0:
        out = [v * (amplitude / rms) for v in out]
    return out


# ---------------------------------------------------------------------------
# Simulation sections
# ---------------------------------------------------------------------------

def run_irr_case(taps, offset_hz, target_tone_hz=1000.0, *,
                  analog_hpf=False, quantize_bits=16, phase_bits=16,
                  quantize_shift=True, extra_q_phase_deg=0.0,
                  extra_q_gain=1.0, dither=False, trim=64, length=8000):
    """Run a coherent single-sideband tone and measure IRR at the mirror."""
    shift, exact_shift = phase_step(offset_hz, FS_INT, quantize=quantize_shift)
    actual_offset = shift * FS / PHASE_FULL
    df = FS / length
    k = int(round((actual_offset + target_tone_hz) / df))
    desired_f = k * df
    tone_f = desired_f - actual_offset
    total = length + trim
    tone = [cmath.exp(2j * math.pi * tone_f * n / FS) for n in range(total)]
    out = run_iq_pipeline(tone, taps, offset_hz, analog_hpf=analog_hpf,
                          quantize_bits=quantize_bits, phase_bits=phase_bits,
                          quantize_shift=quantize_shift,
                          extra_q_phase_deg=extra_q_phase_deg,
                          extra_q_gain=extra_q_gain, dither=dither)
    if quantize_bits:
        i_sig, q_sig = out["i_quant"], out["q_quant"]
    else:
        i_sig, q_sig = out["i_float"], out["q_float"]
    z = [complex(i_sig[trim + n], q_sig[trim + n]) for n in range(length)]
    desired = dft_at(z, desired_f, FS)
    image = dft_at(z, -desired_f, FS)
    p_des = abs(desired) ** 2
    p_img = abs(image) ** 2
    irr_db = math.inf if p_img <= 0.0 else 10.0 * math.log10(max(p_des, 1e-300) / p_img)
    return {
        "irr_db": irr_db,
        "desired_tone_hz": desired_f,
        "input_tone_hz": tone_f,
        "shift": shift,
        "exact_shift": exact_shift,
        "residual_hz": (shift - exact_shift) * FS / PHASE_FULL,
        "actual_offset_hz": actual_offset,
    }


def simulate_zero_if(taps_info):
    taps = fir_taps_for(taps_info, 10)
    ideal = run_irr_case(taps, 0.0, quantize_bits=None)
    digital = run_irr_case(taps, 0.0, quantize_bits=16)
    analog = run_irr_case(taps, 0.0, quantize_bits=16, analog_hpf=True,
                          trim=2048)

    # Analog DC notch depth and low-frequency attenuation.
    hpf_points = {f: hpf_magnitude_db(f) for f in (1.0, 5.0, 10.0, 30.0, 100.0, 1000.0)}
    # Simulated DC component through the 30 Hz HPF over 1 second.
    dc = [1.0] * int(FS)
    dc_out = apply_hpf(dc)
    steady = dc_out[int(0.5 * FS):]
    dc_measured_db = 20.0 * math.log10(max(
        math.sqrt(sum(v * v for v in steady) / len(steady)), 1e-15))
    low_band = [(f, hpf_magnitude_db(f))
                for f in (0.0, 30.0, 60.0, 100.0, 150.0, 200.0)]

    return {
        "desired_tone_hz": digital["desired_tone_hz"],
        "input_tone_hz": digital["input_tone_hz"],
        "irr_ideal_db": ideal["irr_db"],
        "irr_digital_i2s_16bit_db": digital["irr_db"],
        "irr_analog_30hz_hpf_16bit_db": analog["irr_db"],
        "hpf_db": {str(k): (None if math.isinf(v) else v) for k, v in hpf_points.items()},
        "dc_measured_after_1s_db": dc_measured_db,
        "low_band_hpf_db": {str(k): (None if math.isinf(v) else v) for k, v in low_band},
    }


def analog_path_flatness_db(taps, offset_hz, half_bw, fs=FS):
    """Analytic analog passband response: FIR(baseband) * 30 Hz HPF(IF)."""
    start = offset_hz - half_bw
    stop = offset_hz + half_bw
    vals = []
    f = start
    step = 25.0
    while f <= stop + 1e-9:
        baseband = f - offset_hz
        db = fir_response_db(taps, baseband, fs) + hpf_magnitude_db(f)
        vals.append((f, db))
        f += step
    dbs = [v for _, v in vals]
    mean_db = sum(dbs) / len(dbs)
    return {
        "flatness_db_pp": max(dbs) - min(dbs),
        "max_abs_ripple_db": max(abs(v - mean_db) for v in dbs),
        "min_db": min(dbs),
        "max_db": max(dbs),
        "edge_lo_db": vals[0][1],
        "edge_hi_db": vals[-1][1],
        "edge_lo_hz": start,
        "edge_hi_hz": stop,
    }


def simulate_stereo_offset(taps_info):
    taps = fir_taps_for(taps_info, 12)
    results = {}
    for offset in (6000, 8000, 12000):
        digital = run_irr_case(taps, float(offset), quantize_bits=16)
        analog = run_irr_case(taps, float(offset), quantize_bits=16,
                              analog_hpf=True, trim=2048)
        flat = analog_path_flatness_db(
            taps, float(offset), DRM_HALF_BW_HZ)
        baseband_flat = analog_path_flatness_db(
            taps, 0.0, DRM_HALF_BW_HZ)
        results[str(offset)] = {
            "desired_tone_hz": digital["desired_tone_hz"],
            "input_tone_hz": digital["input_tone_hz"],
            "irr_digital_db": digital["irr_db"],
            "irr_analog_hpf_db": analog["irr_db"],
            "residual_nco_hz": digital["residual_hz"],
            "analog_band_flatness_db_pp": flat["flatness_db_pp"],
            "analog_band_ripple_db_max_abs": flat["max_abs_ripple_db"],
            "analog_band_lo_edge_hz": flat["edge_lo_hz"],
            "analog_band_hi_edge_hz": flat["edge_hi_hz"],
            "hpf_droop_at_band_lo_edge_db": hpf_magnitude_db(flat["edge_lo_hz"]),
            "hpf_droop_at_band_hi_edge_db": hpf_magnitude_db(flat["edge_hi_hz"]),
            "fir_baseband_pm5k_flatness_db_pp": baseband_flat["flatness_db_pp"],
            "shift_u16": digital["shift"],
        }
    return results


def fir_flatness_db(taps, half_bw_hz, step_hz=25.0, fs=FS):
    vals = []
    f = -half_bw_hz
    while f <= half_bw_hz + 1e-9:
        vals.append(fir_response_db(taps, f, fs))
        f += step_hz
    mean_v = sum(vals) / len(vals)
    return {
        "flatness_db_pp": max(vals) - min(vals),
        "max_abs_ripple_db": max(abs(v - mean_v) for v in vals),
        "min_db": min(vals),
        "max_db": max(vals),
    }


def simulate_lowif12(taps_info):
    results = {}
    target_lo = LOWIF_CENTER_HZ - DRM_HALF_BW_HZ
    target_hi = LOWIF_CENTER_HZ + DRM_HALF_BW_HZ
    for khz in (10, 12, 17):
        taps = fir_taps_for(taps_info, khz)
        # Analytic response of the complete real paths for the 7..17 kHz band:
        # FIR acts at baseband (f - 12 kHz), HPF acts at real IF frequency f.
        if_response = analog_path_flatness_db(
            taps, LOWIF_CENTER_HZ, DRM_HALF_BW_HZ)
        baseband_flat = fir_flatness_db(taps, DRM_HALF_BW_HZ)
        oob = {}
        for f in (6000, 7000, 8000, 10000, 12000, 15000, 18000):
            oob[str(f)] = fir_response_db(taps, float(f))
        # Nominal design check at half detector rate (20306 Hz).
        fs_half = FS / 2.0
        half_bandwidth_3db = find_3db(taps, fs_half)
        # 12 kHz real IF tone peak through the full pipeline.
        length = 4096
        tone = [cmath.exp(2j * math.pi * 0.0 * n / FS) for n in range(length)]
        tone_out = run_iq_pipeline(tone, taps, LOWIF_CENTER_HZ, quantize_bits=16,
                                   analog_hpf=True)
        real_if = [complex(v, 0.0) for v in tone_out["i_quant"][256:]]
        peak_f = find_peak_complex(real_if, 2048, fs=FS)
        # DRM30-like 10 kHz OFDM probe: in-band power retention and residual.
        drm = ofdm_like_signal(4096, FS, half_bw_hz=DRM_HALF_BW_HZ)
        drm_out = run_iq_pipeline(drm, taps, LOWIF_CENTER_HZ, quantize_bits=16,
                                  analog_hpf=True)
        p_in = sum(abs(v) ** 2 for v in drm) / len(drm)
        seg = drm_out["i_quant"][256:]
        p_out = sum((v / 32768.0 / drm_out["scale"]) ** 2 for v in seg) / len(seg)
        # A real IF centered at 12 kHz splits power into +/-IF in a real
        # spectrum; the analytic complex input power maps to real IF with
        # 0.5 factor (Re of complex exponential has half average power).
        drm_retention_db = 10.0 * math.log10(max(p_out, 1e-30) / (0.5 * p_in))
        # Quantized single-tone 12 kHz IF: tone at baseband +1 kHz -> IF 13 kHz.
        tone13 = run_irr_case(taps, LOWIF_CENTER_HZ, target_tone_hz=1000.0,
                              quantize_bits=16, analog_hpf=True)
        results[str(khz)] = {
            "row_index": taps_info[khz]["row_index"],
            "baseband_pm5k_flatness_db": baseband_flat["flatness_db_pp"],
            "if_7_17k_flatness_db": if_response["flatness_db_pp"],
            "if_7_17k_ripple_db_max_abs": if_response["max_abs_ripple_db"],
            "if_7_17k_min_db": if_response["min_db"],
            "if_7_17k_max_db": if_response["max_db"],
            "if_7k_edge_db": if_response["edge_lo_db"],
            "if_17k_edge_db": if_response["edge_hi_db"],
            "oob_response_db": oob,
            "half_rate_3db_hz": half_bandwidth_3db,
            "tone_12k_peak_hz": peak_f,
            "if_13k_tone_hz": tone13["desired_tone_hz"],
            "if_13k_irr_db": tone13["irr_db"],
            "drm_ofdm_inband_retention_db": drm_retention_db,
        }
    return results


def integrate_real_band_flatness(real_samples, f_lo, f_hi, *, trim=64,
                                 n_fft=4096, fs=FS):
    start = trim
    avail = len(real_samples) - start
    size = 1
    while size * 2 <= min(n_fft, avail):
        size *= 2
    seg = real_samples[start:start + size]
    spec = fft(apply_hann(seg))
    bins = []
    for k in range(len(spec) // 2 + 1):
        f = k * fs / len(spec)
        if f_lo <= f <= f_hi:
            mag = abs(spec[k])
            if mag > 0:
                bins.append(20.0 * math.log10(mag))
    if not bins:
        return {"flatness_db": 0.0, "max_abs_ripple_db": 0.0}
    mean_v = sum(bins) / len(bins)
    return {
        "flatness_db": max(bins) - min(bins),
        "max_abs_ripple_db": max(abs(v - mean_v) for v in bins),
    }


def find_3db(taps, fs):
    prev = None
    dc = abs(sum(taps))
    for f10 in range(0, int(fs / 2 * 100)):
        f = f10 / 100.0
        db = 20.0 * math.log10(max(abs(fir_response(taps, f, fs)) / dc, 1e-15))
        if prev is not None and prev >= -3.0 > db:
            return f
        prev = db
    return fs / 2.0


def find_peak_complex(x, n_fft, fs=FS):
    seg = x[:n_fft]
    spec = fft(apply_hann(seg))
    best_k = 0
    best_mag = -1.0
    for k in range(1, len(spec) // 2):
        mag = abs(spec[k])
        if mag > best_mag:
            best_mag = mag
            best_k = k
    return best_k * fs / len(spec)


def simulate_quant_and_phase(taps_info):
    taps = fir_taps_for(taps_info, 12)
    results = {}
    dither_case = run_irr_case(taps, 0.0, quantize_bits=16, dither=True)
    results["zero_if_16bit_dither_irr_db"] = dither_case["irr_db"]
    for bits in (16, 12, 10, 8):
        case = run_irr_case(taps, 0.0, quantize_bits=16, phase_bits=bits)
        results[f"zero_if_phase_table_{bits}bit_irr_db"] = case["irr_db"]
    trunc = run_irr_case(taps, 8000.0, quantize_bits=16, quantize_shift=True)
    exact = run_irr_case(taps, 8000.0, quantize_bits=16, quantize_shift=False)
    results.update({
        "offset_8k_shift_trunc": trunc["shift"],
        "offset_8k_shift_exact": trunc["exact_shift"],
        "offset_8k_residual_hz": trunc["residual_hz"],
        "offset_8k_phase_drift_deg_per_s": trunc["residual_hz"] * 360.0,
        "offset_8k_irr_trunc_db": trunc["irr_db"],
        "offset_8k_irr_exact_db": exact["irr_db"],
    })
    sens = {}
    for pct in (0.1, 0.5, 1.0):
        g = 1.0 + pct / 100.0
        sens[f"gain_{pct}pct_irr_db"] = -20.0 * math.log10(0.5 * abs(g - 1.0))
    for deg in (0.01, 0.1, 0.5, 1.0):
        phi = math.radians(deg)
        sens[f"phase_{deg}deg_irr_db"] = -20.0 * math.log10(0.5 * abs(phi))
    lsb_phase_deg = 360.0 / 65536.0
    sens["phase_1lsb_16bit_deg"] = lsb_phase_deg
    sens["phase_1lsb_16bit_irr_db"] = -20.0 * math.log10(
        0.5 * math.radians(lsb_phase_deg))
    sens["amp_1lsb_16bit_rel"] = 1.0 / 32768.0
    sens["amp_1lsb_16bit_irr_db"] = -20.0 * math.log10(0.5 / 32768.0)
    results["sensitivity"] = sens
    return results


def simulate_dsb_image(taps_info):
    """Real DSB (I-only) isolation and +/- tone image-frequency mapping."""
    taps = fir_taps_for(taps_info, 12)
    length = 8000
    trim = 64
    df = FS / length
    total = length + trim
    k_dsb = 197  # ~1000.07 Hz bin at length 8000
    f_dsb = k_dsb * df
    # DSB: real baseband cosine, Q should stay at the quantization floor.
    dsb = [complex(math.cos(2 * math.pi * f_dsb * n_i / FS), 0.0)
           for n_i in range(total)]
    out = run_iq_pipeline(dsb, taps, 0.0, quantize_bits=16)
    i_seg = out["i_quant"][trim:]
    q_seg = out["q_quant"][trim:]
    p_i = sum(v * v for v in i_seg) / length
    p_q = sum(v * v for v in q_seg) / length
    q_leak_db = 10.0 * math.log10(max(p_q, 1e-30) / max(p_i, 1e-30))

    # Image-frequency mapping: +f tone and -f image through an 8 kHz offset.
    offset = 8000.0
    shift, _ = phase_step(offset, FS_INT, quantize=True)
    actual_offset = shift * FS / PHASE_FULL
    k_pos = int(round((offset + 1000.0) / df))
    desired_f = k_pos * df
    f_pos = desired_f - actual_offset
    pos = [cmath.exp(2j * math.pi * f_pos * n_i / FS) for n_i in range(total)]
    neg = [cmath.exp(-2j * math.pi * f_pos * n_i / FS) for n_i in range(total)]
    out_pos = run_iq_pipeline(pos, taps, offset, quantize_bits=16)
    out_neg = run_iq_pipeline(neg, taps, offset, quantize_bits=16)
    peak_pos = find_peak_complex(
        [complex(out_pos["i_quant"][trim + i], out_pos["q_quant"][trim + i])
         for i in range(length)], 4096, fs=FS)
    peak_neg = find_peak_complex(
        [complex(out_neg["i_quant"][trim + i], out_neg["q_quant"][trim + i])
         for i in range(length)], 4096, fs=FS)
    image_expected_hz = 2.0 * actual_offset - desired_f
    return {
        "dsb_tone_hz": f_dsb,
        "dsb_q_leak_db": q_leak_db,
        "offset_8k_positive_tone_if_hz": desired_f,
        "offset_8k_negative_image_if_hz": image_expected_hz,
        "simulated_peak_positive_tone_hz": peak_pos,
        "simulated_peak_negative_tone_hz": peak_neg,
    }


def read_wav(path: Path):
    with wave.open(str(path), "rb") as w:
        nch = w.getnchannels()
        width = w.getsampwidth()
        rate = w.getframerate()
        nframes = w.getnframes()
        raw = w.readframes(nframes)
    if nch < 1:
        raise RuntimeError("WAV has no channels")
    if width == 1:
        data = [(b - 128) / 128.0 for b in raw]
    elif width == 2:
        vals = struct.unpack("<%dh" % (len(raw) // 2), raw)
        data = [v / 32768.0 for v in vals]
    elif width == 3:
        data = []
        for i in range(0, len(raw), 3):
            b = raw[i:i + 3]
            v = int.from_bytes(b, "little", signed=True)
            data.append(v / 8388608.0)
    elif width == 4:
        vals = struct.unpack("<%di" % (len(raw) // 4), raw)
        data = [v / 2147483648.0 for v in vals]
    else:
        raise RuntimeError(f"unsupported WAV sample width: {width}")
    frames = len(data) // nch
    left = [data[i * nch] for i in range(frames)]
    right = [data[i * nch + 1] for i in range(frames)] if nch >= 2 else list(left)
    return left, right, rate, nch, width


def analyze_bench_wav(path: Path, mode="auto", offset_hz=None,
                      tone_hz=None, min_irr_db=30.0, max_dc_lsb=500.0,
                      phase_tol_deg=10.0, peak_tol_hz=500.0):
    left, right, rate, nch, width = read_wav(path)
    if len(left) < 256:
        raise RuntimeError("WAV too short for analysis")
    n = len(left)
    # Use the largest power-of-two prefix up to 65536 samples.
    n_fft = 1
    while n_fft * 2 <= min(n, 65536):
        n_fft <<= 1
    left_seg = left[:n_fft]
    right_seg = right[:n_fft]
    dc_l = sum(left_seg) / len(left_seg)
    dc_r = sum(right_seg) / len(right_seg)
    left_h = apply_hann([v - dc_l for v in left_seg])
    right_h = apply_hann([v - dc_r for v in right_seg])
    fft_l = fft([complex(v) for v in left_h])
    fft_r = fft([complex(v) for v in right_h])
    fft_iq = [fft_l[k] + 1j * fft_r[k] for k in range(n_fft)]
    df = rate / n_fft

    # Magnitude spectrum peak detection.
    def peak_bin(spectrum, f_lo, f_hi):
        k_lo = max(1, int(math.ceil(f_lo / df)))
        k_hi = min(len(spectrum) // 2 - 1, int(math.floor(f_hi / df)))
        best_k, best_mag = k_lo, -1.0
        for k in range(k_lo, k_hi + 1):
            mag = abs(spectrum[k])
            if mag > best_mag:
                best_mag, best_k = mag, k
        return best_k, best_mag

    real_spec = [fft_l[k] for k in range(n_fft)]
    k_lowif, mag_lowif = peak_bin(real_spec, 5000.0, 19000.0)
    peak_lowif_hz = k_lowif * df
    # Stereo complex peak: look on positive axis between 200 Hz and rate/2-1.
    k_iq, mag_iq = peak_bin(fft_iq, 200.0, rate / 2.0 - 200.0)
    peak_iq_hz = k_iq * df
    # Mirror frequency bin: negative of peak frequency.
    k_mirror = (n_fft - k_iq) % n_fft
    p_des = abs(fft_iq[k_iq]) ** 2
    p_img = abs(fft_iq[k_mirror]) ** 2
    irr_db = 10.0 * math.log10(max(p_des, 1e-300) / max(p_img, 1e-300))

    # I/Q phase difference at the complex peak.
    cross = fft_r[k_iq] * fft_l[k_iq].conjugate()
    phase_diff_deg = math.degrees(cmath.phase(cross))
    amp_l = abs(fft_l[k_iq])
    amp_r = abs(fft_r[k_iq])
    amp_ratio_db = 20.0 * math.log10(max(amp_r, 1e-15) / max(amp_l, 1e-15))

    left_right_corr = sum(a * b for a, b in zip(left_seg, right_seg))
    energy_l = math.sqrt(sum(a * a for a in left_seg)) + 1e-18
    energy_r = math.sqrt(sum(b * b for b in right_seg)) + 1e-18
    corr_norm = left_right_corr / (energy_l * energy_r)

    if mode == "auto":
        # If the two channels are nearly identical and there is a strong peak
        # near 12 kHz, call it lowif12; otherwise treat as stereo IQ.
        if abs(corr_norm) > 0.999 and abs(peak_lowif_hz - 12000.0) < 1500.0:
            mode = "lowif12"
        else:
            mode = "zero_if" if (offset_hz is None or offset_hz == 0) else "stereo_offset"

    checks = {}
    if mode == "lowif12":
        checks["lowif_peak_within_tol"] = abs(peak_lowif_hz - 12000.0) <= peak_tol_hz
        # Analog 30 Hz HPF must not eat the 12 kHz region; report passband.
        passband = integrate_real_band_flatness(
            [v - dc_l for v in left_seg], 7000.0, 17000.0,
            trim=64, n_fft=min(n_fft, 16384), fs=float(rate))
        result = {
            "mode": "lowif12",
            "rate_hz": rate,
            "channels": nch,
            "bits": width * 8,
            "frames": n,
            "fft_size": n_fft,
            "dc_offset_l_lsb": dc_l * 32768.0,
            "dc_offset_r_lsb": dc_r * 32768.0,
            "dc_offset_l_dbfs": 20.0 * math.log10(max(abs(dc_l), 1e-15)),
            "dc_offset_r_dbfs": 20.0 * math.log10(max(abs(dc_r), 1e-15)),
            "peak_5_19k_hz": peak_lowif_hz,
            "passband_7_17k_flatness_db": passband["flatness_db"],
            "passband_7_17k_ripple_db": passband["max_abs_ripple_db"],
            "lr_correlation": corr_norm,
            "phase_diff_deg_at_peak": phase_diff_deg,
            "irr_db": irr_db,
            "checks": checks,
        }
        passed = checks["lowif_peak_within_tol"] and \
            abs(dc_l * 32768.0) <= max_dc_lsb and \
            abs(dc_r * 32768.0) <= max_dc_lsb
        result["passed"] = bool(passed)
        result["thresholds"] = {
            "peak_tol_hz": peak_tol_hz,
            "max_dc_lsb": max_dc_lsb,
        }
        return result

    # Stereo / IQ mode acceptance.
    expected_phase = 90.0
    phase_err = abs(abs(phase_diff_deg) - expected_phase)
    checks["irr_ge_min"] = irr_db >= min_irr_db
    checks["phase_within_tol"] = phase_err <= phase_tol_deg
    checks["dc_within_limit"] = (abs(dc_l * 32768.0) <= max_dc_lsb and
                                 abs(dc_r * 32768.0) <= max_dc_lsb)
    if tone_hz is not None:
        expected_peak = float(offset_hz or 0.0) + float(tone_hz)
        checks["peak_near_expected_tone"] = abs(peak_iq_hz - expected_peak) <= peak_tol_hz
    else:
        checks["peak_near_expected_tone"] = True
    result = {
        "mode": mode,
        "rate_hz": rate,
        "channels": nch,
        "bits": width * 8,
        "frames": n,
        "fft_size": n_fft,
        "dc_offset_l_lsb": dc_l * 32768.0,
        "dc_offset_r_lsb": dc_r * 32768.0,
        "dc_offset_l_dbfs": 20.0 * math.log10(max(abs(dc_l), 1e-15)),
        "dc_offset_r_dbfs": 20.0 * math.log10(max(abs(dc_r), 1e-15)),
        "peak_complex_hz": peak_iq_hz,
        "irr_db": irr_db,
        "phase_diff_deg": phase_diff_deg,
        "i_q_amp_ratio_db": amp_ratio_db,
        "lr_correlation": corr_norm,
        "checks": checks,
        "thresholds": {
            "min_irr_db": min_irr_db,
            "phase_tol_deg": phase_tol_deg,
            "max_dc_lsb": max_dc_lsb,
            "peak_tol_hz": peak_tol_hz,
            "offset_hz": offset_hz,
            "tone_hz": tone_hz,
        },
    }
    result["passed"] = bool(all(checks.values()))
    return result


# ---------------------------------------------------------------------------
# Reporting / CLI
# ---------------------------------------------------------------------------

def fmt_db(value, digits=2):
    if value is None or (isinstance(value, float) and math.isinf(value)):
        return "-inf"
    return f"{value:.{digits}f}"


def print_simulation_report(taps_info, zero_if, stereo, lowif, quant):
    print("== TEF6686 IQ over soundcard host simulation ==")
    print(f"source: {TEF_SOURCE.relative_to(ROOT)}")
    print(f"sample_rate = {FS_INT} Hz, analog HPF = {ANALOG_HPF_HZ:g} Hz one-pole")
    for khz in (10, 12, 17):
        info = taps_info[khz]
        print(f"FIR row {info['row_index']:2d} ({khz:2d} kHz, width code {info['width_code']}): "
              f"sum={sum(info['taps_16'])} taps={info['taps_16']}")
    print()

    print("1) ZERO_IF")
    print(f"   coherent tone: input {zero_if['input_tone_hz']:.2f} Hz -> "
          f"IF {zero_if['desired_tone_hz']:.2f} Hz")
    print(f"   ideal float IRR:               {fmt_db(zero_if['irr_ideal_db'])} dB")
    print(f"   digital I2S 16-bit IRR:        {fmt_db(zero_if['irr_digital_i2s_16bit_db'])} dB")
    print(f"   analog 30 Hz HPF 16-bit IRR:   {fmt_db(zero_if['irr_analog_30hz_hpf_16bit_db'])} dB")
    print("   analog HPF notch: " + ", ".join(
        f"{k} Hz={fmt_db(v)} dB" for k, v in zero_if["hpf_db"].items()))
    print(f"   measured DC rejection after 1 s: {fmt_db(zero_if['dc_measured_after_1s_db'])} dB")
    print()

    print("2) STEREO_OFFSET (L=I, R=Q)")
    for offset, data in stereo.items():
        print(f"   offset {int(offset):5d} Hz: shift_u16={data['shift_u16']}, "
              f"residual={data['residual_nco_hz']:+.3f} Hz")
        print(f"     IRR digital 16-bit = {fmt_db(data['irr_digital_db'])} dB, "
              f"IRR analog HPF = {fmt_db(data['irr_analog_hpf_db'])} dB")
        print(f"     analog DRM band {data['analog_band_lo_edge_hz']:.0f}.."
              f"{data['analog_band_hi_edge_hz']:.0f} Hz flatness = "
              f"{fmt_db(data['analog_band_flatness_db_pp'])} dB pp, "
              f"HPF droop at band edges = "
              f"{fmt_db(data['hpf_droop_at_band_lo_edge_db'])} / "
              f"{fmt_db(data['hpf_droop_at_band_hi_edge_db'])} dB")
    print()

    print("3) LOWIF12 (center 12000 Hz, DRM30-like 7..17 kHz)")
    for khz_key in sorted(lowif, key=int):
        data = lowif[khz_key]
        print(f"   tap row {int(khz_key):2d} kHz (row {data['row_index']}):")
        print(f"     IF 7..17 kHz flatness = {fmt_db(data['if_7_17k_flatness_db'])} dB pp "
              f"(ripple ±{fmt_db(data['if_7_17k_ripple_db_max_abs'])} dB, "
              f"7k={fmt_db(data['if_7k_edge_db'])} dB, "
              f"17k={fmt_db(data['if_17k_edge_db'])} dB); "
              f"baseband +/-5 kHz flatness = {fmt_db(data['baseband_pm5k_flatness_db'])} dB pp")
        oob = data["oob_response_db"]
        print("     FIR OOB (at 40,612 Hz eval): " + ", ".join(
            f"{int(f)/1000:g}k={fmt_db(oob[f])} dB"
            for f in ("6000", "10000", "12000", "15000", "18000")))
        print(f"     half-rate (20,306 Hz) -3 dB bandwidth = "
              f"{data['half_rate_3db_hz']:.1f} Hz; 12 kHz tone peak = "
              f"{data['tone_12k_peak_hz']:.1f} Hz; 13 kHz tone IRR = "
              f"{fmt_db(data['if_13k_irr_db'])} dB; DRM OFDM retention = "
              f"{fmt_db(data['drm_ofdm_inband_retention_db'])} dB")
    print()

    print("4) Quantization / phase truncation / mismatch")
    print(f"   zero_if 16-bit symmetric rounding IRR: {fmt_db(zero_if['irr_digital_i2s_16bit_db'])} dB "
          "(symmetry cancellation, numerical floor)")
    print(f"   zero_if 16-bit independent dither noise floor: "
          f"{fmt_db(quant['zero_if_16bit_dither_irr_db'])} dB")
    for key in ("zero_if_phase_table_16bit_irr_db", "zero_if_phase_table_12bit_irr_db",
                "zero_if_phase_table_10bit_irr_db", "zero_if_phase_table_8bit_irr_db"):
        print(f"   {key}: {fmt_db(quant[key])} dB")
    print(f"   offset 8 kHz shift trunc={quant['offset_8k_shift_trunc']} "
          f"exact={quant['offset_8k_shift_exact']:.3f}, "
          f"residual={quant['offset_8k_residual_hz']:+.3f} Hz, "
          f"drift={quant['offset_8k_phase_drift_deg_per_s']:+.1f} deg/s")
    print(f"   offset 8 kHz IRR trunc={fmt_db(quant['offset_8k_irr_trunc_db'])} dB, "
          f"exact={fmt_db(quant['offset_8k_irr_exact_db'])} dB")
    sens = quant["sensitivity"]
    print("   mismatch sensitivity (analytic image ratio):")
    for key in ("gain_0.1pct_irr_db", "gain_0.5pct_irr_db", "gain_1.0pct_irr_db",
                "phase_0.01deg_irr_db", "phase_0.1deg_irr_db",
                "phase_0.5deg_irr_db", "phase_1.0deg_irr_db",
                "phase_1lsb_16bit_irr_db", "amp_1lsb_16bit_irr_db"):
        if key in sens:
            print(f"     {key}: {fmt_db(sens[key])} dB")
    print(f"     1 LSB 16-bit phase = {sens['phase_1lsb_16bit_deg']:.5f} deg")
    print()


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--tef-source", type=Path, default=TEF_SOURCE,
                        help="path to components/tef6686/tef6686.c")
    parser.add_argument("--bench-wav", type=Path, default=None,
                        help="analyze a recorded UAC stereo WAV instead of simulating")
    parser.add_argument("--mode", choices=("auto", "lowif12", "stereo_offset", "zero_if"),
                        default="auto", help="bench mode (default: auto)")
    parser.add_argument("--offset-hz", type=float, default=None,
                        help="expected IF offset for bench stereo modes")
    parser.add_argument("--tone-hz", type=float, default=None,
                        help="expected baseband test tone; if set, check peak at offset+tone")
    parser.add_argument("--min-irr-db", type=float, default=30.0)
    parser.add_argument("--max-dc-lsb", type=float, default=500.0)
    parser.add_argument("--phase-tol-deg", type=float, default=10.0)
    parser.add_argument("--peak-tol-hz", type=float, default=500.0)
    parser.add_argument("--json", action="store_true",
                        help="emit JSON only for bench analysis")
    args = parser.parse_args(argv)

    if args.bench_wav is not None:
        if not args.bench_wav.exists():
            print(f"error: WAV not found: {args.bench_wav}", file=sys.stderr)
            return 2
        result = analyze_bench_wav(
            args.bench_wav, mode=args.mode, offset_hz=args.offset_hz,
            tone_hz=args.tone_hz, min_irr_db=args.min_irr_db,
            max_dc_lsb=args.max_dc_lsb,
            phase_tol_deg=args.phase_tol_deg, peak_tol_hz=args.peak_tol_hz)
        if args.json:
            print(json.dumps(result, indent=2, ensure_ascii=False))
        else:
            print("== TEF6686 IQ bench WAV analysis ==")
            print(f"file: {args.bench_wav}")
            for key, value in result.items():
                if key in ("checks", "thresholds"):
                    continue
                if isinstance(value, float):
                    print(f"  {key}: {value:.3f}")
                else:
                    print(f"  {key}: {value}")
            print(f"  checks: {result['checks']}")
            print(f"  RESULT: {'PASS' if result['passed'] else 'FAIL'}")
        return 0 if result["passed"] else 1

    taps_info = parse_am_taps(args.tef_source)
    zero_if = simulate_zero_if(taps_info)
    stereo = simulate_stereo_offset(taps_info)
    lowif = simulate_lowif12(taps_info)
    quant = simulate_quant_and_phase(taps_info)
    dsb = simulate_dsb_image(taps_info)
    if args.json:
        print(json.dumps({
            "zero_if": zero_if,
            "stereo_offset": stereo,
            "lowif12": lowif,
            "quantization": quant,
            "dsb_image": dsb,
        }, indent=2, ensure_ascii=False))
    else:
        print_simulation_report(taps_info, zero_if, stereo, lowif, quant)
        print("5) DSB / image-frequency check (12 kHz tap row)")
        print(f"   DSB real-baseband tone {dsb['dsb_tone_hz']:.2f} Hz: "
              f"Q leak = {fmt_db(dsb['dsb_q_leak_db'])} dB")
        print(f"   offset 8 kHz: +1k desired -> "
              f"{dsb['offset_8k_positive_tone_if_hz']:.2f} Hz "
              f"(sim peak {dsb['simulated_peak_positive_tone_hz']:.1f} Hz), "
              f"mirror -1k image -> {dsb['offset_8k_negative_image_if_hz']:.2f} Hz "
              f"(sim peak {dsb['simulated_peak_negative_tone_hz']:.1f} Hz)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
