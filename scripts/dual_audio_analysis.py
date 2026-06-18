#!/usr/bin/env python3
"""Record two macOS AVFoundation audio inputs and compare their spectra."""

from __future__ import annotations

import argparse
import csv
import json
import math
import re
import subprocess
import sys
import time
import wave
from dataclasses import dataclass
from datetime import datetime
from pathlib import Path

import numpy as np


DEFAULT_DIGITAL_NAME = "FM Tuner Audio"
DEFAULT_ANALOG_NAME = "USB Sound Device"
DEFAULT_OUT_ROOT = Path("analysis_audio/live_dual_capture")
DEFAULT_SAMPLE_RATE = 48000
DEFAULT_DURATION_SECONDS = 20
DEFAULT_DEVICE_WAIT_SECONDS = 8.0
DEFAULT_DEVICE_RETRY_INTERVAL_SECONDS = 1.0
DEFAULT_PROBE_SECONDS = 0.8
BANDS_HZ = [
    (20, 80),
    (80, 200),
    (200, 500),
    (500, 1000),
    (1000, 3000),
    (3000, 6000),
    (6000, 10000),
    (10000, 15000),
    (15000, 20000),
]


@dataclass(frozen=True)
class AudioDevice:
    index: int
    name: str


def run_command(args: list[str], *, check: bool = True) -> subprocess.CompletedProcess[str]:
    return subprocess.run(args, check=check, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)


def list_audio_devices() -> list[AudioDevice]:
    proc = run_command(
        ["ffmpeg", "-hide_banner", "-f", "avfoundation", "-list_devices", "true", "-i", ""],
        check=False,
    )

    devices: list[AudioDevice] = []
    in_audio_section = False
    pattern = re.compile(r"\]\s+\[(\d+)\]\s+(.+?)\s*$")

    for line in proc.stdout.splitlines():
        if "AVFoundation audio devices:" in line:
            in_audio_section = True
            continue
        if "AVFoundation video devices:" in line:
            in_audio_section = False
            continue
        if not in_audio_section:
            continue

        match = pattern.search(line)
        if match:
            devices.append(AudioDevice(index=int(match.group(1)), name=match.group(2).strip()))

    return devices


def can_open_input(index: int, sample_rate: int, probe_seconds: float) -> bool:
    command = [
        "ffmpeg",
        "-hide_banner",
        "-nostdin",
        "-loglevel",
        "error",
        "-f",
        "avfoundation",
        "-thread_queue_size",
        "256",
        "-i",
        f":{index}",
        "-t",
        f"{probe_seconds:.2f}",
        "-ac",
        "2",
        "-ar",
        str(sample_rate),
        "-f",
        "null",
        "-",
    ]
    proc = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    return proc.returncode == 0


def resolve_device(
    devices: list[AudioDevice],
    wanted_name: str,
    wanted_index: int | None,
    *,
    sample_rate: int,
    probe_seconds: float,
) -> AudioDevice:
    if wanted_index is not None:
        for device in devices:
            if device.index == wanted_index:
                if not can_open_input(device.index, sample_rate, probe_seconds):
                    raise SystemExit(f"audio device index {wanted_index} exists but cannot be opened for recording")
                return device
        raise SystemExit(f"audio device index {wanted_index} not found")

    matches = [device for device in devices if device.name == wanted_name]
    if len(matches) == 1:
        if can_open_input(matches[0].index, sample_rate, probe_seconds):
            return matches[0]
        raise SystemExit(f"audio device named {wanted_name!r} exists but cannot be opened for recording")
    if not matches:
        raise SystemExit(f"audio device named {wanted_name!r} not found")

    open_matches = [device for device in matches if can_open_input(device.index, sample_rate, probe_seconds)]
    if len(open_matches) == 1:
        return open_matches[0]

    available = "\n".join(
        f"  [{device.index}] {device.name}{' (recordable)' if device in open_matches else ' (not recordable)'}"
        for device in matches
    )
    raise SystemExit(
        f"multiple audio devices named {wanted_name!r}; pass --analog-index/--digital-index explicitly:\n{available}"
    )


def resolve_devices_with_retry(args: argparse.Namespace) -> tuple[AudioDevice, AudioDevice, list[AudioDevice]]:
    deadline = time.monotonic() + args.device_wait_seconds
    devices: list[AudioDevice] = []

    while True:
        devices = list_audio_devices()
        try:
            digital = resolve_device(
                devices,
                args.digital_name,
                args.digital_index,
                sample_rate=args.sample_rate,
                probe_seconds=args.probe_seconds,
            )
            analog = resolve_device(
                devices,
                args.analog_name,
                args.analog_index,
                sample_rate=args.sample_rate,
                probe_seconds=args.probe_seconds,
            )
            if digital.index == analog.index:
                raise SystemExit("digital and analog devices resolved to the same AVFoundation index")
            return digital, analog, devices
        except SystemExit:
            if time.monotonic() >= deadline:
                raise
            time.sleep(args.device_retry_interval)


def record_input(index: int, output: Path, log_path: Path, duration: int, sample_rate: int) -> subprocess.Popen[bytes]:
    command = [
        "ffmpeg",
        "-hide_banner",
        "-y",
        "-f",
        "avfoundation",
        "-thread_queue_size",
        "1024",
        "-i",
        f":{index}",
        "-t",
        str(duration),
        "-ac",
        "2",
        "-ar",
        str(sample_rate),
        str(output),
    ]
    log = log_path.open("wb")
    proc = subprocess.Popen(command, stdout=log, stderr=subprocess.STDOUT)
    proc._dual_audio_log = log  # type: ignore[attr-defined]
    return proc


def wait_recording(proc: subprocess.Popen[bytes], label: str) -> None:
    code = proc.wait()
    log = getattr(proc, "_dual_audio_log", None)
    if log is not None:
        log.close()
    if code != 0:
        raise SystemExit(f"{label} ffmpeg recording failed with exit code {code}")


def read_wav_mono(path: Path) -> tuple[int, np.ndarray]:
    with wave.open(str(path), "rb") as wav:
        sample_rate = wav.getframerate()
        channels = wav.getnchannels()
        width = wav.getsampwidth()
        frames = wav.getnframes()
        data = wav.readframes(frames)

    if width != 2:
        raise SystemExit(f"{path}: expected 16-bit PCM, got sample width {width}")

    pcm = np.frombuffer(data, dtype="<i2").astype(np.float64)
    if channels > 1:
        pcm = pcm.reshape(-1, channels).mean(axis=1)
    return sample_rate, pcm / 32768.0


def dbfs(value: float) -> float:
    if value <= 1e-15:
        return -300.0
    return 20.0 * math.log10(value)


def welch_power(signal: np.ndarray, sample_rate: int, nfft: int = 4096) -> tuple[np.ndarray, np.ndarray]:
    if len(signal) < nfft:
        nfft = 1 << int(math.floor(math.log2(max(256, len(signal)))))

    hop = nfft // 2
    window = np.hanning(nfft)
    scale = float(np.sum(window * window))
    powers: list[np.ndarray] = []

    for start in range(0, len(signal) - nfft + 1, hop):
        segment = signal[start : start + nfft]
        segment = segment - np.mean(segment)
        spectrum = np.fft.rfft(segment * window)
        powers.append((np.abs(spectrum) ** 2) / scale)

    power = np.mean(powers, axis=0) if powers else np.zeros(nfft // 2 + 1)
    freqs = np.fft.rfftfreq(nfft, 1.0 / sample_rate)
    return freqs, power


def analyze_recordings(run_dir: Path, digital_wav: Path, analog_wav: Path) -> dict[str, object]:
    recordings = {
        "digital": digital_wav,
        "analog": analog_wav,
    }
    sample_rates: dict[str, int] = {}
    signals: dict[str, np.ndarray] = {}
    summary: dict[str, object] = {}

    for name, path in recordings.items():
        sample_rate, signal = read_wav_mono(path)
        sample_rates[name] = sample_rate
        signals[name] = signal
        summary[name] = {
            "path": str(path),
            "sample_rate": sample_rate,
            "seconds": round(len(signal) / sample_rate, 3),
            "rms_dbfs": round(dbfs(float(np.sqrt(np.mean(signal * signal)))), 2),
            "peak_dbfs": round(dbfs(float(np.max(np.abs(signal)))), 2),
            "dc_dbfs": round(dbfs(abs(float(np.mean(signal)))), 2),
        }

    if len(set(sample_rates.values())) != 1:
        raise SystemExit(f"sample-rate mismatch: {sample_rates}")

    sample_rate = sample_rates["digital"]
    spectra: dict[str, np.ndarray] = {}
    freqs: np.ndarray | None = None
    for name, signal in signals.items():
        freqs, spectra[name] = welch_power(signal, sample_rate)

    if freqs is None:
        raise SystemExit("failed to compute spectra")

    rows: list[dict[str, object]] = []
    for low_hz, high_hz in BANDS_HZ:
        mask = (freqs >= low_hz) & (freqs < high_hz)
        digital_power = float(np.mean(spectra["digital"][mask])) if np.any(mask) else 0.0
        analog_power = float(np.mean(spectra["analog"][mask])) if np.any(mask) else 0.0
        digital_db = 10.0 * math.log10(max(digital_power, 1e-30))
        analog_db = 10.0 * math.log10(max(analog_power, 1e-30))
        rows.append(
            {
                "band_hz": f"{low_hz}-{high_hz}",
                "digital_db": round(digital_db, 2),
                "analog_db": round(analog_db, 2),
                "digital_minus_analog_db": round(digital_db - analog_db, 2),
            }
        )

    summary["band_compare"] = rows
    (run_dir / "summary.json").write_text(json.dumps(summary, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    with (run_dir / "band_compare.csv").open("w", newline="", encoding="utf-8") as csv_file:
        writer = csv.DictWriter(
            csv_file,
            fieldnames=["band_hz", "digital_db", "analog_db", "digital_minus_analog_db"],
        )
        writer.writeheader()
        writer.writerows(rows)

    write_spectrum_svg(run_dir / "spectrum_compare.svg", freqs, spectra)
    return summary


def write_spectrum_svg(path: Path, freqs: np.ndarray, spectra: dict[str, np.ndarray]) -> None:
    mask = (freqs >= 20) & (freqs <= 20000)
    plot_freqs = freqs[mask]
    digital_db = 10 * np.log10(np.maximum(spectra["digital"][mask], 1e-30))
    analog_db = 10 * np.log10(np.maximum(spectra["analog"][mask], 1e-30))

    kernel = np.ones(9) / 9
    digital_db = np.convolve(digital_db, kernel, mode="same")
    analog_db = np.convolve(analog_db, kernel, mode="same")

    width, height = 1100, 620
    left, right, top, bottom = 70, 25, 30, 55
    min_y = float(np.floor(min(digital_db.min(), analog_db.min()) / 10) * 10)
    max_y = float(np.ceil(max(digital_db.max(), analog_db.max()) / 10) * 10)
    if max_y - min_y < 20:
        max_y = min_y + 20

    log_min = math.log10(20)
    log_max = math.log10(20000)

    def sx(freq: float) -> float:
        return left + (math.log10(float(freq)) - log_min) / (log_max - log_min) * (width - left - right)

    def sy(value: float) -> float:
        return top + (max_y - float(value)) / (max_y - min_y) * (height - top - bottom)

    def path_for(values: np.ndarray) -> str:
        step = max(1, len(plot_freqs) // 900)
        points = [f"{sx(freq):.1f},{sy(value):.1f}" for freq, value in zip(plot_freqs[::step], values[::step])]
        return "M " + " L ".join(points)

    svg: list[str] = [
        f'<svg xmlns="http://www.w3.org/2000/svg" width="{width}" height="{height}" viewBox="0 0 {width} {height}">',
        '<rect width="100%" height="100%" fill="#111"/>',
        (
            "<style>"
            "text{font-family:Arial,sans-serif;font-size:13px;fill:#ddd}"
            ".grid{stroke:#333;stroke-width:1}"
            ".axis{stroke:#777;stroke-width:1}"
            ".dig{stroke:#4cc9f0;stroke-width:2;fill:none}"
            ".ana{stroke:#ffb703;stroke-width:2;fill:none}"
            "</style>"
        ),
    ]

    for freq in [20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000]:
        x = sx(freq)
        label = str(freq) if freq < 1000 else f"{freq // 1000}k"
        svg.append(f'<line class="grid" x1="{x:.1f}" y1="{top}" x2="{x:.1f}" y2="{height - bottom}"/>')
        svg.append(f'<text x="{x - 14:.1f}" y="{height - 25}">{label}</text>')

    for value in np.arange(min_y, max_y + 1, 10):
        y = sy(value)
        svg.append(f'<line class="grid" x1="{left}" y1="{y:.1f}" x2="{width - right}" y2="{y:.1f}"/>')
        svg.append(f'<text x="10" y="{y + 4:.1f}">{int(value)} dB</text>')

    svg.extend(
        [
            f'<line class="axis" x1="{left}" y1="{height - bottom}" x2="{width - right}" y2="{height - bottom}"/>',
            f'<line class="axis" x1="{left}" y1="{top}" x2="{left}" y2="{height - bottom}"/>',
            f'<path class="dig" d="{path_for(digital_db)}"/>',
            f'<path class="ana" d="{path_for(analog_db)}"/>',
            '<text x="75" y="22">Spectrum compare</text>',
            '<rect x="770" y="18" width="14" height="4" fill="#4cc9f0"/>'
            '<text x="790" y="25">FM Tuner Audio / ESP UAC</text>',
            '<rect x="770" y="40" width="14" height="4" fill="#ffb703"/>'
            '<text x="790" y="47">USB Sound Device / analog ref</text>',
            "</svg>",
        ]
    )
    path.write_text("\n".join(svg), encoding="utf-8")


def create_run_dir(out_root: Path, label: str | None) -> Path:
    timestamp = datetime.now().strftime("%Y%m%d-%H%M%S")
    run_name = timestamp if not label else f"{timestamp}-{label}"
    run_dir = out_root / run_name
    run_dir.mkdir(parents=True, exist_ok=False)
    (out_root / "latest_dir.txt").write_text(str(run_dir) + "\n", encoding="utf-8")
    return run_dir


def print_devices(devices: list[AudioDevice]) -> None:
    for device in devices:
        print(f"[{device.index}] {device.name}")


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Record FM Tuner Audio and USB Sound Device simultaneously, then generate spectrum analysis.",
    )
    parser.add_argument("--duration", type=int, default=DEFAULT_DURATION_SECONDS, help="recording duration in seconds")
    parser.add_argument("--sample-rate", type=int, default=DEFAULT_SAMPLE_RATE, help="output WAV sample rate")
    parser.add_argument("--out-root", type=Path, default=DEFAULT_OUT_ROOT, help="analysis output root directory")
    parser.add_argument("--label", help="optional suffix for the output run directory")
    parser.add_argument("--digital-name", default=DEFAULT_DIGITAL_NAME, help="digital UAC audio device name")
    parser.add_argument("--analog-name", default=DEFAULT_ANALOG_NAME, help="analog reference audio device name")
    parser.add_argument("--digital-index", type=int, help="explicit AVFoundation audio index for digital input")
    parser.add_argument("--analog-index", type=int, help="explicit AVFoundation audio index for analog input")
    parser.add_argument(
        "--device-wait-seconds",
        type=float,
        default=DEFAULT_DEVICE_WAIT_SECONDS,
        help="how long to wait for USB/CoreAudio devices to become recordable",
    )
    parser.add_argument(
        "--device-retry-interval",
        type=float,
        default=DEFAULT_DEVICE_RETRY_INTERVAL_SECONDS,
        help="seconds between device list/probe retries",
    )
    parser.add_argument(
        "--probe-seconds",
        type=float,
        default=DEFAULT_PROBE_SECONDS,
        help="short preflight recording duration used to reject stale duplicate devices",
    )
    parser.add_argument("--list-devices", action="store_true", help="list AVFoundation audio devices and exit")
    return parser.parse_args()


def main() -> int:
    args = parse_args()
    devices = list_audio_devices()

    if args.list_devices:
        print_devices(devices)
        return 0

    digital, analog, devices = resolve_devices_with_retry(args)

    run_dir = create_run_dir(args.out_root, args.label)
    digital_wav = run_dir / "digital_fm_tuner_audio.wav"
    analog_wav = run_dir / "analog_usb_sound_device.wav"

    metadata = {
        "digital_device": {"index": digital.index, "name": digital.name},
        "analog_device": {"index": analog.index, "name": analog.name},
        "duration_seconds": args.duration,
        "sample_rate": args.sample_rate,
    }
    (run_dir / "capture.json").write_text(json.dumps(metadata, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")

    print(f"output: {run_dir}")
    print(f"digital: [{digital.index}] {digital.name}")
    print(f"analog:  [{analog.index}] {analog.name}")

    digital_proc = record_input(
        digital.index,
        digital_wav,
        run_dir / "digital_ffmpeg.log",
        args.duration,
        args.sample_rate,
    )
    analog_proc = record_input(
        analog.index,
        analog_wav,
        run_dir / "analog_ffmpeg.log",
        args.duration,
        args.sample_rate,
    )
    wait_recording(digital_proc, "digital")
    wait_recording(analog_proc, "analog")

    summary = analyze_recordings(run_dir, digital_wav, analog_wav)
    print(json.dumps(summary, indent=2, ensure_ascii=False))
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except KeyboardInterrupt:
        raise SystemExit(130)
