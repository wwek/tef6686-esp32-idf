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
    settings_html = (HTML_DIR / "settings.html").read_text(encoding="utf-8")
    system_html = (HTML_DIR / "system.html").read_text(encoding="utf-8")
    web_c = (ROOT / "main" / "web_server.c").read_text(encoding="utf-8")
    common_css = (HTML_DIR / "common.css").read_text(encoding="utf-8")

    # Verify unified page titles & header branding across all pages.
    check('<title>TEF6686-ESP32-IDF</title>' in index_html,
          "index.html <title> unified to TEF6686-ESP32-IDF")
    check('<h1 data-i18n="status_title">TEF6686-ESP32-IDF</h1>' in index_html,
          "index.html <h1> unified to TEF6686-ESP32-IDF")
    check('<title>Settings · TEF6686-ESP32-IDF</title>' in settings_html,
          "settings.html <title> unified to Settings · TEF6686-ESP32-IDF")
    check('<title>System · TEF6686-ESP32-IDF</title>' in system_html,
          "system.html <title> unified to System · TEF6686-ESP32-IDF")
    check('<title>Logbook &middot; TEF6686-ESP32-IDF</title>' in web_c,
          "/logbook <title> unified to Logbook · TEF6686-ESP32-IDF")

    # Verify settings.html DOM IDs (all existing IDs preserved & unique) and 2-column grid CSS.
    settings_ids = re.findall(r'\bid="([^"]+)"', settings_html)
    settings_dupes = {i for i in settings_ids if settings_ids.count(i) > 1}
    check(not settings_dupes, f"No duplicate DOM IDs in settings.html (dupes={settings_dupes})")
    required_settings_ids = [
        "adminSummary", "authState", "authLoginBtn", "authLogoutBtn",
        "settingsBox", "defaultPwBanner", "sessionState", "rebootLinkTop",
        "wifiState", "wifiPowerState", "applyWifiPowerBtn", "wifiSsid",
        "wifiPassword", "saveWifiBtn", "clearWifiBtn", "wifiMsg",
        "setVolume", "setDeemphasis", "setAudioMode", "tunerAdv",
        "setFmBw", "setAmBw", "setAgc", "setSquelch",
        "setMuted", "setSoftFm", "setSoftAm", "setIms", "setEq", "setAutoSq",
        "saveSettingsBtn", "tunerMsg",
        "audioEnhancerToggle", "audioEnhancerState", "audioEnhancerPreset", "audioProcessingMsg",
        "setAntenna", "setDigitalAudioGain", "saveDigitalGainBtn", "usbDeviceMsg",
        "i2sRuntimePill", "i2sTemplateBlock", "i2sPinPills", "i2sPendingDiff",
        "i2sCustomPinsBox", "setI2sBclk", "setI2sWs", "setI2sDin", "setI2sMclk", "i2sCustomPinsHint",
        "i2sProcessingBlock", "i2sScopeInfoBtn", "i2sScopeBadge", "i2sScopeDetail", "i2sInactiveNotice",
        "hwBoardInfo", "hwI2cInfo", "hwI2sSummary",
        "netAudioToggle", "netAudioHost", "netAudioPort", "applyNetAudioBtn",
        "netAudioTestToneBtn", "netAudioToneState", "netAudioDiagRefreshBtn", "netAudioDiag",
        "rtspToggle", "rtspPort", "applyRtspBtn", "rtspDiag",
        "bleEnabledToggle", "tcpEnabledToggle", "tcpPassword", "applyTcpPasswordBtn",
        "tcpPort", "applyTcpPortBtn", "tcpDiag", "deviceMsg",
        "setInputProfile", "saveProfileBtn", "profileMsg",
        "setTefXtal", "saveTefConfigBtn", "tefXtalState", "tefConfigMsg",
        "dirtySummaryBtn", "wifiPasswordToggle", "tcpPasswordToggle", "tcpPasswordHint",
        "tcpStatusPill", "rtpStatusPill", "rtspStatusPill", "controlMsg", "settingsToast",
    ]
    missing_settings_ids = [i for i in required_settings_ids if i not in settings_ids]
    check(not missing_settings_ids, f"All {len(required_settings_ids)} settings.html DOM IDs preserved (missing={missing_settings_ids})")
    check('@media(min-width:960px)' in settings_html and 'grid-template-columns:repeat(2,minmax(0,1fr))' in settings_html,
          "settings.html enables 2-column card grid on PC wide >= 960px")
    check('@media(max-width:959px)' in settings_html and 'min-height:44px' in settings_html,
          "settings.html keeps single-column mobile < 960px with >= 44px touch targets")
    settings_cards = re.findall(r'<section class="card form" id="(card[^"]+)"', settings_html)
    check(settings_cards == ["cardWifi", "cardControlPorts", "cardI2sAudio", "cardNetAudio", "cardTuner", "cardHardware"],
          f"settings.html pairs 6 balanced cards in 3x2 grid (got {settings_cards})")
    check("settings_device_runtime" not in settings_html and "cardAudioDevice" not in settings_html,
          "Legacy mixed Device & USB Audio section dissolved")
    tuner_card_m = re.search(r'<section class="card form" id="cardTuner">(.*?)</section>', settings_html, re.S)
    check(tuner_card_m is not None and 'id="setAntenna"' in tuner_card_m.group(1),
          "Antenna 0/1 moved into Tuner & RF card")
    i2s_card_m = re.search(r'<section class="card form" id="cardI2sAudio">(.*?)</section>', settings_html, re.S)
    check(i2s_card_m is not None
          and 'id="setInputProfile"' in i2s_card_m.group(1)
          and 'id="setDigitalAudioGain"' in i2s_card_m.group(1)
          and 'id="audioEnhancerToggle"' in i2s_card_m.group(1)
          and 'id="i2sScopeInfoBtn"' in i2s_card_m.group(1),
          "Dedicated I2S Digital Audio & Processing card consolidates template, pins, gain, DSP, and scope guard")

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
    check('grid-template-areas:"hero signal" "audio quickscan" "spectrum spectrum"' in common_css,
          "PC wide grid areas place hero+signal on top, audio+quickscan middle, full-width spectrum below")
    check('@media(min-width:960px)' in common_css, "PC wide media query >= 960px present")
    check('@media(max-width:959px)' in common_css, "Narrow/mobile media query < 960px present")
    check('grid-template-areas:"hero" "signal" "audio" "quickscan" "spectrum"' in common_css,
          "Mobile < 960px prioritizes hero -> signal/RDS -> audio -> quickscan -> spectrum")
    check('id="quickScanCard"' in index_html and 'id="presetsBar"' in index_html and 'id="iqWfBox"' in index_html,
          "Merged 64-slot presets bar, quickScanCard, and Web IQ waterfall box all present")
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
    check('id="specWfCanvas"' in index_html and 'id="specMpxWaterfall"' in index_html and 'id="mpxAuditGrid"' in index_html and 'id="mpxPilotRulerTrack"' in index_html and 'id="mpxDevDistBar"' in index_html,
          "Audiophile MPX waterfall canvas, BS.412/Crest/Pilot ruler audit cards present")
    check('id="mpxRdsRtPlus"' in index_html and 'id="mpxRdsDi"' in index_html and 'id="mpxRdsOda"' in index_html and 'id="mpxRdsTmc"' in index_html,
          "RDS application layer UI (RT+/DI/ODA/TMC) present")
    check('id="specMpxSmooth"' in index_html and 'id="mpxHarmonicsVal"' in index_html and 'id="mpxSubSnrChips"' in index_html and 'id="mpxRdsGeo"' in index_html and 'id="mpxRdsFrameFilter"' in index_html,
          "Extreme MPX harmonics/SNR/smooth and RDS PI+ECC geo + raw frame filter present")
    check('0-15k L+R' in index_html and '23-53k L-R (38k)' in index_html and '57k RDS' in index_html and '>60k SCA/RDS2' in index_html,
          "FM MPX canvas sub-band zone labels present")


def test_js_i18n_and_air_sweep():
    index_html = (HTML_DIR / "index.html").read_text(encoding="utf-8")
    settings_html = (HTML_DIR / "settings.html").read_text(encoding="utf-8")
    system_html = (HTML_DIR / "system.html").read_text(encoding="utf-8")
    common_js = (HTML_DIR / "common.js").read_text(encoding="utf-8")

    # Extract inline main script (last <script> tag).
    scripts = re.findall(r"<script(?:\s+[^>]*)?>(.*?)</script>", index_html, re.S)
    check(len(scripts) >= 3, "index.html contains worklet, common.js include, and main script")
    main_js = scripts[-1]
    settings_scripts = re.findall(r"<script(?:\s+[^>]*)?>(.*?)</script>", settings_html, re.S)
    check(len(settings_scripts) >= 2, "settings.html contains common.js include and main script")
    settings_js = settings_scripts[-1]
    system_scripts = re.findall(r"<script(?:\s+[^>]*)?>(.*?)</script>", system_html, re.S)
    check(len(system_scripts) >= 2, "system.html contains common.js include and main script")
    system_js = system_scripts[-1]

    # Collect all data-i18n* keys referenced across index/settings/system HTML pages.
    html_keys = sorted(set(
        re.findall(r'data-i18n(?:-[a-z]+)?="([^"]+)"', index_html)
        + re.findall(r'data-i18n(?:-[a-z]+)?="([^"]+)"', settings_html)
        + re.findall(r'data-i18n(?:-[a-z]+)?="([^"]+)"', system_html)
    ))

    node_script = r"""
const fs = require('fs');
const vm = require('vm');
const assert = require('assert');

const commonSrc = fs.readFileSync(process.argv[1], 'utf8');
const mainSrc = fs.readFileSync(process.argv[2], 'utf8');
const htmlKeys = JSON.parse(process.argv[3]);
const settingsSrc = fs.readFileSync(process.argv[4], 'utf8');
const systemSrc = fs.readFileSync(process.argv[5], 'utf8');

// 1. Verify inline scripts syntax cleanly parse via vm.Script.
new vm.Script(mainSrc, { filename: 'index.html' });
new vm.Script(settingsSrc, { filename: 'settings.html' });
new vm.Script(systemSrc, { filename: 'system.html' });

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
assert.strictEqual(msgs.en.status_title, 'TEF6686-ESP32-IDF');
assert.strictEqual(msgs.zh.status_title, 'TEF6686-ESP32-IDF');
assert.strictEqual(msgs.en.settings_title, 'Settings · TEF6686-ESP32-IDF');
assert.strictEqual(msgs.zh.settings_title, '设置 · TEF6686-ESP32-IDF');
assert.strictEqual(msgs.en.system_title, 'System · TEF6686-ESP32-IDF');
assert.strictEqual(msgs.zh.system_title, '系统 · TEF6686-ESP32-IDF');
for (const k of [
  'settings_dirty_badge', 'settings_dirty_summary', 'settings_pw_show', 'settings_pw_hide',
  'settings_tcp_pw_hint_set', 'settings_tcp_pw_hint_unset',
  'settings_tcp_badge_listening', 'settings_tcp_badge_connected',
  'settings_tcp_badge_disabled', 'settings_tcp_badge_password_not_set',
  'settings_tcp_badge_wifi_not_ready', 'settings_tcp_badge_reboot_required',
  'settings_rtp_running', 'settings_rtp_idle', 'settings_rtsp_idle',
  'settings_i2s_section', 'settings_i2s_template_title', 'settings_i2s_processing_title',
  'settings_i2s_disabled', 'settings_tef_digital_i2s', 'settings_external_adc', 'settings_i2s_custom',
  'settings_i2s_scope_badge', 'settings_i2s_scope_analog', 'settings_i2s_scope_digital',
  'settings_i2s_inactive_notice', 'settings_i2s_no_hw_notice',
  'api_err_i2s_pin_required', 'api_err_i2s_pin_out_of_range', 'api_err_i2s_pin_duplicate',
  'api_err_i2s_pin_conflict_flash_psram', 'api_err_i2s_pin_conflict_usb',
  'api_err_i2s_pin_conflict_uart', 'api_err_i2s_pin_conflict_i2c',
  'api_err_i2s_pin_conflict_board', 'api_err_i2s_pin_input_only',
]) {
  assert(Object.prototype.hasOwnProperty.call(msgs.en, k), 'Missing en key: ' + k);
  assert(Object.prototype.hasOwnProperty.call(msgs.zh, k), 'Missing zh key: ' + k);
}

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

// 5. Test audiophile MPX analyzer (BS.412, Crest Factor, Pilot ruler, parabolic peaks, cutoff, SCA/RDS2, slope, OIRT).
// Build realistic 15 kHz cutoff FM spectrum with 19 kHz pilot, 38 kHz L-R, 57 kHz RDS, 67 kHz SCA.
const audBins = new Array(292).fill(11); // -57 dB floor
for (let i = 2; i <= 58; i++) audBins[i] = 141; // 0.5..14.5 kHz audio = -18 dB
for (let i = 59; i <= 60; i++) audBins[i] = 101; // 15 kHz roll-off
// 19 kHz pilot with slight offset to 19.05 kHz
audBins[75] = 121; audBins[76] = 145; audBins[77] = 127;
// 38 kHz subcarrier
audBins[151] = 111; audBins[152] = 135; audBins[153] = 111;
// 57 kHz RDS
audBins[227] = 85; audBins[228] = 108; audBins[229] = 85;
// 67 kHz SCA spike (+30 dB above floor)
audBins[267] = 75; audBins[268] = 111; audBins[269] = 75;

const aud1 = mpxBox.mpxAnalyzeAudiophile({
  bins: audBins, range_db: 60, rate_hz: 162500, polar: false, oirt: false,
  peak_dev_khz10: 720, pilot_khz: 6.75, rds_khz: 2.1, mpx_power_dbr: 0.0,
  hi_sub_khz: 67.0, hi_sub_db: -27.0, hi_sub_prom_db: 30.0, hi_max_khz: 74.6
}, { wam: 8, usn: 5 }, null, false);
assert(aud1 && aud1.polarScale === false, 'Standard FM mode');
assert(Math.abs(aud1.pilotPct - 9.0) < 0.05 && aud1.pilotStatus === 'ok', '9% pilot must be in ITU 8-10% spec');
assert(aud1.crestDb !== null && aud1.crestDb > 13 && aud1.crestDb < 16, 'Crest factor in expected range: ' + aud1.crestDb);
assert(aud1.peaks.pilotKhz !== null && Math.abs(aud1.peaks.pilotKhz - 19.0) < 0.15, '19k parabolic peak');
assert(aud1.peaks.c38Khz !== null && Math.abs(aud1.peaks.c38Khz - 38.0) < 0.15, '38k parabolic peak');
assert(aud1.peaks.rdsKhz !== null && Math.abs(aud1.peaks.rdsKhz - 57.0) < 0.15, '57k parabolic peak');
assert.strictEqual(aud1.cutoff, '15k', 'Expected ~15 kHz standard audio cutoff, got ' + aud1.cutoff);
assert.strictEqual(aud1.hiddenSub.alert, true, 'Expected 67 kHz SCA alert');
assert(Math.abs(aud1.hiddenSub.freqKhz - 67.0) < 0.2, '67 kHz SCA peak freq');
assert.strictEqual(aud1.multipath, 'ok', 'Clean signal should report ok multipath');
assert(aud1.harmonics && aud1.harmonics.c38Vs19Db !== null && aud1.harmonics.rdsVs19Db !== null, '19k harmonic ratios computed');
assert(aud1.subSnr && aud1.subSnr.pilot > 20 && aud1.subSnr.rds > 15 && aud1.subSnr.sca > 20, 'Subcarrier SNR computed');

// 6. Test IEC 62106 PI + ECC country & coverage area decoder.
const gDe = mpxBox.rdsParsePiEcc('D310', 'E0');
assert(gDe && gDe.country === 'Germany' && gDe.coverage === 'Supra-reg.' && gDe.progRef === '10', 'Germany PI+ECC');
const gCn = mpxBox.rdsParsePiEcc('C201', 'F0');
assert(gCn && gCn.country === 'China' && gCn.coverage === 'National' && gCn.progRef === '01', 'China PI+ECC');
const gUs = mpxBox.rdsParsePiEcc('5123', 'A0');
assert(gUs && gUs.country === 'USA/VI/PR' && gUs.coverage === 'International', 'USA PI+ECC');
const gNoEcc = mpxBox.rdsParsePiEcc('8042', '');
assert(gNoEcc && gNoEcc.country === '' && gNoEcc.coverage === 'Local' && gNoEcc.progRef === '42', 'PI coverage without ECC');

// 12 kHz cutoff test
const cut12Bins = new Array(292).fill(11);
for (let i = 2; i <= 46; i++) cut12Bins[i] = 141; // 0.5..11.5 kHz active, >12 kHz at floor
const aud12 = mpxBox.mpxAnalyzeAudiophile({
  bins: cut12Bins, range_db: 60, rate_hz: 162500, polar: false, oirt: false,
  peak_dev_khz10: 500, pilot_khz: 5.0, rds_khz: 0.0, mpx_power_dbr: -1.0
}, { wam: 42, usn: 12 }, null, false);
assert.strictEqual(aud12.cutoff, '12k', 'Expected 12k cutoff, got ' + aud12.cutoff);
assert.strictEqual(aud12.pilotStatus, 'low', '5.0 kHz pilot (<8%) should be low');
assert.strictEqual(aud12.multipath, 'high', 'WAM=42 should trigger high multipath');

// OIRT band auto-switch to 31.25 kHz polar ruler + 76 kHz RDS2/DARC backend spike test
const oirtBins = new Array(292).fill(11);
oirtBins[124] = 115; oirtBins[125] = 145; oirtBins[126] = 115; // 31.25 kHz polar subcarrier
const audOirt = mpxBox.mpxAnalyzeAudiophile({
  bins: oirtBins, range_db: 60, rate_hz: 168750, polar: false, oirt: true,
  peak_dev_khz10: 500, pilot_khz: 4.5, rds_khz: 0.0, mpx_power_dbr: -2.0,
  hi_sub_khz: 76.0, hi_sub_db: -31.0, hi_sub_prom_db: 26.0, hi_max_khz: 76.0
}, { wam: 5, usn: 5 }, null, false);
assert.strictEqual(audOirt.polarScale, true, 'OIRT band must auto-switch to 31.25 kHz polar scale');
assert(audOirt.peaks.pilotKhz !== null && Math.abs(audOirt.peaks.pilotKhz - 31.25) < 0.15, '31.25k polar peak');
assert.strictEqual(audOirt.peaks.c38Khz, null, 'OIRT polar hides 38k subcarrier');
assert.strictEqual(audOirt.hiddenSub.alert, true, '76 kHz RDS2/DARC spike should alert');
assert.strictEqual(audOirt.hiddenSub.tag, '76k RDS2/DARC', '76 kHz spike should be labeled 76k RDS2/DARC');

// 7. Test settings.html interactive logic (dirty tracker, password toggle, TCP status badge, toast).
const mkEl = (id, props = {}) => {
  const listeners = {};
  const attrs = {};
  const cls = new Set((props.className || '').split(/\s+/).filter(Boolean));
  const node = Object.assign({
    id, value: '', checked: false, type: 'text', disabled: false, textContent: '', innerHTML: '', placeholder: '', min: '', max: '',
    className: props.className || '',
    classList: {
      add: (c) => cls.add(c),
      remove: (c) => cls.delete(c),
      toggle: (c, f) => { if (f === undefined) { if (cls.has(c)) cls.delete(c); else cls.add(c); } else if (f) cls.add(c); else cls.delete(c); },
      contains: (c) => cls.has(c),
    },
    setAttribute: (k, v) => { attrs[k] = String(v); },
    getAttribute: (k) => attrs[k] || null,
    addEventListener: (ev, fn) => { (listeners[ev] = listeners[ev] || []).push(fn); },
    dispatch: (ev) => { (listeners[ev] || []).forEach(fn => fn({ target: node })); },
    focus: () => {},
    scrollIntoView: () => {},
  }, props);
  return node;
};
const sDom = {};
for (const id of [
  'adminSummary', 'defaultPwBanner', 'sessionState', 'dirtySummaryBtn', 'rebootLinkTop',
  'cardWifi', 'cardControlPorts', 'cardI2sAudio', 'cardNetAudio', 'cardTuner', 'cardHardware',
  'wifiState', 'wifiPowerState', 'applyWifiPowerBtn', 'wifiSsid', 'wifiPassword', 'wifiPasswordToggle',
  'saveWifiBtn', 'clearWifiBtn', 'wifiMsg',
  'tcpStatusPill', 'bleEnabledToggle', 'tcpEnabledToggle', 'tcpPassword', 'tcpPasswordToggle',
  'tcpPasswordHint', 'applyTcpPasswordBtn', 'tcpPort', 'applyTcpPortBtn', 'tcpDiag', 'controlMsg',
  'i2sRuntimePill', 'i2sTemplateBlock', 'setInputProfile', 'saveProfileBtn', 'i2sPinPills', 'i2sPendingDiff',
  'i2sCustomPinsBox', 'setI2sBclk', 'setI2sWs', 'setI2sDin', 'setI2sMclk', 'i2sCustomPinsHint', 'profileMsg',
  'i2sProcessingBlock', 'i2sScopeInfoBtn', 'i2sScopeBadge', 'i2sScopeDetail', 'i2sInactiveNotice',
  'setDigitalAudioGain', 'saveDigitalGainBtn', 'usbDeviceMsg',
  'audioEnhancerToggle', 'audioEnhancerState', 'audioEnhancerPreset', 'audioProcessingMsg',
  'rtpStatusPill', 'netAudioToggle', 'netAudioHost', 'netAudioPort', 'applyNetAudioBtn',
  'netAudioTestToneBtn', 'netAudioToneState', 'netAudioDiagRefreshBtn', 'netAudioDiag',
  'rtspStatusPill', 'rtspToggle', 'rtspPort', 'applyRtspBtn', 'rtspDiag', 'deviceMsg',
  'setTefXtal', 'saveTefConfigBtn', 'tefXtalState', 'tefConfigMsg', 'hwBoardInfo', 'hwI2cInfo', 'hwI2sSummary',
  'setVolume', 'setDeemphasis', 'setAudioMode', 'setAntenna', 'setFmBw', 'setAmBw', 'setAgc', 'setSquelch',
  'setMuted', 'setSoftFm', 'setSoftAm', 'setIms', 'setEq', 'setAutoSq', 'saveSettingsBtn', 'tunerMsg',
  'settingsToast',
]) {
  sDom[id] = mkEl(id, {
    type: (id === 'wifiPassword' || id === 'tcpPassword') ? 'password'
        : (/Toggle$|^set(Muted|Soft|Ims|Eq|AutoSq)/.test(id) ? 'checkbox' : 'text'),
    className: (id === 'i2sCustomPinsBox' || id === 'i2sScopeDetail' || id === 'i2sInactiveNotice' || id === 'i2sPendingDiff') ? 'hidden' : '',
  });
}
const dirtyPills = {
  cardWifi: [mkEl('dp1', { className: 'dirty-pill hidden' })],
  cardControlPorts: [mkEl('dp2', { className: 'dirty-pill hidden' })],
  cardI2sAudio: [mkEl('dp3', { className: 'dirty-pill hidden' })],
  cardNetAudio: [mkEl('dp4', { className: 'dirty-pill hidden' })],
  cardTuner: [mkEl('dp5', { className: 'dirty-pill hidden' })],
  cardHardware: [mkEl('dp6', { className: 'dirty-pill hidden' })],
};
const sBox = {
  window: {},
  I18N: {
    lang: 'zh',
    t: (k, vars) => {
      const m = (msgs.zh && msgs.zh[k]) || msgs.en[k] || k;
      return m.replace(/\{([a-zA-Z0-9_]+)\}/g, (_, n) => (vars && vars[n] !== undefined ? String(vars[n]) : ''));
    },
    init: () => {},
  },
  AuthBar: { init: () => {}, isLoggedIn: () => false, getToken: () => '', apiPost: async () => ({}), handleAuthError: () => {}, clearSession: () => {} },
  document: {
    getElementById: (id) => sDom[id] || null,
    querySelectorAll: (sel) => {
      const m = sel.match(/^\[data-dirty-card="([^"]+)"\]$/);
      return m ? (dirtyPills[m[1]] || []) : [];
    },
    querySelector: () => null,
    addEventListener: () => {},
  },
  setTimeout: () => 1,
  clearTimeout: () => {},
  setInterval: () => 1,
  clearInterval: () => {},
  fetch: async () => ({ ok: false }),
  confirm: () => true,
  console,
};
sBox.window = sBox;
vm.runInNewContext(settingsSrc, sBox);

// Verify password toggle flips input type & aria-pressed.
assert.strictEqual(sDom.tcpPassword.type, 'password');
sDom.tcpPasswordToggle.dispatch('click');
assert.strictEqual(sDom.tcpPassword.type, 'text');
assert.strictEqual(sDom.tcpPasswordToggle.getAttribute('aria-pressed'), 'true');
sDom.tcpPasswordToggle.dispatch('click');
assert.strictEqual(sDom.tcpPassword.type, 'password');

// Verify TCP status pill reflects tcp_listening & tcp_status_reason states.
sBox.fillDeviceSettings({ tcp_enabled: true, tcp_password_set: false, tcp_port: 7373, tcp_listening: false, tcp_client_connected: false, tcp_status_reason: 'password_not_set' });
assert(sDom.tcpStatusPill.textContent.includes('未设密码'), 'Unset password pill: ' + sDom.tcpStatusPill.textContent);
assert(sDom.tcpStatusPill.className.includes('warn'), 'Unset password pill should be warn');
assert(sDom.tcpPasswordHint.textContent.includes('7373'), 'Unset password hint mentions 7373');

sBox.fillDeviceSettings({ tcp_enabled: true, tcp_password_set: true, tcp_port: 7373, tcp_listening: true, tcp_client_connected: false, tcp_status_reason: 'listening' });
assert(sDom.tcpStatusPill.textContent.includes('7373'), 'Listening pill: ' + sDom.tcpStatusPill.textContent);
assert(sDom.tcpStatusPill.className.includes('good'), 'Listening pill should be good');
assert(sDom.tcpPasswordHint.textContent.includes('留空'), 'Set password hint mentions leave blank');

// Verify dirty tracker highlights modified card/button and clears after baseline capture.
sBox.fillTunerSettings({ volume: 80, deemphasis_us: 50, fm_bandwidth_khz: 0, am_bandwidth_khz: 4, agc_index: 2, audio_mode: 0, squelch_threshold_db: -1 });
assert.strictEqual(sDom.cardTuner.classList.contains('is-dirty'), false);
sDom.setVolume.value = '95';
sDom.setVolume.dispatch('input');
assert.strictEqual(sDom.cardTuner.classList.contains('is-dirty'), true, 'Tuner card should mark dirty on change');
assert.strictEqual(sDom.saveSettingsBtn.classList.contains('btn-dirty'), true, 'Save button should highlight dirty');
assert.strictEqual(sDom.dirtySummaryBtn.classList.contains('hidden'), false, 'Dirty summary bar should appear');
sBox.fillTunerSettings({ volume: 95, deemphasis_us: 50, fm_bandwidth_khz: 0, am_bandwidth_khz: 4, agc_index: 2, audio_mode: 0, squelch_threshold_db: -1 });
assert.strictEqual(sDom.cardTuner.classList.contains('is-dirty'), false, 'Dirty clears after save/fill');

// Verify toast shows on ok/err message.
sBox.msg('tunerMsg', '调谐设置已保存。', 'ok');
assert.strictEqual(sDom.settingsToast.textContent, '调谐设置已保存。');
assert(sDom.settingsToast.className.includes('show') && sDom.settingsToast.className.includes('ok'));

// 8. Test I2S pin templates, custom GPIO unlock, scope disclosure (!), and inactive auto-disable.
sBox.fillDeviceSettings({
  antenna_index: 1,
  digital_audio_gain_db: 4,
  has_i2s_audio: true,
  audio_i2s_active: true,
  audio_profile: 'tef-analog-adc',
  audio_profile_saved: 'tef-analog-adc',
  audio_profile_reboot_required: false,
  audio_i2s_pins: { bclk: 5, ws: 4, din: 6, mclk: 7 },
  audio_i2s_saved_pins: { bclk: 5, ws: 4, din: 6, mclk: 7 },
  audio_i2s_custom_pins: { bclk: 10, ws: 11, din: 12, mclk: -1 },
  audio_i2s_templates: {
    disabled: { bclk: -1, ws: -1, din: -1, mclk: -1, role: 'off', i2s_bits: 0, i2s_enabled: false },
    'tef-digital-i2s': { bclk: 5, ws: 4, din: 6, mclk: -1, role: 'slave', i2s_bits: 16, i2s_enabled: true },
    'tef-analog-adc': { bclk: 5, ws: 4, din: 6, mclk: 7, role: 'master', i2s_bits: 32, i2s_enabled: true },
    custom: { bclk: 10, ws: 11, din: 12, mclk: -1, role: 'slave', i2s_bits: 16, i2s_enabled: true },
  },
  audio_i2s_gpio_range: { min: 0, max: 48 },
  board_i2c_sda_pin: 8,
  board_i2c_scl_pin: 9,
});
assert.strictEqual(sDom.setAntenna.value, '1', 'Antenna synced inside Tuner & RF');
assert(sDom.i2sPinPills.innerHTML.includes('GPIO 7'), 'External ADC shows MCLK GPIO 7');
assert.strictEqual(sDom.i2sCustomPinsBox.classList.contains('hidden'), true, 'Custom GPIO box hidden for preset');
assert.strictEqual(sDom.i2sProcessingBlock.classList.contains('is-disabled'), false, 'Processing active when I2S active');

// Switch to custom -> unlocks 4 inputs & previews custom pins.
sDom.setInputProfile.value = 'custom';
sDom.setInputProfile.dispatch('change');
assert.strictEqual(sDom.i2sCustomPinsBox.classList.contains('hidden'), false, 'Custom GPIO box unlocked');
assert.strictEqual(sDom.setI2sBclk.disabled, false, 'Custom BCLK input unlocked');
assert(sDom.i2sPinPills.innerHTML.includes('GPIO 10'), 'Custom preview shows GPIO 10');

// Scope (!) button toggles detail drawer.
assert.strictEqual(sDom.i2sScopeDetail.classList.contains('hidden'), true);
sDom.i2sScopeInfoBtn.dispatch('click');
assert.strictEqual(sDom.i2sScopeDetail.classList.contains('hidden'), false, 'Scope detail opens on ! click');
assert.strictEqual(sDom.i2sScopeInfoBtn.getAttribute('aria-expanded'), 'true');

// Disabled I2S active state -> dims processing block and disables gain/DSP controls.
sBox.fillDeviceSettings({
  has_i2s_audio: true,
  audio_i2s_active: false,
  audio_profile: 'disabled',
  audio_profile_saved: 'disabled',
  audio_profile_reboot_required: false,
  audio_i2s_pins: { bclk: -1, ws: -1, din: -1, mclk: -1 },
  audio_i2s_saved_pins: { bclk: -1, ws: -1, din: -1, mclk: -1 },
});
assert.strictEqual(sDom.i2sProcessingBlock.classList.contains('is-disabled'), true, 'Processing dimmed when I2S disabled');
assert.strictEqual(sDom.i2sInactiveNotice.classList.contains('hidden'), false, 'Inactive notice shown');
assert.strictEqual(sDom.setDigitalAudioGain.disabled, true, 'Digital gain disabled when I2S off');
assert.strictEqual(sDom.saveDigitalGainBtn.disabled, true, 'Save gain button disabled when I2S off');
assert.strictEqual(sDom.audioEnhancerToggle.disabled, true, 'DSP toggle disabled when I2S off');

console.log('NODE_OK: syntax, i18n (' + htmlKeys.length + ' keys), settings UI interactions, I2S pin templates/scope, AIR sweep, and audiophile MPX analyzer verified');
"""
    tmp_js = ROOT / "build" / "_tmp_main_inline.js"
    tmp_settings_js = ROOT / "build" / "_tmp_settings_inline.js"
    tmp_system_js = ROOT / "build" / "_tmp_system_inline.js"
    tmp_js.parent.mkdir(parents=True, exist_ok=True)
    try:
        tmp_js.write_text(main_js, encoding="utf-8")
        tmp_settings_js.write_text(settings_js, encoding="utf-8")
        tmp_system_js.write_text(system_js, encoding="utf-8")
        res = subprocess.run(
            [
                "node", "-e", node_script,
                str(HTML_DIR / "common.js"), str(tmp_js), json.dumps(html_keys),
                str(tmp_settings_js), str(tmp_system_js),
            ],
            capture_output=True, text=True, check=False,
        )
        if res.returncode != 0:
            print(res.stdout)
            print(res.stderr, file=sys.stderr)
            sys.exit(res.returncode)
        print(res.stdout.strip())
    finally:
        for p in (tmp_js, tmp_settings_js, tmp_system_js):
            if p.exists():
                p.unlink()


def test_backend_air_sweep_wiring():
    web_c = (ROOT / "main" / "web_server.c").read_text(encoding="utf-8")
    spec_c = (ROOT / "components" / "tuner_frontend" / "tuner_spectrum.c").read_text(encoding="utf-8")
    check('strcasecmp(s, "AIR") == 0' in web_c and "*out = TEF_BAND_AIR" in web_c,
          "web_server.c parse_spectrum_band accepts AIR")
    check("tuner_controller_get_rds_stats" in web_c and '"block_bler"' in web_c and '"af_list"' in web_c and '"frames"' in web_c,
          "web_server.c exposes read-only RDS stats/BLER/AF/EON/raw frames")
    check('"rtplus"' in web_c and '"oda"' in web_c and '"tmc"' in web_c and '"di"' in web_c,
          "web_server.c exposes read-only RDS RT+/DI/ODA/TMC fields")
    check('"audio_i2s_templates"' in web_c and '"audio_i2s_pins"' in web_c
          and '"audio_i2s_saved_pins"' in web_c and '"audio_i2s_active"' in web_c,
          "web_server.c exposes read-only I2S templates and active/saved GPIO pin tables")
    check('\\"hi_sub_khz\\"' in web_c and '\\"oirt\\"' in web_c,
          "web_server.c exposes MPX OIRT flag and high-subcarrier spike metadata")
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
                "cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-O1", "-g",
                "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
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
