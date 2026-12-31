#!/usr/bin/env python3
"""Host verification for Web PC wide layout, mobile responsive rules, i18n, and AIR sweep logic."""

import json
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
HTML_DIR = ROOT / "main" / "html"


def check(cond, msg):
    if not cond:
        print(f"FAIL: {msg}", file=sys.stderr)
        sys.exit(1)
    print(f"OK: {msg}")


def test_html_css_structure():
    index_html = (HTML_DIR / "index.html").read_text(encoding="utf-8")
    common_css = (HTML_DIR / "common.css").read_text(encoding="utf-8")

    # Verify required IDs exist and are unique.
    ids = re.findall(r'\bid="([^"]+)"', index_html)
    dupes = {i for i in ids if ids.count(i) > 1}
    check(not dupes, f"No duplicate DOM IDs in index.html (dupes={dupes})")

    required_ids = [
        "conn", "conntext", "workModeBadge", "authState", "authLoginBtn", "authLogoutBtn",
        "rawBanner", "rawBannerText", "rawBannerExit",
        "bandBar", "bandOirtBtn", "bandAirBtn", "seekDownBtn", "tuneDownBtn",
        "freq", "freqNum", "freqUnit", "freqInput", "tuneUpBtn", "seekUpBtn",
        "stepRuler", "modeBar", "modeSep", "stereoPill", "bwPill", "seekPill", "tuneMsg",
        "modeContextCard", "ctxTitle", "ctxCommonRow", "fmBwField", "fmCustomBw",
        "fmsiBtn", "polarModeBtn", "amFilterField", "amFilter", "samSideBtn", "ssbAgcBtn",
        "noMuteBtn", "polarState", "decoderPanel", "decoderToggleBtn", "decoderPitchBtn",
        "decoderRttyBtn", "decoderReverseBtn", "decoderRunPill", "decoderMode",
        "decoderCopyBtn", "decoderClearBtn", "decoderAutoScroll", "decoderText", "decoderMsg",
        "discPanel", "discProfile", "exitDiscBtn", "discAnalogNote",
        "iqPanel", "iqBw", "iqOffset", "exitIqBtn", "iqCapsHint", "iqAnalogHint",
        "iqDraftHint", "iqGuideBaseline", "iqGuideExp", "v3Msg",
        "audioCard", "audioBadge", "audioPlayBtn", "audioStopBtn", "audioMuteBtn",
        "audioVol", "audioVolValue", "audioFmt", "audioRate", "audioBuf", "audioDrops",
        "audioRawBadge", "audioReconnectBtn", "waveDrawer", "audioWave", "audioMsg",
        "signalCard", "levelv", "levelfill", "snrv", "snrfill", "usn", "wam", "offset", "dev",
        "rdsBox", "rdsps", "rdsrt", "rdspi", "rdspty", "rdsptyn", "rdsct", "rdstp", "rdsta",
        "spectrumCard", "specTabMpx", "specTabSweep", "specBadge", "specMpxControls",
        "specSweepControls", "specSweepBand", "specSweepAirOpt", "specSwBandField",
        "specSwBand", "specSweepZoom", "specSweepBtn", "specSweepAutoBtn", "specSweepStopBtn",
        "specSweepScaleBtn", "specSweepHoldBtn", "specCanvas", "specMpxMetrics",
        "specHint", "specCursor", "specMsg",
    ]
    missing_ids = [i for i in required_ids if i not in ids]
    check(not missing_ids, f"All {len(required_ids)} required DOM IDs preserved")

    # Verify modeContextCard is seamlessly nested inside .card.hero.
    hero_match = re.search(r'<section class="card hero">(.*?)</section>', index_html, re.S)
    check(hero_match is not None, "Hero section found")
    check('id="modeContextCard"' in hero_match.group(1),
          "modeContextCard nested inside .card.hero")

    # Verify AIR option in sweep band select.
    sel_match = re.search(r'<select id="specSweepBand">(.*?)</select>', index_html, re.S)
    check(sel_match is not None, "specSweepBand select found")
    check('value="AIR"' in sel_match.group(1), "AIR option present in specSweepBand")

    # Verify CSS grid areas, instrument components, and dual-end breakpoints.
    check('grid-template-columns:minmax(0,1.18fr) minmax(0,1fr)' in common_css,
          "PC wide grid uses 1.18fr 1fr two-column instrument layout")
    check('grid-template-areas:"hero signal" "audio audio" "spectrum spectrum"' in common_css,
          "PC wide grid areas place hero+signal on top row and full-width audio/spectrum below")
    check('@media(min-width:960px)' in common_css, "PC wide media query >= 960px present")
    check('@media(max-width:959px)' in common_css, "Narrow/mobile media query < 960px present")
    check('grid-template-areas:"hero" "signal" "audio" "spectrum"' in common_css,
          "Mobile < 960px prioritizes hero -> signal/RDS -> audio -> spectrum")
    check('touch-action:manipulation' in common_css,
          "Mobile touch-action:manipulation prevents double-tap zoom")
    check('min-height:44px' in common_css,
          "Mobile touch targets meet >= 44px minimum height")
    check('overflow-x:auto' in common_css,
          "Mobile horizontal scrolling prevents chip/button wrap overflow")
    check('label.field.audio-vol-field,label.field.audio-fmt-field' in common_css,
          "PC audio inline label specificity overrides global label.field")
    check('id="instBar"' in index_html and 'id="smeterSegs"' in index_html and 'id="snrSegs"' in index_html,
          "Instrument status bar and 24-seg S-Meter / 10-seg SNR present")
    check('id="rdsecc"' in index_html and 'id="rdslps"' in index_html and 'id="rdsaf"' in index_html,
          "Extended RDS badges (Long PS / ECC / AF / M/S) present")
    check('id="mpxMaxDev"' in index_html and 'id="mpxLprVal"' in index_html and 'id="mpxLmrVal"' in index_html and 'id="mpxScaVal"' in index_html,
          "FM MPX baseband sub-band analyzer telemetry cards present")
    check('id="mpxRdsDetail"' in index_html and 'id="mpxRdsBler"' in index_html and 'id="mpxRdsGroups"' in index_html and 'id="mpxRdsFrames"' in index_html and 'id="mpxRdsAf"' in index_html,
          "FM MPX deep RDS decoder panel (PS/Long PS/AF/EON/BLER/groups/frames) present")
    check('0-15k L+R' in index_html and '23-53k L-R (38k)' in index_html and '57k RDS' in index_html and '>60k SCA/RDS2' in index_html,
          "FM MPX canvas sub-band zone labels present")


def test_js_i18n_and_air_sweep():
    index_html = (HTML_DIR / "index.html").read_text(encoding="utf-8")
    common_js = (HTML_DIR / "common.js").read_text(encoding="utf-8")

    # Extract inline main script (last <script> tag).
    scripts = re.findall(r"<script(?:\s+[^>]*)?>(.*?)</script>", index_html, re.S)
    check(len(scripts) >= 3, "index.html contains worklet, common.js include, and main script")
    main_js = scripts[-1]

    # Collect all data-i18n* keys referenced in index.html.
    html_keys = sorted(set(re.findall(r'data-i18n(?:-[a-z]+)?="([^"]+)"', index_html)))

    node_script = r"""
const fs = require('fs');
const vm = require('vm');
const assert = require('assert');

const commonSrc = fs.readFileSync(process.argv[1], 'utf8');
const mainSrc = fs.readFileSync(process.argv[2], 'utf8');
const htmlKeys = JSON.parse(process.argv[3]);

// 1. Verify main script syntax cleanly parses via vm.Script.
new vm.Script(mainSrc, { filename: 'index.html' });

// 2. Load common.js i18n dictionary in a minimal sandbox.
const sandbox = {
  window: {},
  document: {
    querySelectorAll: () => [],
    addEventListener: () => {},
    dispatchEvent: () => {},
    documentElement: {},
    getElementById: () => null,
    createElement: () => ({ setAttribute(){}, appendChild(){}, classList:{add(){},remove(){},toggle(){}} }),
    body: { appendChild(){} },
  },
  localStorage: { getItem: () => null, setItem: () => {}, removeItem: () => {} },
  sessionStorage: { getItem: () => null, setItem: () => {}, removeItem: () => {} },
  navigator: { language: 'zh-CN' },
  CustomEvent: function(n, o){ this.type = n; this.detail = o && o.detail; },
  setTimeout: () => 0,
  URL: URL,
  console: console,
};
sandbox.window = sandbox;
vm.runInNewContext(commonSrc + '\nglobalThis.__I18N_MESSAGES = I18N_MESSAGES;', sandbox);
const msgs = sandbox.__I18N_MESSAGES;
assert(msgs && msgs.en && msgs.zh, 'I18N_MESSAGES en/zh missing');

for (const k of htmlKeys) {
  assert(Object.prototype.hasOwnProperty.call(msgs.en, k), 'Missing en i18n key: ' + k);
  assert(Object.prototype.hasOwnProperty.call(msgs.zh, k), 'Missing zh i18n key: ' + k);
}
assert.strictEqual(msgs.en.spec_band_air, 'AIR (118-137 MHz)');
assert.strictEqual(msgs.zh.spec_band_air, 'AIR 航空 (118-137 MHz)');
assert.strictEqual(msgs.en.status_signal, 'Signal Quality');
assert.strictEqual(msgs.zh.status_signal, '信号质量');

// 3. Test AIR sweep helper functions extracted from index.html.
const helperStart = mainSrc.indexOf('const SW_METER_BANDS=');
const helperEnd = mainSrc.indexOf('function specInkRgb(');
assert(helperStart > 0 && helperEnd > helperStart, 'Sweep helper block not found');
const sweepSrc = mainSrc.slice(helperStart, helperEnd);

const domValues = { specSweepBand: 'CUR', specSweepZoom: '0', specSwBand: 'WINDOW' };
const s2 = {
  currentBand: 'AIR',
  currentFreqKhz: 121500,
  document: {
    getElementById: (id) => (id in domValues ? { value: domValues[id] } : null),
  },
  tr: (k) => k,
};
vm.runInNewContext(sweepSrc, s2);

// Follow current band when on AIR -> AIR, 118-137 MHz, 50 kHz.
assert.strictEqual(s2.specResolveSweepBand(), 'AIR');
let p = s2.specComputeSweepParams();
assert.deepStrictEqual({ ...p }, { band: 'AIR', start_khz: 118000, end_khz: 137000, step_khz: 50 });

// Zoom x1/x2/x3 on AIR around 121.500 MHz.
domValues.specSweepZoom = '1';
p = s2.specComputeSweepParams();
assert.deepStrictEqual({ ...p }, { band: 'AIR', start_khz: 118500, end_khz: 124500, step_khz: 25 });

domValues.specSweepZoom = '2';
p = s2.specComputeSweepParams();
assert.deepStrictEqual({ ...p }, { band: 'AIR', start_khz: 120250, end_khz: 122750, step_khz: 25 });

domValues.specSweepZoom = '3';
p = s2.specComputeSweepParams();
assert.deepStrictEqual({ ...p }, { band: 'AIR', start_khz: 121000, end_khz: 122000, step_khz: 10 });

// Explicit AIR selection while tuned to FM -> defaults to 118-137 MHz.
s2.currentBand = 'FM';
s2.currentFreqKhz = 97500;
domValues.specSweepBand = 'AIR';
domValues.specSweepZoom = '0';
assert.strictEqual(s2.specResolveSweepBand(), 'AIR');
p = s2.specComputeSweepParams();
assert.deepStrictEqual({ ...p }, { band: 'AIR', start_khz: 118000, end_khz: 137000, step_khz: 50 });

// Frequency formatting for AIR / FM / SW.
assert.strictEqual(s2.specFormatFreq('AIR', 118000), '118.00 MHz');
assert.strictEqual(s2.specFormatFreq('AIR', 118025), '118.025 MHz');
assert.strictEqual(s2.specFormatFreq('FM', 97500), '97.50 MHz');
assert.strictEqual(s2.specFormatFreq('SW', 9500), '9500 kHz');

// 4. Test mpxAnalyzeBins() sub-band energy & SCA detection logic.
const mpxStart = mainSrc.indexOf('function mpxBinToDb(');
const mpxEnd = mainSrc.indexOf('function specDrawMpx(');
assert(mpxStart > 0 && mpxEnd > mpxStart, 'mpxAnalyzeBins block not found');
const mpxBox = {};
vm.runInNewContext(mainSrc.slice(mpxStart, mpxEnd), mpxBox);
const bins = new Array(292).fill(11); // ~ -57 dB noise floor at 60 dB range
bins[4 * 1] = 181;   // 1 kHz L+R peak = -6 dB
bins[4 * 19] = 131;  // 19 kHz pilot peak = -21 dB
bins[4 * 38] = 141;  // 38 kHz L-R peak = -18 dB
bins[4 * 57] = 101;  // 57 kHz RDS peak = -30 dB
const a1 = mpxBox.mpxAnalyzeBins(bins, 60, false);
assert(a1 && Math.abs(a1.lprPeakDb - (-6)) < 0.2, 'L+R peak mismatch');
assert(Math.abs(a1.pilotPeakDb - (-21)) < 0.2, '19k pilot peak mismatch');
assert(Math.abs(a1.c38PeakDb - (-18)) < 0.2, '38k L-R peak mismatch');
assert(Math.abs(a1.rdsPeakDb - (-30)) < 0.2, '57k RDS peak mismatch');
assert.strictEqual(a1.scaActive, false, 'SCA should be inactive at floor');
bins[4 * 67] = 111;  // 67 kHz SCA carrier = -27 dB (+30 dB above floor)
const a2 = mpxBox.mpxAnalyzeBins(bins, 60, false);
assert.strictEqual(a2.scaActive, true, 'SCA should trigger active above floor');

console.log('NODE_OK: syntax, i18n (' + htmlKeys.length + ' keys), AIR sweep, and MPX analyzer verified');
"""
    tmp_js = ROOT / "build" / "_tmp_main_inline.js"
    tmp_js.parent.mkdir(parents=True, exist_ok=True)
    try:
        tmp_js.write_text(main_js, encoding="utf-8")
        res = subprocess.run(
            ["node", "-e", node_script, str(HTML_DIR / "common.js"), str(tmp_js), json.dumps(html_keys)],
            capture_output=True, text=True, check=False,
        )
        if res.returncode != 0:
            print(res.stdout)
            print(res.stderr, file=sys.stderr)
            sys.exit(res.returncode)
        print(res.stdout.strip())
    finally:
        if tmp_js.exists():
            tmp_js.unlink()


def test_backend_air_sweep_wiring():
    web_c = (ROOT / "main" / "web_server.c").read_text(encoding="utf-8")
    spec_c = (ROOT / "components" / "tuner_frontend" / "tuner_spectrum.c").read_text(encoding="utf-8")
    check('strcasecmp(s, "AIR") == 0' in web_c and "*out = TEF_BAND_AIR" in web_c,
          "web_server.c parse_spectrum_band accepts AIR")
    check("tuner_controller_get_rds_stats" in web_c and '"block_bler"' in web_c and '"af_list"' in web_c and '"frames"' in web_c,
          "web_server.c exposes read-only RDS stats/BLER/AF/EON/raw frames")
    check("case TEF_BAND_AIR:" in spec_c, "tuner_spectrum.c handles TEF_BAND_AIR")
    check("is_air ? tef6686_tune_hz(" in spec_c, "sweep_task tunes AIR via tef6686_tune_hz")

    # Compile and execute scripts/test_spectrum_sweep.c against real tuner_spectrum.c.
    with tempfile.TemporaryDirectory() as td:
        td_path = Path(td)
        (td_path / "freertos").mkdir()
        for hdr in [
            "esp_err.h", "esp_heap_caps.h", "esp_log.h", "esp_timer.h",
            "tef6686.h", "tuner_controller.h",
            "freertos/FreeRTOS.h", "freertos/semphr.h", "freertos/task.h",
        ]:
            (td_path / hdr).write_text("/* host stub */\n", encoding="utf-8")
        for src in ["tuner_spectrum.h", "tuner_spectrum.c"]:
            (td_path / src).write_text(
                (ROOT / "components" / "tuner_frontend" / src).read_text(encoding="utf-8"),
                encoding="utf-8",
            )
        bin_path = td_path / "test_spectrum_sweep"
        cc = subprocess.run(
            [
                "cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2",
                f"-I{td_path}",
                str(ROOT / "scripts" / "test_spectrum_sweep.c"),
                "-lm", "-o", str(bin_path),
            ],
            capture_output=True, text=True, check=False,
        )
        if cc.returncode != 0:
            print(cc.stderr, file=sys.stderr)
            sys.exit(cc.returncode)
        run = subprocess.run([str(bin_path)], capture_output=True, text=True, check=False)
        if run.returncode != 0:
            print(run.stdout)
            print(run.stderr, file=sys.stderr)
            sys.exit(run.returncode)
        print(f"OK: {run.stdout.strip()}")


if __name__ == "__main__":
    test_html_css_structure()
    test_js_i18n_and_air_sweep()
    test_backend_air_sweep_wiring()
    print("PASS: Web PC layout, i18n, and AIR sweep checks succeeded")
