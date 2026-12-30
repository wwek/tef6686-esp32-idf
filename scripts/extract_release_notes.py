#!/usr/bin/env python3
"""Extract bilingual release notes from CHANGELOG.md and CHANGELOG_zh.md for a given tag.

Falls back cleanly to grouped Conventional Commits from git log when the tag
does not yet have an explicit section in the changelog files.
"""

import argparse
import re
import subprocess
import sys
from pathlib import Path


def extract_section(md_path: Path, tag: str) -> str:
    if not md_path.exists():
        return ""
    ver = tag.lstrip("vV").strip()
    lines = md_path.read_text(encoding="utf-8").splitlines()
    header_re = re.compile(r"^##\s+\[?v?([^\]\s]+)\]?(?:\s+-\s+.*)?$")

    capturing = False
    out = []
    for line in lines:
        m = header_re.match(line.strip())
        if m:
            if capturing:
                break
            found = m.group(1).lstrip("vV")
            if found == ver:
                capturing = True
                continue
        elif capturing:
            out.append(line)
    text = "\n".join(out).strip()
    while text.endswith("---"):
        text = text[:-3].rstrip()
    return text


def fallback_git_notes(tag: str) -> str:
    prev_tag = ""
    try:
        tags = subprocess.check_output(
            ["git", "tag", "--sort=-v:refname"], text=True, stderr=subprocess.DEVNULL
        ).splitlines()
        for t in tags:
            if t != tag and t.startswith("v"):
                prev_tag = t
                break
    except Exception:
        prev_tag = ""

    rev_range = f"{prev_tag}..HEAD" if prev_tag else "HEAD~20..HEAD"
    try:
        raw = subprocess.check_output(
            ["git", "log", rev_range, "--pretty=format:%s"], text=True, stderr=subprocess.DEVNULL
        ).splitlines()
    except Exception:
        try:
            raw = subprocess.check_output(
                ["git", "log", "-n", "20", "--pretty=format:%s"], text=True, stderr=subprocess.DEVNULL
            ).splitlines()
        except Exception:
            raw = []

    groups = {"Features": [], "Fixes": [], "Docs & Maintenance": []}
    for subj in raw:
        s = subj.strip()
        if not s:
            continue
        if s.startswith("feat"):
            groups["Features"].append(s)
        elif s.startswith("fix"):
            groups["Fixes"].append(s)
        else:
            groups["Docs & Maintenance"].append(s)

    parts = []
    for title, items in groups.items():
        if items:
            parts.append(f"### {title}\n" + "\n".join(f"- {item}" for item in items))
    if not parts:
        return f"Automated multi-board firmware release build for `{tag}`."
    return "\n\n".join(parts)


def build_notes(repo_root: Path, tag: str) -> str:
    en = extract_section(repo_root / "CHANGELOG.md", tag)
    zh = extract_section(repo_root / "CHANGELOG_zh.md", tag)

    sections = []
    if en or zh:
        if en:
            sections.append("## English\n\n" + en)
        if zh:
            sections.append("## 简体中文\n\n" + zh)
    else:
        sections.append("## Changes\n\n" + fallback_git_notes(tag))

    sections.append(
        "---\n"
        "### Verification / 校验\n"
        "Verify downloaded firmware archives against `SHA256SUMS.txt` before flashing:\n"
        "```bash\n"
        "shasum -a 256 -c SHA256SUMS.txt --ignore-missing\n"
        "```"
    )
    return "\n\n".join(sections).strip() + "\n"


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--tag", required=True, help="Release tag, e.g. v0.2.0")
    ap.add_argument("--repo-root", default=".", help="Repository root directory")
    ap.add_argument("--out", default="", help="Output markdown path (stdout if empty)")
    args = ap.parse_args()

    notes = build_notes(Path(args.repo_root), args.tag)
    if args.out:
        Path(args.out).write_text(notes, encoding="utf-8")
    else:
        sys.stdout.write(notes)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
