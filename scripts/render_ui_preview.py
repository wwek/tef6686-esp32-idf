#!/usr/bin/env python3
"""Zero-hardware host pixel preview generator for the 320x240 UI profile.

Compiles and runs the real Layer 3/4 C sources (ui_gfx.c, ui_storage.c,
ui_presenter.c, ui_layout_320x240.c) on the host, then encodes 5 sharp
nearest-neighbor scaled PNGs plus a framed overview contact sheet
(`dp666_ui_overview.png`) using Python standard library only (zero Pillow/PIL
or external dependencies).
"""

import argparse
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path

SCENES = [
    ("01_fm_main_rds", "01 FM MAIN / RDS + ECC + PEAK"),
    ("02_sw_dx_main", "02 SW 31M DX CARD + MEM #04"),
    ("03_presets_mem", "03 MEMORY PRESETS (16 SLOTS)"),
    ("04_spectrum_scan", "04 SPECTRUM SCAN + AXIS + MEM"),
    ("05_settings_menu", "05 SETTINGS MENU + DESCENDERS"),
]

# Compact 5x7 uppercase bitmap font for overview labels (ASCII subset)
MINI_FONT = {
    " ": (0x00, 0x00, 0x00, 0x00, 0x00),
    "#": (0x14, 0x7F, 0x14, 0x7F, 0x14),
    "(": (0x00, 0x1C, 0x22, 0x41, 0x00),
    ")": (0x00, 0x41, 0x22, 0x1C, 0x00),
    "+": (0x08, 0x08, 0x3E, 0x08, 0x08),
    "-": (0x08, 0x08, 0x08, 0x08, 0x08),
    ".": (0x00, 0x60, 0x60, 0x00, 0x00),
    "/": (0x20, 0x10, 0x08, 0x04, 0x02),
    ":": (0x00, 0x36, 0x36, 0x00, 0x00),
    "0": (0x3E, 0x51, 0x49, 0x45, 0x3E),
    "1": (0x00, 0x42, 0x7F, 0x40, 0x00),
    "2": (0x42, 0x61, 0x51, 0x49, 0x46),
    "3": (0x21, 0x41, 0x45, 0x4B, 0x31),
    "4": (0x18, 0x14, 0x12, 0x7F, 0x10),
    "5": (0x27, 0x45, 0x45, 0x45, 0x39),
    "6": (0x3C, 0x4A, 0x49, 0x49, 0x30),
    "7": (0x01, 0x71, 0x09, 0x05, 0x03),
    "8": (0x36, 0x49, 0x49, 0x49, 0x36),
    "9": (0x06, 0x49, 0x49, 0x29, 0x1E),
    "A": (0x7E, 0x11, 0x11, 0x11, 0x7E),
    "B": (0x7F, 0x49, 0x49, 0x49, 0x36),
    "C": (0x3E, 0x41, 0x41, 0x41, 0x22),
    "D": (0x7F, 0x41, 0x41, 0x22, 0x1C),
    "E": (0x7F, 0x49, 0x49, 0x49, 0x41),
    "F": (0x7F, 0x09, 0x09, 0x09, 0x01),
    "G": (0x3E, 0x41, 0x49, 0x49, 0x7A),
    "H": (0x7F, 0x08, 0x08, 0x08, 0x7F),
    "I": (0x00, 0x41, 0x7F, 0x41, 0x00),
    "J": (0x20, 0x40, 0x41, 0x3F, 0x01),
    "K": (0x7F, 0x08, 0x14, 0x22, 0x41),
    "L": (0x7F, 0x40, 0x40, 0x40, 0x40),
    "M": (0x7F, 0x02, 0x0C, 0x02, 0x7F),
    "N": (0x7F, 0x04, 0x08, 0x10, 0x7F),
    "O": (0x3E, 0x41, 0x41, 0x41, 0x3E),
    "P": (0x7F, 0x09, 0x09, 0x09, 0x06),
    "Q": (0x3E, 0x41, 0x51, 0x21, 0x5E),
    "R": (0x7F, 0x09, 0x19, 0x29, 0x46),
    "S": (0x46, 0x49, 0x49, 0x49, 0x31),
    "T": (0x01, 0x01, 0x7F, 0x01, 0x01),
    "U": (0x3F, 0x40, 0x40, 0x40, 0x3F),
    "V": (0x1F, 0x20, 0x40, 0x20, 0x1F),
    "W": (0x3F, 0x40, 0x38, 0x40, 0x3F),
    "X": (0x63, 0x14, 0x08, 0x14, 0x63),
    "Y": (0x07, 0x08, 0x70, 0x08, 0x07),
    "Z": (0x61, 0x51, 0x49, 0x45, 0x43),
    "*": (0x14, 0x08, 0x3E, 0x08, 0x14),
}


def png_chunk(chunk_type: bytes, data: bytes) -> bytes:
    crc = zlib.crc32(chunk_type + data) & 0xFFFFFFFF
    return struct.pack(">I", len(data)) + chunk_type + data + struct.pack(">I", crc)


def write_png(path: Path, width: int, height: int, rgb: bytes) -> None:
    stride = width * 3
    raw = bytearray()
    for y in range(height):
        raw.append(0)  # Filter type 0 (None)
        start = y * stride
        raw.extend(rgb[start : start + stride])
    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    compressed = zlib.compress(bytes(raw), level=6)
    data = (
        b"\x89PNG\r\n\x1a\n"
        + png_chunk(b"IHDR", ihdr)
        + png_chunk(b"IDAT", compressed)
        + png_chunk(b"IEND", b"")
    )
    path.write_bytes(data)


def read_ppm(path: Path) -> tuple[int, int, bytes]:
    raw = path.read_bytes()
    pos = 0
    tokens = []
    while len(tokens) < 4:
        while pos < len(raw) and raw[pos] in b" \t\r\n":
            pos += 1
        if raw[pos : pos + 1] == b"#":
            while pos < len(raw) and raw[pos] != 10:
                pos += 1
            continue
        start = pos
        while pos < len(raw) and raw[pos] not in b" \t\r\n":
            pos += 1
        tokens.append(raw[start:pos].decode("ascii"))
    if tokens[0] != "P6" or tokens[3] != "255":
        raise ValueError(f"Unsupported PPM header in {path}: {tokens}")
    pos += 1  # single whitespace byte after maxval
    w, h = int(tokens[1]), int(tokens[2])
    pixels = raw[pos : pos + w * h * 3]
    if len(pixels) != w * h * 3:
        raise ValueError(f"Truncated PPM payload in {path}")
    return w, h, pixels


def scale_nearest(w: int, h: int, rgb: bytes, scale: int) -> tuple[int, int, bytes]:
    if scale <= 1:
        return w, h, rgb
    out = bytearray(w * scale * h * scale * 3)
    dst_stride = w * scale * 3
    src_stride = w * 3
    for y in range(h):
        row_src = rgb[y * src_stride : (y + 1) * src_stride]
        scaled_row = bytearray(dst_stride)
        for x in range(w):
            px = row_src[x * 3 : x * 3 + 3]
            base = x * scale * 3
            for k in range(scale):
                scaled_row[base + k * 3 : base + (k + 1) * 3] = px
        for sy in range(scale):
            dst_y = y * scale + sy
            out[dst_y * dst_stride : (dst_y + 1) * dst_stride] = scaled_row
    return w * scale, h * scale, bytes(out)


class Canvas:
    def __init__(self, w: int, h: int, bg: tuple[int, int, int]):
        self.w = w
        self.h = h
        self.buf = bytearray(bytes(bg) * (w * h))

    def fill_rect(self, x: int, y: int, w: int, h: int, col: tuple[int, int, int]) -> None:
        x0 = max(0, x)
        y0 = max(0, y)
        x1 = min(self.w, x + w)
        y1 = min(self.h, y + h)
        if x0 >= x1 or y0 >= y1:
            return
        span = bytes(col) * (x1 - x0)
        stride = self.w * 3
        for py in range(y0, y1):
            off = py * stride + x0 * 3
            self.buf[off : off + len(span)] = span

    def draw_rect(self, x: int, y: int, w: int, h: int, col: tuple[int, int, int], t: int = 1) -> None:
        self.fill_rect(x, y, w, t, col)
        self.fill_rect(x, y + h - t, w, t, col)
        self.fill_rect(x, y, t, h, col)
        self.fill_rect(x + w - t, y, t, h, col)

    def blit(self, dst_x: int, dst_y: int, src_w: int, src_h: int, rgb: bytes) -> None:
        src_stride = src_w * 3
        dst_stride = self.w * 3
        for sy in range(src_h):
            dy = dst_y + sy
            if dy < 0 or dy >= self.h:
                continue
            row = rgb[sy * src_stride : (sy + 1) * src_stride]
            off = dy * dst_stride + dst_x * 3
            self.buf[off : off + src_stride] = row

    def draw_text(self, x: int, y: int, text: str, col: tuple[int, int, int], scale: int = 2) -> None:
        cx = x
        for ch in text.upper():
            glyph = MINI_FONT.get(ch, MINI_FONT[" "])
            for c_idx, bits in enumerate(glyph):
                for r_idx in range(7):
                    if bits & (1 << r_idx):
                        self.fill_rect(cx + c_idx * scale, y + r_idx * scale, scale, scale, col)
            cx += 6 * scale


def build_overview(frames: list[tuple[str, int, int, bytes]], out_path: Path) -> None:
    # 3 columns x 2 rows using 2x scaled tiles (640x480 each) for crisp, readable inspection
    tile_scale = 2
    tile_w = 320 * tile_scale
    tile_h = 240 * tile_scale
    pad = 24
    header_h = 56
    title_bar_h = 30
    bezel = 4
    cell_w = tile_w + bezel * 2
    cell_h = tile_h + bezel * 2 + title_bar_h
    cols = 3
    rows = 2

    canvas_w = pad * (cols + 1) + cell_w * cols
    canvas_h = header_h + pad * (rows + 1) + cell_h * rows

    bg = (9, 13, 20)
    card_bg = (16, 23, 34)
    border_col = (56, 78, 106)
    accent = (56, 189, 248)
    text_col = (238, 244, 250)
    muted = (140, 158, 180)
    amber = (245, 158, 11)

    cv = Canvas(canvas_w, canvas_h, bg)
    cv.fill_rect(0, 0, canvas_w, header_h, (15, 22, 33))
    cv.fill_rect(0, header_h - 2, canvas_w, 2, border_col)
    cv.draw_text(
        pad,
        18,
        "TEF6686-ESP32-IDF  320X240 DX UI PREVIEW (REAL LAYER 3/4 RENDERER)",
        accent,
        scale=3,
    )

    for idx, (label, w, h, rgb) in enumerate(frames):
        r = idx // cols
        c = idx % cols
        cx = pad + c * (cell_w + pad)
        cy = header_h + pad + r * (cell_h + pad)

        cv.fill_rect(cx, cy, cell_w, cell_h, card_bg)
        cv.draw_rect(cx, cy, cell_w, cell_h, border_col, t=2)
        cv.draw_text(cx + 12, cy + 8, label, text_col, scale=2)

        sw, sh, srgb = scale_nearest(w, h, rgb, tile_scale)
        cv.blit(cx + bezel, cy + title_bar_h, sw, sh, srgb)

    # 6th cell: concise spec & legend panel
    cx = pad + 2 * (cell_w + pad)
    cy = header_h + pad + 1 * (cell_h + pad)
    cv.fill_rect(cx, cy, cell_w, cell_h, card_bg)
    cv.draw_rect(cx, cy, cell_w, cell_h, border_col, t=2)
    cv.draw_text(cx + 12, cy + 8, "06 DX VISUAL HIGHLIGHTS", accent, scale=2)
    cv.fill_rect(cx + 12, cy + 36, cell_w - 24, 2, border_col)

    notes = [
        ("STEP UNDERLINE", "CYAN MARKER UNDER ACTIVE TUNING DIGIT"),
        ("S-METER RULER", "0/20/40/60/80 DBF SCALE + 1.5S PEAK"),
        ("AM/SW DX CARD", "METER BAND + MEM/VFO + BW/STEP/MOD"),
        ("FM RDS ECC", "IEC 62106 REGION CODE NEXT TO PI"),
        ("SPECTRUM AXIS", "5 FREQ TICKS + 20/50 DBF + * MEM"),
        ("FONT POLISH", "TRUE 8-ROW DESCENDERS FOR G/P/Q/Y"),
        ("ZERO-HW PIPE", "GENERATED DIRECTLY FROM MAIN/UI/*.C"),
    ]
    ny = cy + 56
    for head, desc in notes:
        cv.draw_text(cx + 22, ny, head, amber, scale=2)
        cv.draw_text(cx + 22, ny + 22, desc, muted, scale=2)
        ny += 62

    write_png(out_path, canvas_w, canvas_h, bytes(cv.buf))


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Render 320x240 UI preview PNGs from real C UI sources without hardware."
    )
    parser.add_argument(
        "--out-dir",
        default="/tmp/dp666_ui_preview",
        help="Output directory for 5 scaled PNGs and dp666_ui_overview.png",
    )
    parser.add_argument(
        "--scale",
        type=int,
        default=3,
        help="Integer nearest-neighbor scale factor for individual PNGs (default: 3 -> 960x720)",
    )
    parser.add_argument(
        "--cc",
        default=os.environ.get("CC", "cc"),
        help="Host C compiler (default: cc)",
    )
    args = parser.parse_args()

    repo_root = Path(__file__).resolve().parent.parent
    out_dir = Path(args.out_dir).expanduser().resolve()
    out_dir.mkdir(parents=True, exist_ok=True)

    with tempfile.TemporaryDirectory(prefix="tef_ui_preview_") as tmp:
        tmp_path = Path(tmp)
        bin_path = tmp_path / "ui_preview_host"
        cmd = [
            args.cc,
            "-Wall",
            "-Wextra",
            "-Werror",
            "-O2",
            f"-I{repo_root / 'main'}",
            f"-I{repo_root / 'main' / 'ui'}",
            f"-I{repo_root / 'components' / 'tuner_frontend'}",
            str(repo_root / "scripts" / "ui_preview_host.c"),
            str(repo_root / "main" / "ui" / "ui_gfx.c"),
            str(repo_root / "main" / "ui" / "ui_storage.c"),
            str(repo_root / "main" / "ui" / "ui_presenter.c"),
            str(repo_root / "main" / "ui" / "ui_layout_320x240.c"),
            "-lm",
            "-o",
            str(bin_path),
        ]
        subprocess.run(cmd, check=True)
        subprocess.run([str(bin_path), str(tmp_path)], check=True)

        loaded_frames = []
        for stem, title in SCENES:
            ppm_path = tmp_path / f"{stem}.ppm"
            w, h, rgb = read_ppm(ppm_path)
            loaded_frames.append((title, w, h, rgb))
            sw, sh, srgb = scale_nearest(w, h, rgb, args.scale)
            png_path = out_dir / f"{stem}.png"
            write_png(png_path, sw, sh, srgb)

        overview_path = out_dir / "dp666_ui_overview.png"
        build_overview(loaded_frames, overview_path)

    print(f"Rendered {len(SCENES)} previews ({320 * args.scale}x{240 * args.scale}) + overview to:")
    print(f"  {out_dir}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
