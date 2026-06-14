#!/usr/bin/env python3
"""
TEF6686 Headless Tuner - Host Control CLI

Connect to the tuner via USB CDC serial port.

Usage:
    python tef_control.py               Auto-detect and connect
    python tef_control.py /dev/ttyACM0  Connect to a specific port
    python tef_control.py COM3          Connect to a specific port on Windows
    python tef_control.py --scan-fm     Scan FM and list signal candidates

Interactive commands:
    f/F       Tune down/up 100 kHz (FM)
    ,/.       Tune down/up 1 kHz (current band)
    g/G       Seek down/up (current band)
    s         Show status
    u         Show signal quality
    r         Show decoded RDS
    i         Show chip identification
    scanfm    Scan FM band and list signal candidates
    m         Toggle mute
    v +/-     Volume up/down
    e         Toggle event display
    a         Toggle USB audio
    P         Toggle TEF6686 power
    b         Switch band: FM/LW/MW/SW (prompt)
    t         Tune to <freq_khz> (prompt)
    S         Seek stop
    ?         Help
    q         Quit
    Ctrl+C    Quit

Any other input is sent verbatim to the firmware as a raw CDC command.
"""

import sys
import time
import threading
import argparse
import queue
import re
from dataclasses import dataclass

try:
    import serial
    from serial import SerialException
    from serial.tools import list_ports
except ImportError:
    print("pyserial required: pip install pyserial")
    sys.exit(1)

TEF_USB_VID = 0x303A
TEF_USB_PID = 0x80AF
TEF_USB_PRODUCT = "TEF6686 Headless Tuner"
FM_MIN_FREQ_KHZ = 76000
FM_MAX_FREQ_KHZ = 108000
FM_STEP_KHZ = 100
FM_SCAN_MIN_LEVEL_DB = 30.0
FM_SCAN_SETTLE_SEC = 0.08

# Lines that mark the end of a synchronous command response. The firmware emits
# exactly one of these as the final line of every accepted/rejected command.
# See main/cmd_handler.c for the authoritative list.
RESPONSE_TERMINATORS = (
    "OK ",
    "OK\r\n",
    "ERROR",
    "RDSDEC no data",
    "RDSDEC pi=",
    "RDS ",
    "STEREO decoded=",
    "STATUS band=",
    "QUALITY band=",
    "IDENT device=",
)

# Numeric field suffixes as emitted by the firmware. rstrip() is unsafe for
# multi-character suffixes ("dBf" strips any of d/B/f), so we slice instead.
SUFFIX_LEVEL_DB = "dB"
SUFFIX_LEVEL_DBF = "dBf"
SUFFIX_DB = "dB"
SUFFIX_KHZ = "kHz"


def _strip_suffix(value: str, suffix: str) -> str:
    return value[: -len(suffix)] if value.endswith(suffix) else value


def _parse_float(value: str, suffix: str) -> float:
    text = _strip_suffix(value, suffix)
    try:
        return float(text)
    except ValueError:
        return 0.0


def _parse_int(value: str, suffix: str) -> int:
    text = _strip_suffix(value, suffix)
    try:
        return int(text)
    except ValueError:
        return 0


@dataclass
class TunerState:
    band: str = "FM"
    frequency: int = 87500
    tuned: bool = False
    stereo: bool = False
    rds_sync: bool = False
    level: float = 0.0
    snr: int = 0
    bandwidth: int = 0
    # Quality extras (QUALITY command)
    usn: int = 0
    wam: int = 0
    offset: int = 0
    modulation: int = 0
    quality_status: int = 0
    # RDS
    pi: str = "0000"
    pty: int = 0
    tp: bool = False
    ta: bool = False
    ms: bool = False
    ps: str = ""
    rt: str = ""
    # Settings
    volume: int = 20
    muted: bool = False
    audio_on: bool = False
    events_on: bool = False
    power_on: bool = True


class TefControl:
    def __init__(self, port: str, baud: int = 115200):
        self.ser = serial.Serial(port, baud, timeout=0.1)
        self.state = TunerState()
        self.running = True
        self.lock = threading.Lock()
        self.responses: queue.Queue[str] = queue.Queue()
        self._reader_thread = threading.Thread(target=self._reader, daemon=True)
        self._reader_thread.start()
        # Give the reader a moment to drain the firmware boot banner so it does
        # not get mixed into the first command response.
        time.sleep(0.3)
        self._drain_responses()

    def send(self, cmd: str) -> None:
        """Fire-and-forget: write a command without waiting for a response."""
        with self.lock:
            self.ser.write((cmd.strip() + "\r\n").encode())

    def send_and_wait(self, cmd: str, timeout: float = 2.0) -> str:
        """Send command and collect lines until a response terminator appears."""
        with self.lock:
            self._drain_responses()
            self.ser.write((cmd.strip() + "\r\n").encode())
            deadline = time.time() + timeout
            lines: list[str] = []
            while time.time() < deadline:
                remaining = max(0.05, deadline - time.time())
                try:
                    line = self.responses.get(timeout=remaining)
                except queue.Empty:
                    break
                lines.append(line)
                if _is_response_terminator(line):
                    break
            return "\r\n".join(lines).strip()

    def _drain_responses(self) -> None:
        while True:
            try:
                self.responses.get_nowait()
            except queue.Empty:
                break

    def _reader(self) -> None:
        """Background reader: route lines to state, event display, and response queue."""
        buf = ""
        while self.running:
            try:
                data = self.ser.read(256).decode(errors="replace")
                if not data:
                    continue
                buf += data
                while "\r\n" in buf:
                    line, buf = buf.split("\r\n", 1)
                    line = line.strip()
                    if not line:
                        continue
                    self._handle_line(line)
                    # Synchronous responses go into a queue so send_and_wait
                    # can collect them. Asynchronous events (EV_*) also land
                    # here only briefly: send_and_wait drains them when waiting
                    # for a fresh command, and idle EV_* lines get echoed via
                    # _display_event below.
                    self.responses.put(line)
                    if line.startswith("EV_") and not self.state.events_on:
                        # Even if EVENTS is OFF on the firmware side, do not
                        # expect any; this branch is mostly defensive.
                        pass
                    if line.startswith("EV_"):
                        self._display_event(line)
            except SerialException as exc:
                if self.running:
                    print(f"\nSerial connection lost: {exc}", file=sys.stderr)
                    self.running = False
                break
            except Exception as exc:
                if self.running:
                    print(f"\nFailed to process serial line: {exc}", file=sys.stderr)

    def _handle_line(self, line: str) -> None:
        if line.startswith("STATUS "):
            self._parse_status(line)
        elif line.startswith("EV_STATUS "):
            self._parse_status(line)
        elif line.startswith("EV_RDS ") or line.startswith("RDSDEC pi="):
            self._parse_rds(line)
        elif line.startswith("QUALITY "):
            self._parse_quality(line)

    def _parse_kv(self, line: str) -> dict:
        parts = {}
        for token in line.split():
            if "=" in token:
                key, _, value = token.partition("=")
                parts[key] = value
        return parts

    def _parse_status(self, line: str) -> None:
        kv = self._parse_kv(line)
        self.state.band = kv.get("band", self.state.band)
        self.state.frequency = int(kv.get("freq", self.state.frequency))
        self.state.tuned = kv.get("tuned") == "1"
        self.state.stereo = kv.get("stereo") == "1"
        self.state.rds_sync = kv.get("rds") == "1"
        # Firmware emits level as "<float>dB" (no 'f' suffix). Be tolerant of
        # older "dBf" output by stripping either suffix.
        level_raw = kv.get("level", "0")
        if level_raw.endswith(SUFFIX_LEVEL_DBF):
            self.state.level = _parse_float(level_raw, SUFFIX_LEVEL_DBF)
        else:
            self.state.level = _parse_float(level_raw, SUFFIX_LEVEL_DB)
        self.state.snr = _parse_int(kv.get("snr", "0"), SUFFIX_DB)
        if "bw" in kv:
            self.state.bandwidth = _parse_int(kv["bw"], SUFFIX_KHZ)

    def _parse_rds(self, line: str) -> None:
        kv = self._parse_kv(line)
        self.state.pi = kv.get("pi", self.state.pi)
        self.state.pty = int(kv.get("pty", 0))
        self.state.tp = kv.get("tp") == "1"
        self.state.ta = kv.get("ta") == "1"
        self.state.ms = kv.get("ms") == "1"
        self.state.ps = _unquote(kv.get("ps", ""))
        self.state.rt = _unquote(kv.get("rt", ""))

    def _parse_quality(self, line: str) -> None:
        kv = self._parse_kv(line)
        self._apply_quality_kv(kv)

    def _apply_quality_kv(self, kv: dict) -> None:
        level_raw = kv.get("level", "0")
        if level_raw.endswith(SUFFIX_LEVEL_DBF):
            self.state.level = _parse_float(level_raw, SUFFIX_LEVEL_DBF)
        else:
            self.state.level = _parse_float(level_raw, SUFFIX_LEVEL_DB)
        self.state.snr = _parse_int(kv.get("snr", "0"), SUFFIX_DB)
        self.state.bandwidth = _parse_int(kv.get("bw", "0"), SUFFIX_KHZ)
        self.state.usn = int(kv.get("usn", 0))
        self.state.wam = int(kv.get("wam", 0))
        self.state.offset = int(kv.get("offset", 0))
        self.state.modulation = _parse_int(kv.get("mod", "0"), "%")
        self.state.quality_status = int(kv.get("status", "0"), 16) if kv.get("status", "").startswith(("0x", "0X")) else int(kv.get("status", "0"), 16)

    def _display_event(self, line: str) -> None:
        print(f"\r  {line}")
        sys.stdout.write("> ")
        sys.stdout.flush()

    # ---- Tuner actions --------------------------------------------------

    def _expect_ok(self, cmd: str, timeout: float = 2.0) -> str:
        resp = self.send_and_wait(cmd, timeout=timeout)
        if not resp:
            print("  (no response)")
        elif resp.split("\r\n")[-1].startswith("ERROR"):
            print(f"  {resp}")
        return resp

    def tune_fm(self, freq_khz: int) -> None:
        resp = self._expect_ok(f"TUNE {freq_khz}")
        if resp and resp.split("\r\n")[-1].startswith("OK"):
            self.state.frequency = freq_khz
            self.state.band = "FM"
            print(f"  Tuned FM {freq_khz / 1000:.1f} MHz")

    def tune_am(self, freq_khz: int) -> None:
        resp = self._expect_ok(f"TUNEAM {freq_khz}")
        if resp and resp.split("\r\n")[-1].startswith("OK"):
            # Firmware reports the inferred AM sub-band in the OK line.
            m = re.search(r"\bOK tuned (\w+) ", resp)
            if m:
                self.state.band = m.group(1)
            self.state.frequency = freq_khz
            print(f"  Tuned {self.state.band} {freq_khz} kHz")

    def tune_step(self, delta_khz: int) -> None:
        new_freq = self.state.frequency + delta_khz
        if self.state.band == "FM":
            self.tune_fm(new_freq)
        else:
            self.tune_am(new_freq)

    def scan_fm(
        self,
        start_khz: int = FM_MIN_FREQ_KHZ,
        end_khz: int = FM_MAX_FREQ_KHZ,
        step_khz: int = FM_STEP_KHZ,
        min_level_db: float = FM_SCAN_MIN_LEVEL_DB,
        raw: bool = False,
    ) -> None:
        start_khz, end_khz, step_khz = _normalize_scan_range(start_khz, end_khz, step_khz)
        self.send_and_wait("STATUS", timeout=1.0)
        saved_band = self.state.band
        saved_freq = self.state.frequency
        total = ((end_khz - start_khz) // step_khz) + 1
        hits: list[dict] = []

        print(
            f"  Scanning FM {start_khz / 1000:.1f}-{end_khz / 1000:.1f} MHz "
            f"step={step_khz} kHz min={min_level_db:.1f} dB"
        )
        try:
            for idx, freq in enumerate(range(start_khz, end_khz + 1, step_khz), start=1):
                tune_resp = self.send_and_wait(f"TUNE {freq}", timeout=1.0)
                if not tune_resp.split("\r\n")[-1].startswith("OK"):
                    print(f"\n  {freq / 1000:.1f} MHz: {tune_resp or 'no tune response'}")
                    continue
                self.state.band = "FM"
                self.state.frequency = freq
                time.sleep(FM_SCAN_SETTLE_SEC)
                quality = self.read_quality(timeout=1.0)
                if quality and quality["level"] >= min_level_db:
                    hits.append(quality)
                if idx == 1 or idx == total or idx % 25 == 0:
                    print(f"\r  {idx}/{total} {freq / 1000:.1f} MHz", end="", flush=True)
        except KeyboardInterrupt:
            print("\n  Scan interrupted")
        finally:
            print()
            if saved_band == "FM":
                self.send_and_wait(f"TUNE {saved_freq}", timeout=1.0)
            else:
                self.send_and_wait(f"BAND {saved_band}", timeout=1.0)
                self.send_and_wait(f"TUNEAM {saved_freq}", timeout=1.0)

        if raw:
            self._print_scan_hits(hits, title="Signal points")
        else:
            self._print_scan_hits(_merge_scan_hits(hits, step_khz), title="Signal candidates")

    def read_quality(self, timeout: float = 1.0) -> dict | None:
        resp = self.send_and_wait("QUALITY", timeout=timeout)
        for line in reversed(resp.split("\r\n")):
            if line.startswith("QUALITY "):
                kv = self._parse_kv(line)
                self._apply_quality_kv(kv)
                return {
                    "freq": self.state.frequency,
                    "level": self.state.level,
                    "snr": self.state.snr,
                    "bw": self.state.bandwidth,
                    "mod": self.state.modulation,
                    "status": self.state.quality_status,
                }
        return None

    def _print_scan_hits(self, hits: list[dict], title: str) -> None:
        if not hits:
            print("  No signal candidates found")
            return
        print(f"  {title}:")
        for hit in hits:
            print(
                f"  {hit['freq'] / 1000:7.2f} MHz  "
                f"level={hit['level']:5.1f} dB  snr={hit['snr']:2d} dB  "
                f"mod={hit['mod']:3d}%  bw={hit['bw']} kHz"
            )

    def seek(self, up: bool, am: bool) -> None:
        direction = "UP" if up else "DOWN"
        cmd = f"{'SEEKAM' if am else 'SEEK'} {direction}"

        # Recover from a previous seek that the firmware still considers active.
        resp = self.send_and_wait(cmd, timeout=2.0)
        if resp.split("\r\n")[-1].startswith("ERROR seek: ESP_ERR_INVALID_STATE"):
            self.send_and_wait("SEEKSTOP", timeout=2.0)
            resp = self.send_and_wait(cmd, timeout=2.0)
        if not resp or not resp.split("\r\n")[-1].startswith("OK"):
            print(f"  {resp or '(no response)'}")
            return

        # Firmware only emits "OK seek=STARTED"; the actual found frequency
        # arrives later as an EV_STATUS frame (if EVENTS is on) or must be
        # polled via STATUS. We wait for the frequency to change or for the
        # firmware's seek task to settle, capped at a sane timeout.
        start_freq = self.state.frequency
        print(f"  Seeking {direction}...")
        found = self._wait_for_seek_result(start_freq, timeout=20.0)
        if found:
            band_label = self.state.band
            if band_label == "FM":
                print(f"  Found: {self.state.frequency / 1000:.1f} MHz")
            else:
                print(f"  Found: {self.state.frequency} kHz ({band_label})")
        else:
            print("  Seek finished (no station reported)")

    def _wait_for_seek_result(self, start_freq: int, timeout: float = 20.0) -> bool:
        """Poll STATUS until the reported frequency changes or seek settles."""
        deadline = time.time() + timeout
        last_freq = start_freq
        # Once the firmware seek task ends, the tuner will report a stable
        # frequency for several consecutive polls. A frequency change by itself
        # is not enough: the task may still be scanning, and a new SEEK would
        # return ESP_ERR_INVALID_STATE.
        stable_polls = 0
        while time.time() < deadline:
            self.send_and_wait("STATUS", timeout=1.0)
            if self.state.frequency == last_freq:
                stable_polls += 1
            else:
                stable_polls = 0
                last_freq = self.state.frequency
            # Heuristic: a stable frequency for ~1s after a change indicates the
            # seek task has finished. Require at least one frequency movement
            # so we don't return immediately on a no-op seek.
            if stable_polls >= 5 and last_freq != start_freq:
                return True
            time.sleep(0.2)
        return self.state.frequency != start_freq

    def seek_stop(self) -> None:
        resp = self._expect_ok("SEEKSTOP")
        if resp and resp.split("\r\n")[-1].startswith("OK"):
            print("  Seek stopped")

    def switch_band(self, band: str) -> None:
        resp = self._expect_ok(f"BAND {band}")
        if resp and resp.split("\r\n")[-1].startswith("OK"):
            self.state.band = band
            m = re.search(r"\bfreq=(\d+)\b", resp)
            if m:
                self.state.frequency = int(m.group(1))
            print(f"  Band: {band}  Freq: {self.state.frequency}")

    def get_status(self) -> None:
        self.send_and_wait("STATUS", timeout=1.0)
        self._print_status()

    def get_quality(self) -> None:
        self.read_quality(timeout=1.0)
        print(
            f"  Level: {self.state.level:.1f} dB  SNR: {self.state.snr} dB  "
            f"BW: {self.state.bandwidth} kHz  USN: {self.state.usn}  "
            f"WAM: {self.state.wam}  Mod: {self.state.modulation}%  "
            f"Offset: {self.state.offset}"
        )

    def get_rds(self) -> None:
        self.send_and_wait("RDSDEC", timeout=1.0)
        self._print_rds()

    def get_ident(self) -> None:
        resp = self.send_and_wait("IDENT", timeout=1.0)
        if resp:
            print(f"  {resp.replace(chr(13), ' ').replace(chr(10), ' | ')}")

    def toggle_mute(self) -> None:
        new = "OFF" if self.state.muted else "ON"
        resp = self._expect_ok(f"MUTE {new}")
        if resp and resp.split("\r\n")[-1].startswith("OK"):
            self.state.muted = not self.state.muted
            print(f"  Mute: {'ON' if self.state.muted else 'OFF'}")

    def volume_change(self, delta: int) -> None:
        new_vol = max(0, min(30, self.state.volume + delta))
        resp = self._expect_ok(f"VOLUME {new_vol}")
        if resp and resp.split("\r\n")[-1].startswith("OK"):
            self.state.volume = new_vol
            print(f"  Volume: {self.state.volume}")

    def toggle_audio(self) -> None:
        new = "OFF" if self.state.audio_on else "ON"
        resp = self._expect_ok(f"AUDIO {new}")
        if resp and resp.split("\r\n")[-1].startswith("OK"):
            self.state.audio_on = not self.state.audio_on
            print(f"  Audio: {'ON' if self.state.audio_on else 'OFF'}")

    def toggle_events(self) -> None:
        new = "OFF" if self.state.events_on else "ON"
        resp = self._expect_ok(f"EVENTS {new}")
        if resp and resp.split("\r\n")[-1].startswith("OK"):
            self.state.events_on = not self.state.events_on
            print(f"  Events: {'ON' if self.state.events_on else 'OFF'}")

    def toggle_power(self) -> None:
        new = "OFF" if self.state.power_on else "ON"
        resp = self._expect_ok(f"POWER {new}")
        if resp and resp.split("\r\n")[-1].startswith("OK"):
            self.state.power_on = not self.state.power_on
            print(f"  Power: {'ON' if self.state.power_on else 'OFF'}")

    def _print_status(self) -> None:
        freq = self.state.frequency
        if self.state.band == "FM":
            freq_str = f"{freq / 1000:.2f} MHz"
        else:
            freq_str = f"{freq} kHz"
        flags = []
        if self.state.tuned:
            flags.append("TUNED")
        if self.state.stereo:
            flags.append("STEREO")
        if self.state.rds_sync:
            flags.append("RDS")
        print(
            f"  {self.state.band} {freq_str}  {' '.join(flags)}  "
            f"Level: {self.state.level:.1f} dB  SNR: {self.state.snr} dB"
        )

    def _print_rds(self) -> None:
        if self.state.ps or self.state.rt:
            print(
                f"  PI:{self.state.pi} PS:\"{self.state.ps}\" PTY:{self.state.pty} "
                f"TP:{int(self.state.tp)} TA:{int(self.state.ta)} MS:{int(self.state.ms)}"
            )
            if self.state.rt:
                print(f"  RT: \"{self.state.rt}\"")
        else:
            print("  No RDS data")

    def close(self) -> None:
        self.running = False
        self.ser.close()
        self._reader_thread.join(timeout=0.5)


def _unquote(value: str) -> str:
    if len(value) >= 2 and value.startswith('"') and value.endswith('"'):
        value = value[1:-1]
    return value.strip()


def _is_response_terminator(line: str) -> bool:
    return any(line.startswith(prefix) for prefix in RESPONSE_TERMINATORS)


def _normalize_scan_range(start_khz: int, end_khz: int, step_khz: int) -> tuple[int, int, int]:
    start_khz = max(FM_MIN_FREQ_KHZ, min(FM_MAX_FREQ_KHZ, start_khz))
    end_khz = max(FM_MIN_FREQ_KHZ, min(FM_MAX_FREQ_KHZ, end_khz))
    if start_khz > end_khz:
        start_khz, end_khz = end_khz, start_khz
    step_khz = max(1, step_khz)
    return start_khz, end_khz, step_khz


def _merge_scan_hits(hits: list[dict], step_khz: int) -> list[dict]:
    if not hits:
        return []
    merged: list[dict] = []
    cluster: list[dict] = [hits[0]]
    max_gap_khz = max(step_khz, FM_STEP_KHZ)

    for hit in hits[1:]:
        if hit["freq"] - cluster[-1]["freq"] <= max_gap_khz:
            cluster.append(hit)
            continue
        merged.append(max(cluster, key=lambda item: (item["level"], item["snr"], item["mod"])))
        cluster = [hit]

    merged.append(max(cluster, key=lambda item: (item["level"], item["snr"], item["mod"])))
    return merged


def is_tef_port(port: list_ports.ListPortInfo) -> bool:
    if port.vid == TEF_USB_VID and port.pid == TEF_USB_PID:
        return True
    fields = [
        port.description,
        port.product,
        port.manufacturer,
        port.hwid,
    ]
    return any(TEF_USB_PRODUCT in value for value in fields if value)


def format_port(port: list_ports.ListPortInfo) -> str:
    label = port.description or port.product or "serial device"
    details = []
    if port.vid is not None and port.pid is not None:
        details.append(f"{port.vid:04X}:{port.pid:04X}")
    if port.serial_number:
        details.append(f"serial={port.serial_number}")
    if port.manufacturer:
        details.append(port.manufacturer)
    suffix = f" ({', '.join(details)})" if details else ""
    return f"{port.device} - {label}{suffix}"


def discover_tef_port() -> str:
    ports = sorted(list_ports.comports(), key=lambda p: p.device)
    matches = [port for port in ports if is_tef_port(port)]

    if len(matches) == 1:
        port = matches[0]
        print(f"Using {format_port(port)}")
        return port.device

    if not matches:
        print("No TEF6686 control serial port found.", file=sys.stderr)
        print("Connect the ESP32-S3 native USB port, not the USB-UART log/flash port.", file=sys.stderr)
        if ports:
            print("\nAvailable serial ports:", file=sys.stderr)
            for port in ports:
                print(f"  {format_port(port)}", file=sys.stderr)
        sys.exit(1)

    print("Multiple TEF6686 control ports found:")
    for idx, port in enumerate(matches, start=1):
        print(f"  {idx}. {format_port(port)}")

    while True:
        choice = input("Select device: ").strip()
        try:
            selected = int(choice)
        except ValueError:
            print("Enter a number from the list.")
            continue
        if 1 <= selected <= len(matches):
            return matches[selected - 1].device
        print("Enter a number from the list.")


def _prompt(msg: str) -> str:
    try:
        return input(msg).strip()
    except EOFError:
        return ""


def interactive(ctrl: TefControl) -> None:
    ctrl.get_status()
    print("\nInteractive mode. ?=help, q=quit\n")

    while True:
        try:
            sys.stdout.write("> ")
            sys.stdout.flush()
            ch = sys.stdin.readline().strip()
            if not ch:
                continue

            lower_ch = ch.lower()
            if lower_ch in ("q", "quit"):
                break
            elif ch == "f":
                ctrl.tune_step(-100)
            elif ch == "F":
                ctrl.tune_step(100)
            elif ch == ",":
                ctrl.tune_step(-1)
            elif ch == ".":
                ctrl.tune_step(1)
            elif ch == "g":
                ctrl.seek(up=False, am=ctrl.state.band != "FM")
            elif ch == "G":
                ctrl.seek(up=True, am=ctrl.state.band != "FM")
            elif ch == "s":
                ctrl.get_status()
            elif ch == "u":
                ctrl.get_quality()
            elif ch == "r":
                ctrl.get_rds()
            elif ch == "i":
                ctrl.get_ident()
            elif lower_ch in ("scanfm", "scan"):
                ctrl.scan_fm()
            elif ch == "m":
                ctrl.toggle_mute()
            elif ch in ("v+", "v-"):
                ctrl.volume_change(1 if ch == "v+" else -1)
            elif ch == "a":
                ctrl.toggle_audio()
            elif ch == "e":
                ctrl.toggle_events()
            elif ch == "P":
                ctrl.toggle_power()
            elif ch == "S":
                ctrl.seek_stop()
            elif ch == "b":
                band = _prompt("  Band [FM/LW/MW/SW]: ").upper()
                if band:
                    ctrl.switch_band(band)
            elif ch == "t":
                arg = _prompt("  Frequency (kHz): ")
                if arg.isdigit():
                    if ctrl.state.band == "FM":
                        ctrl.tune_fm(int(arg))
                    else:
                        ctrl.tune_am(int(arg))
                else:
                    print("  Invalid frequency")
            elif ch == "?":
                print(__doc__)
            else:
                # Pass through raw command
                resp = ctrl.send_and_wait(ch)
                if resp:
                    print(f"  {resp}")
        except KeyboardInterrupt:
            print()
            break
        except EOFError:
            break


def main():
    parser = argparse.ArgumentParser(description="TEF6686 Headless Tuner Control")
    parser.add_argument("port", nargs="?", help="Serial port (auto-detected when omitted)")
    parser.add_argument("-b", "--baud", type=int, default=115200, help="Baud rate")
    parser.add_argument("-c", "--command", help="Send single command and exit")
    parser.add_argument("--scan-fm", action="store_true", help="Scan FM band and list signal candidates")
    parser.add_argument("--scan-start", type=int, default=FM_MIN_FREQ_KHZ, help="FM scan start frequency in kHz")
    parser.add_argument("--scan-end", type=int, default=FM_MAX_FREQ_KHZ, help="FM scan end frequency in kHz")
    parser.add_argument("--scan-step", type=int, default=FM_STEP_KHZ, help="FM scan step in kHz")
    parser.add_argument("--scan-min-level", type=float, default=FM_SCAN_MIN_LEVEL_DB, help="Minimum signal level in dB")
    parser.add_argument("--scan-raw", action="store_true", help="Print every scan point above the threshold")
    args = parser.parse_args()

    port = args.port or discover_tef_port()
    ctrl = TefControl(port, args.baud)

    try:
        if args.command:
            resp = ctrl.send_and_wait(args.command)
            print(resp)
        elif args.scan_fm:
            ctrl.scan_fm(
                start_khz=args.scan_start,
                end_khz=args.scan_end,
                step_khz=args.scan_step,
                min_level_db=args.scan_min_level,
                raw=args.scan_raw,
            )
        else:
            interactive(ctrl)
    finally:
        ctrl.close()


if __name__ == "__main__":
    main()
