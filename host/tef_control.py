#!/usr/bin/env python3
"""
TEF6686 Headless Tuner - USB CDC Host Control CLI

Talks to the firmware over USB CDC in two explicit modes:

1. CDC management mode before the XDR handshake. Use this for project-specific
   commands such as Wi-Fi, Web Admin password, audio profile, and config reset.
2. XDR-GTK mode after the "x" handshake. Use this for tuner control compatible
   with kkonradpl/TEF6686_ESP32, kkonradpl/FM-DX-Tuner, and fm-dx-webserver.

Usage:
    python tef_control.py --list-ports
    python tef_control.py --cdc
    python tef_control.py --xdr
    python tef_control.py /dev/ttyACM0 --cdc
    python tef_control.py COM3 --xdr
    python tef_control.py --mgmt-command 'WF,ssid,password'
    python tef_control.py --scan-fm

CDC management commands:
    WI                    Show Wi-Fi state
    WE,<0|1|2>            Persist Wi-Fi state: off, normal, modem sleep
    WM,<AP|APSTA>         Persist and switch Wi-Fi operating mode
    VI                    Show firmware, board, chip, flash, PSRAM, TEF info
    WF,<ssid>,<password>  Validate and save Wi-Fi STA credentials
    WC                    Clear Wi-Fi STA credentials
    PI / PR               Show / reset Web Admin password state
    AI / AS,<profile>     Show / set audio input profile
    TI / TS,<0|1|2|3>     Show / set TEF crystal config
    SI / SR               Show / reset app tuner/device settings (new firmware)
    xdr                   Switch this CLI session into XDR mode
    ports                 List serial ports
    ?                     Help
    q                     Quit

XDR interactive commands:
    f/F       Tune down/up 100 kHz (FM)
    ,/.       Tune down/up 1 kHz (current band)
    g/G       Seek down/up (current band)
    S         Seek stop
    s         Show status
    u         Show signal quality (last S frame)
    r         Show RDS (PI + last B/C/D blocks)
    i         Show negotiated settings (B/G/A/F/W/D/Z)
    m         Toggle mute (Y0 / Y<last>)
    v +/-     Volume up/down (Y0-255)
    b         Switch band: FM/AM (M0 / M1)
    t         Tune to <freq_khz> (prompt; FM if >=64000)
    e         Toggle event display
    scanfm    Scan FM band and list signal candidates
    ?         Help
    q         Quit (sends X)
    Ctrl+C    Quit

Any other input in CDC mode is sent as a pre-handshake management line. Any
other input in XDR mode is sent verbatim as a raw XDR-GTK line.
"""

import sys
import time
import threading
import argparse
import queue
import re
import functools
import http.server
import webbrowser
from dataclasses import dataclass
from pathlib import Path

try:
    import serial
    from serial import SerialException
    from serial.tools import list_ports
except ImportError:
    print("pyserial required: pip install pyserial")
    sys.exit(1)

TEF_USB_VID = 0x1209
TEF_USB_PID = 0x6687
TEF_USB_PRODUCT = "TEF668X Headless USB Tuner"

FM_MIN_FREQ_KHZ = 76000
FM_MAX_FREQ_KHZ = 108000
FM_STEP_KHZ = 100
FM_SCAN_MIN_PEAK_LEVEL_DB = 55.0
FM_SCAN_MIN_PROMINENCE_DB = 6.0
FM_SCAN_MIN_SEPARATION_KHZ = 300

# Volume mapping mirrors firmware: Y0=mute, Y1-255 -> internal 1-30.
VOLUME_MAX = 255

# The web-tuner UI is pure static files. The browser talks to the tuner over
# WebSerial directly; this process only serves the files, never the serial port.
WEB_TUNER_DIR = Path(__file__).resolve().parent / "web-tuner"
WEB_TUNER_PORT = 8080
WEB_TUNER_RETRY_PORTS = (8080, 8081, 8090, 8000, 0)  # 0 = let the OS pick


@dataclass
class TunerState:
    band: int = 0                    # 0=FM, 1=AM (M frame)
    frequency: int = 87500           # kHz (T frame)
    stereo_mode: int = 0             # B frame: 0=auto-stereo, 1=mono, 2=MPX
    agc: int = 0                     # A frame
    deemphasis: int = 0              # D frame: 0=50us, 1=75us, 2=off
    bandwidth_hz: int = 0            # W frame
    filter_code: int = 0             # F frame
    eq_ims: int = 0                  # G frame (2-digit packed)
    antenna: int = 0                 # Z frame
    volume: int = 100                # Y frame (0-255)
    squelch: int = -1                # Q frame (-1 = off)
    # Live signal (S frame, ~15Hz)
    stereo_flag: str = "m"           # s/S/m/M
    level_db: float = 0.0
    wam: int = 0
    usn: int = 0
    bw_khz: int = 0
    status_seq: int = 0
    # RDS (P + R frames, FM only)
    pi: int = 0
    rds_b: int = 0
    rds_c: int = 0
    rds_d: int = 0
    rds_err: int = 0
    # Seek state
    seeking: bool = False
    # Internal: a list of recent async frames for the `e` toggle
    events_enabled: bool = False


@dataclass
class ScanReading:
    freq_khz: int
    level_db: float
    wam: int
    usn: int
    stereo_flag: str


@dataclass
class ScanCandidate:
    freq_khz: int
    level_db: float
    prominence_db: float
    wam: int
    usn: int
    stereo_flag: str


class XDRSerialClient:
    """XDR-GTK serial client over USB CDC."""

    def __init__(self, port: str, baud: int = 115200):
        self.ser = serial.Serial(port, baud, timeout=0.1)
        self.state = TunerState()
        self.running = True
        self.serial_error: str | None = None
        self.lock = threading.Lock()
        self.responses: queue.Queue[str] = queue.Queue()
        self._reader = threading.Thread(target=self._reader_loop, daemon=True)
        self._reader.start()
        # Send handshake. Firmware replies with OK and initial tuner state.
        self._write_line("x")
        # Give the reader time to consume the dump.
        time.sleep(0.4)
        self._drain_responses()

    # ---- low-level IO ----

    def _write_line(self, line: str) -> None:
        if not self.running:
            raise SerialException(self.serial_error or "serial connection is closed")
        with self.lock:
            try:
                self.ser.write((line + "\n").encode())
            except SerialException as exc:
                self.serial_error = str(exc)
                self.running = False
                raise

    def _drain_responses(self) -> None:
        while True:
            try:
                self.responses.get_nowait()
            except queue.Empty:
                break

    def _reader_loop(self) -> None:
        buf = ""
        while self.running:
            try:
                data = self.ser.read(256).decode(errors="replace")
                if not data:
                    continue
                buf += data
                while "\n" in buf:
                    line, buf = buf.split("\n", 1)
                    line = line.rstrip("\r").strip()
                    if not line:
                        continue
                    self._handle_line(line)
                    self.responses.put(line)
            except SerialException as exc:
                if self.running:
                    self.serial_error = str(exc)
                    print(f"\nSerial connection lost: {exc}", file=sys.stderr)
                    self.running = False
                break
            except Exception as exc:
                if self.running:
                    print(f"\nReader error: {exc}", file=sys.stderr)

    # ---- protocol parsing ----

    def _handle_line(self, line: str) -> None:
        if not line:
            return
        cmd = line[0]
        rest = line[1:]

        if cmd == "o":
            # o<users>,<guests> — handshake ack
            return
        if cmd == "S" and len(rest) >= 1 and rest[0] in ("s", "S", "m", "M"):
            # S<flag><level>,<wam>,<usn>,<bw>
            self.state.stereo_flag = rest[0]
            payload = rest[1:]
            parts = payload.split(",")
            try:
                self.state.level_db = float(parts[0]) if parts else 0.0
                self.state.wam = int(parts[1]) if len(parts) > 1 else 0
                self.state.usn = int(parts[2]) if len(parts) > 2 else 0
                self.state.bw_khz = int(parts[3]) if len(parts) > 3 else 0
                self.state.status_seq += 1
            except (ValueError, IndexError):
                pass
            if self.state.events_enabled:
                print(f"\r  {line}")
                sys.stdout.write("> ")
                sys.stdout.flush()
            return
        if cmd == "P":
            try:
                self.state.pi = int(rest, 16)
            except ValueError:
                pass
            return
        if cmd == "R":
            # R<BBBB><CCCC><DDDD><EE>  (14 hex chars, PI sent separately via P)
            try:
                self.state.rds_b = int(rest[0:4], 16)
                self.state.rds_c = int(rest[4:8], 16)
                self.state.rds_d = int(rest[8:12], 16)
                self.state.rds_err = int(rest[12:14], 16)
            except (ValueError, IndexError):
                pass
            if self.state.events_enabled:
                print(f"\r  {line}")
                sys.stdout.write("> ")
                sys.stdout.flush()
            return
        if cmd == "T":
            try:
                self.state.frequency = int(rest.split(",", 1)[0])
                if self.state.frequency >= 64000:
                    self.state.band = 0
                elif self.state.frequency > 0:
                    self.state.band = 1
            except ValueError:
                pass
            return
        if cmd == "M":
            try:
                self.state.band = int(rest)
            except ValueError:
                pass
            return
        if cmd == "B":
            try: self.state.stereo_mode = int(rest)
            except ValueError: pass
            return
        if cmd == "A":
            try: self.state.agc = int(rest)
            except ValueError: pass
            return
        if cmd == "D":
            try: self.state.deemphasis = int(rest)
            except ValueError: pass
            return
        if cmd == "W":
            try: self.state.bandwidth_hz = int(rest)
            except ValueError: pass
            return
        if cmd == "F":
            try: self.state.filter_code = int(rest)
            except ValueError: pass
            return
        if cmd == "G":
            try: self.state.eq_ims = int(rest)
            except ValueError: pass
            return
        if cmd == "Z":
            try: self.state.antenna = int(rest)
            except ValueError: pass
            return
        if cmd == "Y":
            try: self.state.volume = int(rest)
            except ValueError: pass
            return
        if cmd == "Q":
            try: self.state.squelch = int(rest)
            except ValueError: pass
            return
        if cmd == "C":
            # C0 (idle) / C1 (CW seek) / C2 (CCW seek)
            if rest == "0":
                self.state.seeking = False
            elif rest in ("1", "2"):
                self.state.seeking = True
            return
        # Other frames (U scan dump, ! events, etc.) — fall through, no state.
        if self.state.events_enabled:
            print(f"\r  {line}")
            sys.stdout.write("> ")
            sys.stdout.flush()

    # ---- high-level commands ----

    def tune(self, freq_khz: int) -> None:
        """Tune by kHz. FM if freq in 64000-108000, AM if 144-27000."""
        if not (64000 <= freq_khz <= 108000 or 144 <= freq_khz <= 27000):
            print(f"  Frequency out of range: {freq_khz}")
            return
        self._write_line(f"T{freq_khz}")
        # Firmware echoes T<freq> or T<freq>,<step>; state updates via reader.

    def seek(self, direction: int) -> None:
        """direction: 1=up(CW), 2=down(CCW)."""
        self._write_line(f"C{direction}")
        self.state.seeking = True

    def seek_stop(self) -> None:
        self._write_line("C0")
        self.state.seeking = False

    def set_volume(self, vol: int) -> None:
        vol = max(0, min(VOLUME_MAX, vol))
        self._write_line(f"Y{vol}")

    def toggle_mute(self) -> None:
        if self.state.volume == 0:
            self.set_volume(100)
        else:
            self._write_line("Y0")

    def set_band(self, band: int) -> None:
        """0=FM, 1=AM."""
        self._write_line(f"M{band}")

    def set_stereo_mode(self, mode: int) -> None:
        self._write_line(f"B{mode}")

    def set_filter(self, code: int) -> None:
        self._write_line(f"F{code}")

    def set_bandwidth_hz(self, hz: int) -> None:
        self._write_line(f"W{hz}")

    def set_squelch(self, db: int) -> None:
        self._write_line(f"Q{db}")

    def read_version_info(self) -> str | None:
        self._drain_responses()
        self._write_line("V?")
        deadline = time.time() + 1.0
        while time.time() < deadline:
            try:
                line = self.responses.get(timeout=0.1)
            except queue.Empty:
                continue
            if line.startswith("VER "):
                return line[4:]
        return None

    def read_tef_debug(self) -> str | None:
        self._drain_responses()
        self._write_line("VQ")
        deadline = time.time() + 1.0
        while time.time() < deadline:
            try:
                line = self.responses.get(timeout=0.1)
            except queue.Empty:
                continue
            if line.startswith("DBG "):
                return line[4:]
        return None

    def disconnect(self) -> None:
        self._write_line("X")

    def toggle_events(self) -> None:
        self.state.events_enabled = not self.state.events_enabled
        print(f"  Events: {'ON' if self.state.events_enabled else 'OFF'}")

    # ---- scan ----

    def scan_fm(self, start_khz: int = FM_MIN_FREQ_KHZ,
                end_khz: int = FM_MAX_FREQ_KHZ,
                step_khz: int = FM_STEP_KHZ,
                min_peak_db: float = FM_SCAN_MIN_PEAK_LEVEL_DB,
                min_prominence_db: float = FM_SCAN_MIN_PROMINENCE_DB,
                min_separation_khz: int = FM_SCAN_MIN_SEPARATION_KHZ) -> list[ScanCandidate]:
        """Tune through FM band and return local signal peaks."""
        readings: list[ScanReading] = []
        print(f"  Scanning {start_khz/1000:.1f}-{end_khz/1000:.1f} MHz "
              f"step {step_khz} kHz, peak >= {min_peak_db:.1f} dB, "
              f"prominence >= {min_prominence_db:.1f} dB")
        for freq in range(start_khz, end_khz + 1, step_khz):
            if not self.running:
                raise SerialException(self.serial_error or "serial connection lost")
            status_seq = self.state.status_seq
            self.tune(freq)
            if not self._wait_for_status_update(status_seq, timeout=0.6):
                raise TimeoutError(f"timed out waiting for signal status at {freq} kHz")
            s = self.state
            level = s.level_db
            readings.append(ScanReading(freq, level, s.wam, s.usn, s.stereo_flag))
            bar = "#" * max(0, int((level + 30) / 2))
            print(f"\r  {freq/1000:7.2f} MHz  {level:6.1f} dB  {bar:<30}", end="")
            sys.stdout.flush()
        print()
        return self._find_scan_candidates(readings, min_peak_db,
                                          min_prominence_db,
                                          min_separation_khz)

    def _wait_for_status_update(self, previous_seq: int, timeout: float) -> bool:
        deadline = time.time() + timeout
        while time.time() < deadline:
            if not self.running:
                raise SerialException(self.serial_error or "serial connection lost")
            if self.state.status_seq > previous_seq:
                return True
            time.sleep(0.02)
        return False

    @staticmethod
    def _find_scan_candidates(readings: list[ScanReading],
                              min_peak_db: float,
                              min_prominence_db: float,
                              min_separation_khz: int) -> list[ScanCandidate]:
        peaks: list[ScanCandidate] = []
        for i in range(1, len(readings) - 1):
            prev = readings[i - 1]
            cur = readings[i]
            nxt = readings[i + 1]
            shoulder = max(prev.level_db, nxt.level_db)
            prominence = cur.level_db - shoulder
            if cur.level_db < min_peak_db:
                continue
            if cur.level_db < prev.level_db or cur.level_db < nxt.level_db:
                continue
            if prominence < min_prominence_db:
                continue
            peaks.append(ScanCandidate(cur.freq_khz, cur.level_db, prominence,
                                       cur.wam, cur.usn, cur.stereo_flag))

        merged: list[ScanCandidate] = []
        for peak in peaks:
            if merged and peak.freq_khz - merged[-1].freq_khz <= min_separation_khz:
                if peak.level_db > merged[-1].level_db:
                    merged[-1] = peak
            else:
                merged.append(peak)
        return merged

    # ---- status display ----

    def show_status(self) -> None:
        s = self.state
        band_name = "FM" if s.band == 0 else "AM"
        freq_str = (f"{s.frequency/1000:.2f} MHz"
                    if s.band == 0 else f"{s.frequency} kHz")
        flags = []
        if s.stereo_flag in ("s", "S"):
            flags.append("STEREO")
        if s.pi:
            flags.append(f"PI={s.pi:04X}")
        if s.seeking:
            flags.append("SEEKING")
        flag_str = "  ".join(flags) if flags else "-"
        print(f"  {band_name} {freq_str}  Level: {s.level_db:.1f} dB  "
              f"USN: {s.usn}  WAM: {s.wam}  BW: {s.bw_khz} kHz  {flag_str}")

    def show_quality(self) -> None:
        s = self.state
        print(f"  Level: {s.level_db:.1f} dB  USN: {s.usn}  WAM: {s.wam}  "
              f"BW: {s.bw_khz} kHz  Stereo: {s.stereo_flag}")

    def show_rds(self) -> None:
        s = self.state
        if s.pi or s.rds_b:
            print(f"  PI:{s.pi:04X}  B:{s.rds_b:04X}  C:{s.rds_c:04X}  "
                  f"D:{s.rds_d:04X}  err:{s.rds_err:02X}")
        else:
            print("  No RDS data")

    def show_settings(self) -> None:
        s = self.state
        band_name = "FM" if s.band == 0 else "AM"
        stereo_name = {0: "auto-stereo", 1: "forced-mono", 2: "MPX"}.get(s.stereo_mode, "?")
        deemp_name = {0: "50us", 1: "75us", 2: "off"}.get(s.deemphasis, "?")
        print(f"  Band: {band_name}  Freq: {s.frequency} kHz")
        print(f"  Stereo: {stereo_name}  AGC: {s.agc}  Antenna: {s.antenna}")
        print(f"  Filter: {s.filter_code}  Bandwidth: {s.bandwidth_hz} Hz")
        print(f"  De-emphasis: {deemp_name}  EQ/iMS: {s.eq_ims:02d}")
        print(f"  Volume: {s.volume}  Squelch: {s.squelch} dB")

    def close(self) -> None:
        self.running = False
        try:
            self.ser.close()
        except Exception:
            pass
        self._reader.join(timeout=0.5)


def send_prehandshake_commands(port: str, baud: int, commands: list[str],
                               timeout: float = 1.0,
                               close_existing_xdr: bool = True) -> list[tuple[str, list[str]]]:
    results: list[tuple[str, list[str]]] = []
    try:
        with serial.Serial(port, baud, timeout=0.2) as ser:
            time.sleep(0.2)
            ser.reset_input_buffer()
            command_list = ["X", *commands] if close_existing_xdr else commands
            for command in command_list:
                ser.write((command + "\n").encode())
                ser.flush()
                deadline = time.time() + timeout
                lines: list[str] = []
                while time.time() < deadline:
                    raw = ser.readline()
                    if not raw:
                        continue
                    line = raw.decode(errors="replace").strip()
                    if not line:
                        continue
                    lines.append(line)
                    if line.startswith(command) or command == "X":
                        break
                if command != "X" or not close_existing_xdr:
                    results.append((command, lines))
    except SerialException as exc:
        raise SerialException(f"{port}: {exc}") from exc
    return results


def reset_persistent_config(port: str, baud: int) -> None:
    commands = ["PR", "AS,", "TS,", "SR", "WC"]
    results = send_prehandshake_commands(port, baud, commands)
    for command, lines in results:
        if lines:
            print(f"{command}: {lines[-1]}")
        elif command == "SR":
            print("SR: no response (current firmware may not support app-settings reset yet)")
        else:
            print(f"{command}: no response")


# ---- port discovery ----

def is_tef_port(port) -> bool:
    if port.vid == TEF_USB_VID and port.pid == TEF_USB_PID:
        return True
    fields = [port.description, port.product, port.manufacturer, port.hwid]
    return any(TEF_USB_PRODUCT in value for value in fields if value)


def format_port(port) -> str:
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


def print_port_guidance(ports, stream=sys.stderr) -> None:
    if ports:
        print("\nAvailable serial ports:", file=stream)
        for p in ports:
            marker = "  *" if is_tef_port(p) else "   "
            print(f"{marker} {format_port(p)}", file=stream)
    else:
        print("\nNo serial ports found.", file=stream)

    print("\nExamples:", file=stream)
    print("  python host/tef_control.py /dev/cu.usbmodem123456781", file=stream)
    print("  python host/tef_control.py --list-ports", file=stream)
    print("  python host/tef_control.py /dev/cu.usbmodem123456781 --reset-config", file=stream)


def list_serial_ports() -> None:
    ports = sorted(list_ports.comports(), key=lambda p: p.device)
    print_port_guidance(ports, stream=sys.stdout)


def print_cdc_help() -> None:
    print("""CDC management mode, before XDR handshake.

Commands:
  WI                    Show Wi-Fi state
  WE,<0|1|2>            Persist Wi-Fi state: off, normal, modem sleep
  WM,<AP|APSTA>         Persist and switch Wi-Fi operating mode
  VI                    Show firmware, board, chip, flash, PSRAM, TEF info
  WF,<ssid>,<password>  Validate and save Wi-Fi STA credentials
  WC                    Clear Wi-Fi STA credentials
  PI / PR               Show / reset Web Admin password state
  AI / AS,<profile>     Show / set audio input profile
  AS,                   Clear saved audio profile
  TI / TS,<0|1|2|3>     Show / set TEF crystal config
  TS,                   Clear saved TEF crystal config
  SI / SR               Show / reset app tuner/device settings
  reset                 Run PR, AS,, TS,, SR, WC
  ports                 List serial ports
  xdr                   Switch to XDR mode
  q                     Quit
""")


def discover_tef_port() -> str:
    ports = sorted(list_ports.comports(), key=lambda p: p.device)
    matches = [p for p in ports if is_tef_port(p)]

    if len(matches) == 1:
        port = matches[0]
        print(f"Using {format_port(port)}")
        return port.device

    if not matches:
        print("No TEF6686 control serial port found.", file=sys.stderr)
        print("Connect the ESP32-S3 native USB port, not the USB-UART log/flash port.", file=sys.stderr)
        print_port_guidance(ports)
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


# ---- interactive REPL ----

def _prompt(msg: str) -> str:
    try:
        return input(msg).strip()
    except EOFError:
        return ""


def interactive_cdc(port: str, baud: int) -> None:
    print("CDC management mode. It does not send the XDR 'x' handshake.")
    print("Use --xdr or type 'xdr' here for XDR tuner control. ?=help, q=quit\n")

    while True:
        try:
            sys.stdout.write("cdc> ")
            sys.stdout.flush()
            line = sys.stdin.readline().strip()
            if not line:
                continue
            if line in ("q", "quit", "exit"):
                break
            if line == "?":
                print_cdc_help()
                continue
            if line == "ports":
                list_serial_ports()
                continue
            if line == "reset":
                reset_persistent_config(port, baud)
                continue
            if line == "xdr":
                cli = XDRSerialClient(port, baud)
                try:
                    interactive_xdr(cli)
                finally:
                    cli.close()
                print("Back to CDC management mode.\n")
                continue

            try:
                results = send_prehandshake_commands(port, baud, [line])
            except SerialException as exc:
                print(f"CDC command failed: {exc}", file=sys.stderr)
                print("Close other serial clients or retry after the device re-enumerates.", file=sys.stderr)
                continue
            for command, lines in results:
                if lines:
                    print("\n".join(lines))
                else:
                    print(f"{command}: no response")
        except KeyboardInterrupt:
            print()
            break
        except EOFError:
            break


def interactive_xdr(cli: XDRSerialClient) -> None:
    cli.show_status()
    print("\nXDR mode. The CLI has sent the 'x' handshake. ?=help, q=quit\n")

    while True:
        try:
            sys.stdout.write("> ")
            sys.stdout.flush()
            ch = sys.stdin.readline().strip()
            if not ch:
                continue

            if ch in ("q", "quit"):
                cli.disconnect()
                break
            if ch == "f":
                cli.tune(cli.state.frequency - 100)
            elif ch == "F":
                cli.tune(cli.state.frequency + 100)
            elif ch == ",":
                cli.tune(cli.state.frequency - 1)
            elif ch == ".":
                cli.tune(cli.state.frequency + 1)
            elif ch == "g":
                cli.seek(2)
            elif ch == "G":
                cli.seek(1)
            elif ch == "S":
                cli.seek_stop()
            elif ch == "s":
                time.sleep(0.1)
                cli.show_status()
            elif ch == "u":
                cli.show_quality()
            elif ch == "r":
                cli.show_rds()
            elif ch == "i":
                cli.show_settings()
            elif ch == "m":
                cli.toggle_mute()
            elif ch == "v+":
                cli.set_volume(cli.state.volume + 8)
            elif ch == "v-":
                cli.set_volume(cli.state.volume - 8)
            elif ch == "b":
                arg = _prompt("  Band [0=FM/1=AM]: ")
                if arg in ("0", "1"):
                    cli.set_band(int(arg))
            elif ch == "t":
                arg = _prompt("  Frequency (kHz): ")
                if arg.isdigit():
                    cli.tune(int(arg))
            elif ch == "e":
                cli.toggle_events()
            elif ch == "scanfm":
                results = cli.scan_fm()
                if results:
                    print(f"\n  {len(results)} candidates:")
                    for freq, level in results:
                        print(f"    {freq/1000:7.2f} MHz  {level:6.1f} dB")
                else:
                    print("\n  No stations above threshold")
            elif ch == "?":
                print(__doc__)
            else:
                # Pass through raw XDR-GTK line
                cli._write_line(ch)
        except KeyboardInterrupt:
            print()
            break
        except EOFError:
            break


def serve_web_tuner(preferred_port: int) -> None:
    """Serve the web-tuner static UI and open it in the default browser.

    WebSerial requires a secure context (https or localhost), so the page
    cannot be opened via file://. This serves host/web-tuner/ over localhost.
    The browser then connects to the tuner directly over WebSerial; this
    process never touches the serial port.
    """
    if not WEB_TUNER_DIR.is_dir():
        print(f"web-tuner UI not found at {WEB_TUNER_DIR}", file=sys.stderr)
        sys.exit(1)

    handler = functools.partial(WebTunerHandler, directory=str(WEB_TUNER_DIR))

    # If the caller pinned a port, only try that one. Otherwise walk the
    # retry list, with 0 meaning "let the OS pick a free port".
    if preferred_port:
        candidates = [preferred_port]
    else:
        candidates = list(WEB_TUNER_RETRY_PORTS)

    httpd = None
    bound_port = None
    for port in candidates:
        try:
            httpd = http.server.ThreadingHTTPServer(("127.0.0.1", port), handler)
            bound_port = httpd.server_address[1]  # 0 -> actual port chosen by OS
            break
        except OSError:
            # Port in use (or permission denied on a privileged port) — try next.
            continue
    if httpd is None:
        tried = preferred_port if preferred_port else WEB_TUNER_RETRY_PORTS
        print(f"Could not bind port {tried}. Pass --web-port or free a port.",
              file=sys.stderr)
        sys.exit(1)

    server_thread = threading.Thread(target=httpd.serve_forever, daemon=True)
    server_thread.start()

    url = f"http://localhost:{bound_port}/"
    print(f"Serving web-tuner at {url}")
    print("The browser connects to the tuner over WebSerial; this process "
          "only serves files.")
    print("Ctrl-C to quit.\n")
    try:
        webbrowser.open(url)
    except Exception:
        pass  # Opening the browser is best-effort; the URL is printed above.

    try:
        while True:
            time.sleep(3600)
    except KeyboardInterrupt:
        print("\nStopping web-tuner server.")
        httpd.shutdown()


class WebTunerHandler(http.server.SimpleHTTPRequestHandler):
    """Static file handler for web-tuner. Quiet logs; localhost only."""

    def log_message(self, fmt, *args):
        pass  # Silence default request logging to keep the console clean.


def main():
    parser = argparse.ArgumentParser(description="TEF6686 USB CDC / XDR-GTK Control")
    parser.add_argument("port", nargs="?", help="Serial port (auto-detected when omitted)")
    parser.add_argument("-b", "--baud", type=int, default=115200, help="Baud rate")
    parser.add_argument("-c", "--command", help="Send single XDR-GTK command and exit")
    parser.add_argument("--xdr", action="store_true", help="Start interactive XDR-GTK mode")
    parser.add_argument("--cdc", action="store_true", help="Start interactive CDC management mode")
    parser.add_argument("--scan-fm", action="store_true", help="Scan FM band and exit")
    parser.add_argument("--scan-min-peak", type=float, default=FM_SCAN_MIN_PEAK_LEVEL_DB,
                        help="Minimum local peak level in dB for --scan-fm")
    parser.add_argument("--scan-prominence", type=float, default=FM_SCAN_MIN_PROMINENCE_DB,
                        help="Minimum local peak prominence in dB for --scan-fm")
    parser.add_argument("--scan-separation", type=int, default=FM_SCAN_MIN_SEPARATION_KHZ,
                        help="Minimum spacing in kHz between --scan-fm candidates")
    parser.add_argument("--version-info", action="store_true", help="Read firmware version/build info and exit")
    parser.add_argument("--tef-debug", action="store_true", help="Read raw TEF status/debug words and exit")
    parser.add_argument("--mgmt-command", help="Send one pre-handshake CDC management command and exit")
    parser.add_argument("--reset-config", action="store_true",
                        help="Reset persisted Web/Admin, audio, TEF, app, and Wi-Fi config")
    parser.add_argument("--list-ports", action="store_true", help="List serial ports and exit")
    parser.add_argument("--web", action="store_true",
                        help="Serve the web-tuner UI over localhost and open it in the browser. "
                             "No serial port is opened; the browser uses WebSerial directly.")
    parser.add_argument("--web-port", type=int, default=WEB_TUNER_PORT,
                        help=f"Port for --web (default {WEB_TUNER_PORT}; 0 = auto)")
    args = parser.parse_args()

    if args.list_ports:
        list_serial_ports()
        return

    if args.web:
        serve_web_tuner(args.web_port)
        return

    port = args.port or discover_tef_port()

    if args.reset_config:
        reset_persistent_config(port, args.baud)
        return

    if args.mgmt_command:
        for command, lines in send_prehandshake_commands(port, args.baud, [args.mgmt_command]):
            if lines:
                print("\n".join(lines))
            else:
                print(f"{command}: no response")
        return

    if args.cdc or not (args.xdr or args.scan_fm or args.version_info or args.tef_debug or args.command):
        interactive_cdc(port, args.baud)
        return

    cli = XDRSerialClient(port, args.baud)

    try:
        if args.scan_fm:
            try:
                results = cli.scan_fm(min_peak_db=args.scan_min_peak,
                                      min_prominence_db=args.scan_prominence,
                                      min_separation_khz=args.scan_separation)
            except (SerialException, TimeoutError) as exc:
                print(f"\nScan aborted: {exc}", file=sys.stderr)
                sys.exit(1)
            if results:
                print(f"\n{len(results)} candidates:")
                for item in results:
                    stereo = " stereo" if item.stereo_flag in ("s", "S") else ""
                    print(f"  {item.freq_khz/1000:7.2f} MHz  "
                          f"{item.level_db:6.1f} dB  "
                          f"peak +{item.prominence_db:.1f} dB  "
                          f"USN:{item.usn} WAM:{item.wam}{stereo}")
            else:
                print("\nNo local signal peaks found")
        elif args.version_info:
            try:
                info = cli.read_version_info()
            except SerialException as exc:
                print(f"Version read failed: {exc}", file=sys.stderr)
                sys.exit(1)
            if info:
                print(f"Firmware: {info}")
            else:
                print("Firmware version info unavailable")
        elif args.tef_debug:
            try:
                info = cli.read_tef_debug()
            except SerialException as exc:
                print(f"TEF debug read failed: {exc}", file=sys.stderr)
                sys.exit(1)
            if info:
                print(f"TEF debug: {info}")
            else:
                print("TEF debug info unavailable")
        elif args.command:
            try:
                cli._write_line(args.command)
            except SerialException as exc:
                print(f"Command failed: {exc}", file=sys.stderr)
                sys.exit(1)
            time.sleep(0.3)
        else:
            interactive_xdr(cli)
    finally:
        cli.close()


if __name__ == "__main__":
    main()
