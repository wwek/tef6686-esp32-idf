#!/usr/bin/env python3
import argparse
import gzip
import html
import re
from pathlib import Path


ASSETS = [
    ("index_html", "index.html", "text/html; charset=utf-8", "index"),
    ("common_css", "common.css", "text/css; charset=utf-8", "common css"),
    ("common_js", "common.js", "application/javascript; charset=utf-8", "common js"),
    ("settings_html", "settings.html", "text/html; charset=utf-8", "settings page"),
    ("system_html", "system.html", "text/html; charset=utf-8", "system page"),
]


def minify_css(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    text = re.sub(r"\s+", " ", text)
    text = re.sub(r"\s*([{}:;,>~+])\s*", r"\1", text)
    text = text.replace(";}", "}")
    return text.strip()


def minify_js(text: str) -> str:
    # Conservative enough for this project's simple inline/client scripts:
    # remove whole-line comments and collapse whitespace, but do not strip
    # arbitrary inline comments because URLs and string literals can contain //.
    lines = []
    for line in text.splitlines():
        stripped = line.strip()
        if not stripped or stripped.startswith("//"):
            continue
        lines.append(stripped)
    text = " ".join(lines)
    text = re.sub(r"\s+", " ", text)
    text = re.sub(r"\s*([{}();,:=<>+\-*/?])\s*", r"\1", text)
    return text.strip()


def minify_html(text: str) -> str:
    parts = []
    pos = 0
    pattern = re.compile(r"(<(script|style)\b[^>]*>)(.*?)(</\2>)", re.I | re.S)
    for match in pattern.finditer(text):
        parts.append(_minify_html_fragment(text[pos:match.start()]))
        open_tag, tag, body, close_tag = match.group(1), match.group(2).lower(), match.group(3), match.group(4)
        body = minify_js(body) if tag == "script" else minify_css(body)
        parts.append(open_tag.strip())
        parts.append(body)
        parts.append(close_tag)
        pos = match.end()
    parts.append(_minify_html_fragment(text[pos:]))
    return "".join(parts).strip()


def _minify_html_fragment(text: str) -> str:
    text = re.sub(r"<!--.*?-->", "", text, flags=re.S)
    text = re.sub(r">\s+<", "><", text)
    text = re.sub(r"\s+", " ", text)
    return text.strip()


def minify_asset(name: str, text: str) -> str:
    if name.endswith(".html"):
        return minify_html(text)
    if name.endswith(".css"):
        return minify_css(text)
    if name.endswith(".js"):
        return minify_js(text)
    return text


def c_string(value: str) -> str:
    return '"' + value.replace("\\", "\\\\").replace('"', '\\"') + '"'


def c_array(data: bytes) -> str:
    rows = []
    for i in range(0, len(data), 16):
        rows.append("    " + ", ".join(f"0x{byte:02x}" for byte in data[i:i + 16]) + ",")
    return "\n".join(rows)


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--input-dir", required=True)
    parser.add_argument("--output-c", required=True)
    parser.add_argument("--output-h", required=True)
    parser.add_argument("--asset-version", required=True)
    args = parser.parse_args()

    input_dir = Path(args.input_dir)
    output_c = Path(args.output_c)
    output_h = Path(args.output_h)
    output_c.parent.mkdir(parents=True, exist_ok=True)

    source_chunks = [
        '#include "web_assets.h"',
        "",
    ]
    header_chunks = [
        "#pragma once",
        "",
        "#include <stddef.h>",
        "#include <stdint.h>",
        "",
        "typedef struct {",
        "    const uint8_t *data;",
        "    size_t len;",
        "    const char *content_type;",
        "    const char *label;",
        "} web_asset_t;",
        "",
    ]

    for symbol, filename, content_type, label in ASSETS:
        raw = (input_dir / filename).read_text(encoding="utf-8")
        raw = raw.replace("__ASSET_VERSION__", args.asset_version)
        minified = minify_asset(filename, raw)
        compressed = gzip.compress(minified.encode("utf-8"), compresslevel=9, mtime=0)
        array_name = f"web_asset_{symbol}_gz_data"
        asset_name = f"web_asset_{symbol}_gz"

        source_chunks.append(f"static const uint8_t {array_name}[] = {{")
        source_chunks.append(c_array(compressed))
        source_chunks.append("};")
        source_chunks.append("")
        source_chunks.append(f"const web_asset_t {asset_name} = {{")
        source_chunks.append(f"    .data = {array_name},")
        source_chunks.append(f"    .len = sizeof({array_name}),")
        source_chunks.append(f"    .content_type = {c_string(content_type)},")
        source_chunks.append(f"    .label = {c_string(label)},")
        source_chunks.append("};")
        source_chunks.append("")
        header_chunks.append(f"extern const web_asset_t {asset_name};")

        escaped_name = html.escape(filename)
        print(f"{escaped_name}: {len(raw)} -> {len(minified)} -> {len(compressed)} bytes")

    output_c.write_text("\n".join(source_chunks), encoding="utf-8")
    output_h.write_text("\n".join(header_chunks) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
