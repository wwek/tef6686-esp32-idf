#include "tef6686_iq_patch.h"
#include <string.h>

// Phase 3A IQ over soundcard patch design module (V205/V102).
//
// Verified facts from PE5PVB/TEF6686_ESP32 v3.0.0 (Tuner_Interface.cpp and the
// per-table comments) and from direct decoding of the 6-byte patch words:
//
// 1. Each 6-byte patch word is one 48-bit DSP instruction bundle. The first
//    16-bit word carries the primary op/register field, the middle 16-bit word
//    is the shared immediate/address, and the last 16-bit word carries the
//    secondary op/register field. Verified opcode examples used here:
//      F0 00 <imm16> 60 0R : MOVI rR, imm16 (e.g. 6008 -> r8 = pointer)
//      F0 00 <addr16> D2 80 : call subroutine (V205)
//      F0 00 <addr16> D0 80 : tail jump
//      F0 00 70 00 F0 00 : NOP sequence used by upstream hand-written patches
//    Do not interpret this file as a complete ISA definition; only the
//    specific byte patterns copied from upstream tables are silicon-verified.
//
// 2. Patch overlay address mapping (verified against branch targets):
//      V205: code address = 0x6000 + patch item index (1024 items)
//      V102: code address = 0x3800 + patch item index (1023 items)
//    Examples: V205 entry 47 -> 0x602F with call target 0x62C4 = item 708;
//    V102 entry 29 -> 0x381D with call target 0x3999 = item 409.
//
// 3. ROM-to-patch vector table at X[0EA0]:
//      V205 entry 47 = AM detector hook (ROM 0x024D), on value 0x824D;
//      V102 entry 29 = AM detector hook (ROM 0x021D), on value 0x421D.
//    Upstream Tuner_Patch_Mode() writes these values at runtime after the
//    demod LUT disables the factory detector, so the IQ runtime path must do
//    the same (or Phase 3B must integrate an equivalent LUT write).
//
// 4. AM detector cells:
//      V205: amplitude X[0533], phase X[050F], sound X[0518],
//            shift turn X[17B9], detector-read shift X[17B8]
//      V102: amplitude X[051A], phase X[04F6], sound X[04FF],
//            shift turn X[07F9], detector-read shift X[07F8]
//
// 5. Stereo output cells reused from the exclusive polar variant:
//      V205: X[1A5E] / X[1A5F] (POLAR_OUT = POLAR+14 = state base + 30)
//      V102: X[0D1E] / X[0D1F]
//    Note: docs/v3-and-iq-plan.md lists 0x0D0E/0x0D0F for V102. That is an
//    arithmetic slip (0x0D10 - 16 = 0x0D00, not 0x0CFF); upstream
//    PolarCell(POLAR_OUT) = (0x1A5E - 0x1A50) + 0x0D10 = 0x0D1E. The upstream
//    value is authoritative and is used throughout this module.
//
// 6. Audio routing pointers:
//      V205: X[18FC]/X[18FD], default X[18AD]/X[18AE]
//      V102: X[0751]/X[0752], default X[08F9]/X[08FA]
//
// Verification boundary:
//   - LOWIF12 uses the exact upstream demodPatch + ssbPatch + scalePatch stack
//     (the same detector and scale code that is already used on silicon for
//     SSB) and sets the mode-5 shift to +/-12 kHz. No new opcode is invented.
//   - STEREO_OFFSET/ZERO_IF need both I and Q. The I path is the verified
//     detector with its output address remapped. The Q path duplicates the
//     verified detector at free overlay entries and changes:
//       * its output immediate from 0x0518 to 0x1A5F (Q output cell);
//       * its phase input immediate from 0x050F to 0x1A40 (phase_q cell);
//     and adds a two-instruction DRAFT prelude at items 903..904. Those two
//     instructions are copied from verified encodings (demodPatch205[459]
//     with immediate 0x4000 and demodPatch205[462] verbatim) but the exact
//     register binding and phase_q write have NOT been measured on silicon.
//     They are explicitly DRAFT / UNVERIFIED_ON_SILICON; tef6686_iq_get_caps()
//     reports stereo_modes_draft_on_silicon = true and Phase 3B must keep
//     these modes gated behind explicit user selection until board validation.
//   - V102 only advertises LOWIF12. Its patch image has only 65 entries beyond
//     basePatch102 (versus 261 replaceable slots on V205), which cannot hold a
//     second detector copy plus calibration headroom; stereo modes return
//     ESP_ERR_NOT_SUPPORTED instead of silently degrading.

// Overlay applied after demodPatch205, ssbPatch205 and scalePatch205 for the
// V205 stereo-IQ candidate. Indices 903..927 are already reused by upstream
// ssbPatch205 for the CW/RTTY/PSK tone filter, which is unused in IQ mode.
// Control flow uses LUT trampoline 47 only as the entry stub: it calls the
// normal patch wrapper at 926, which calls the I detector at 708; item 728
// then stores X[1A5E] and returns to patch item 927, which tail-jumps into the
// Q detector at 903; item 925 finally returns to ROM. Calling from normal
// patch code pushes patch return addresses, unlike the LUT trampoline slot
// 0..63 whose CALL returns straight to ROM. This keeps I written before the Q
// copy clobbers r5/r8/r9/r10/r14. All Q-path instructions remain
// DRAFT / UNVERIFIED_ON_SILICON.
static const tef_patch_word_t iqStereoOverlay205[] = {
    { 47, {0xF0, 0x00, 0x63, 0x9E, 0xD2, 0x80} }, // DRAFT: LUT trampoline calls wrapper at 0x639E (index 926)
    { 726, {0xF0, 0x00, 0x1A, 0x5E, 0x60, 0x08} }, // I output cell X[1A5E] (candidate remap of 0x0518)
    { 727, {0xF0, 0x00, 0x70, 0x00, 0xF0, 0x00} }, // NOP delay slot before the 728 store
    { 728, {0xF0, 0x00, 0x30, 0x05, 0xD0, 0x08} }, // DRAFT: store I to X[1A5E], return to wrapper item 927
    { 903, {0xF0, 0x00, 0x40, 0x00, 0x60, 0x01} }, // DRAFT: load 0x4000 (pi/2 turn) into r1
    { 904, {0x80, 0x8A, 0x70, 0x00, 0xF0, 0x00} }, // DRAFT: phase offset step copied from demodPatch205[462]
    { 905, {0xF0, 0x00, 0x05, 0x33, 0x60, 0x08} }, // verbatim ssbPatch205[708]
    { 906, {0xF0, 0x00, 0x1A, 0x40, 0x60, 0x09} }, // DRAFT: phase input X[1A40] (was 0x050F); phase_q cell content unverified
    { 907, {0xF0, 0x00, 0x17, 0xB8, 0x60, 0x0A} }, // verbatim ssbPatch205[710]
    { 908, {0xF0, 0x00, 0x0F, 0xE0, 0x60, 0x0E} }, // verbatim ssbPatch205[711]
    { 909, {0xF0, 0x00, 0x20, 0x00, 0xF0, 0x00} }, // verbatim ssbPatch205[712]
    { 910, {0xF0, 0x00, 0x20, 0x11, 0xF0, 0x00} }, // verbatim ssbPatch205[713]
    { 911, {0xF0, 0x00, 0x20, 0x22, 0xF0, 0x00} }, // verbatim ssbPatch205[714]
    { 912, {0xF0, 0x00, 0x20, 0xA3, 0xF0, 0x00} }, // verbatim ssbPatch205[715]
    { 913, {0xF0, 0x00, 0x62, 0xB4, 0xD2, 0x80} }, // verbatim ssbPatch205[716]
    { 914, {0x80, 0x9A, 0x3F, 0xFF, 0x60, 0x05} }, // verbatim ssbPatch205[717]
    { 915, {0x80, 0x51, 0x30, 0x22, 0xF0, 0x00} }, // verbatim ssbPatch205[718]
    { 916, {0x8A, 0x28, 0x70, 0x00, 0xF0, 0x00} }, // verbatim ssbPatch205[719]
    { 917, {0x80, 0x00, 0x70, 0x00, 0xF0, 0x00} }, // verbatim ssbPatch205[720]
    { 918, {0xF0, 0x00, 0x30, 0x60, 0xF0, 0x00} }, // verbatim ssbPatch205[721]
    { 919, {0xF0, 0x00, 0x31, 0x61, 0xF0, 0x00} }, // verbatim ssbPatch205[722]
    { 920, {0xF0, 0x00, 0x31, 0xE4, 0xC0, 0x12} }, // verbatim ssbPatch205[723]
    { 921, {0xF0, 0x00, 0x70, 0x00, 0xF0, 0x00} }, // verbatim ssbPatch205[724]
    { 922, {0xF0, 0x00, 0x20, 0x65, 0xF0, 0x00} }, // verbatim ssbPatch205[725]
    { 923, {0xF0, 0x00, 0x1A, 0x5F, 0x60, 0x08} }, // DRAFT: Q output cell X[1A5F] (was 0x0518)
    { 924, {0xF0, 0x00, 0x70, 0x00, 0xF0, 0x00} }, // verbatim ssbPatch205[727]
    { 925, {0xF0, 0x00, 0x30, 0x05, 0x8D, 0xC2} }, // DRAFT: store Q to X[1A5F] and return to ROM
    { 926, {0xF0, 0x00, 0x62, 0xC4, 0xD2, 0x80} }, // DRAFT: normal patch call to I detector at 0x62C4 (index 708)
    { 927, {0xF0, 0x00, 0x63, 0x87, 0xD0, 0x80} }, // DRAFT: tail jump to Q detector at 0x6387 (index 903)
};
static const size_t iqStereoOverlay205Count =
    sizeof(iqStereoOverlay205) / sizeof(iqStereoOverlay205[0]);
_Static_assert(sizeof(iqStereoOverlay205) / sizeof(iqStereoOverlay205[0]) ==
                   TEF6686_IQ_V205_STEREO_OVERLAY_ENTRIES,
               "TEF6686_IQ_V205_STEREO_OVERLAY_ENTRIES does not match overlay table size");

static const char *const s_mode_names[] = {
    "off",
    "lowif12",
    "stereo_offset",
    "zero_if",
    "memory",
};

const char *tef6686_iq_mode_name(tef_iq_mode_t mode)
{
    if ((unsigned)mode <= (unsigned)TEF_IQ_MEMORY) {
        return s_mode_names[(unsigned)mode];
    }
    return "unknown";
}

static bool iq_version_valid(uint16_t chip_version)
{
    return chip_version == 102 || chip_version == 205;
}

esp_err_t tef6686_iq_get_caps(uint16_t chip_version, tef_iq_caps_t *out)
{
    if (!out) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!iq_version_valid(chip_version)) {
        return ESP_ERR_INVALID_ARG;
    }

    memset(out, 0, sizeof(*out));
    out->chip_version = chip_version;
    out->dsp_sample_rate_hz = TEF6686_IQ_DSP_SAMPLE_RATE_HZ;
    out->uac_sample_rate_hz = TEF6686_IQ_UAC_SAMPLE_RATE_HZ;
    out->lowif_offset_hz = TEF6686_IQ_LOWIF12_OFFSET_HZ;
    out->lowif12_supported = true;
    out->lowif12_verified_on_silicon = true;
    out->memory_iq_supported = true;
    out->supported_modes_mask = TEF_IQ_MODE_BIT(TEF_IQ_MEMORY);
    out->analog_path_supported = true;
    out->zero_if_requires_digital_i2s = true;
    out->requires_audio_enhancer_bypass = true;
    out->requires_tef_postprocessing_bypass = true;
    out->offset_choices_hz[0] = 6000;
    out->offset_choices_hz[1] = 8000;
    out->offset_choices_hz[2] = 12000;
    out->offset_choice_count = 3;

    if (chip_version == 205) {
        out->supported_modes_mask |= TEF_IQ_MODE_BIT(TEF_IQ_LOWIF12) |
                                     TEF_IQ_MODE_BIT(TEF_IQ_STEREO_OFFSET) |
                                     TEF_IQ_MODE_BIT(TEF_IQ_ZERO_IF);
        out->stereo_offset_supported = true;
        out->zero_if_supported = true;
        out->stereo_modes_draft_on_silicon = true;
        out->default_offset_hz = TEF6686_IQ_DEFAULT_STEREO_OFFSET_HZ;
        out->variant_replaceable_slots = TEF6686_IQ_V205_REPLACEABLE_SLOTS;
        out->stereo_overlay_entries = TEF6686_IQ_V205_STEREO_OVERLAY_ENTRIES;
    } else {
        // V102: only the verified low-IF path fits its 65 replaceable slots;
        // TEF_IQ_MEMORY reuses the existing live hook slots.
        out->supported_modes_mask |= TEF_IQ_MODE_BIT(TEF_IQ_LOWIF12);
        out->stereo_offset_supported = false;
        out->zero_if_supported = false;
        out->stereo_modes_draft_on_silicon = false;
        out->default_offset_hz = TEF6686_IQ_LOWIF12_OFFSET_HZ;
        out->offset_choices_hz[0] = TEF6686_IQ_LOWIF12_OFFSET_HZ;
        out->offset_choice_count = 1;
        out->variant_replaceable_slots = TEF6686_IQ_V102_REPLACEABLE_SLOTS;
        out->stereo_overlay_entries = 0;
    }
    return ESP_OK;
}

static void iq_set_layer(tef_iq_patch_tables_t *out,
                         const tef_patch_word_t *patch, size_t count)
{
    const size_t index = out->patch_layer_count;
    if (index >= TEF_IQ_MAX_PATCH_LAYERS) {
        return;
    }
    out->patch_layers[index] = patch;
    out->patch_layer_counts[index] = count;
    out->patch_layer_count++;
}

esp_err_t tef6686_iq_get_patch_tables(uint16_t chip_version, tef_iq_mode_t mode,
                                      tef_iq_patch_tables_t *out)
{
    if (!out || !iq_version_valid(chip_version)) {
        return ESP_ERR_INVALID_ARG;
    }
    if ((unsigned)mode > (unsigned)TEF_IQ_MEMORY) {
        return ESP_ERR_INVALID_ARG;
    }

    memset(out, 0, sizeof(*out));
    out->patch_total_items = (chip_version == 205) ? TEF_PATCH_V205_TOTAL_ITEMS
                                                   : TEF_PATCH_V102_TOTAL_ITEMS;
    out->lut_total_items = TEF_PATCH_LUT_TOTAL_ITEMS;

    if (mode == TEF_IQ_OFF) {
        out->verification_note = "IQ off: no overlay; restore NORMAL variant";
        return ESP_OK;
    }
    if (mode == TEF_IQ_MEMORY) {
        out->verification_note =
            "memory: continuous live-hook variant writes X[1EF0]/X[1EF1]; "
            "no new opcode, not yet measured on silicon";
        return ESP_OK;
    }

    if (chip_version == 205) {
        iq_set_layer(out, demodPatch205, demodPatch205Count);
        iq_set_layer(out, ssbPatch205, ssbPatch205Count);
        iq_set_layer(out, scalePatch205, scalePatch205Count);
        out->lut = demodLut205;
        out->lut_count = demodLut205Count;
        if (mode == TEF_IQ_LOWIF12) {
            out->draft = false;
            out->verification_note =
                "lowif12: verified upstream SSB detector/scale tables, no new opcode; "
                "set mode-5 shift for +/-12 kHz, route mono sound or L=R=IF";
        } else {
            iq_set_layer(out, iqStereoOverlay205, iqStereoOverlay205Count);
            out->draft = true;
            out->verification_note =
                "stereo IQ: I detector verified; Q detector copy, phase-0x4000 prelude "
                "(items 903..904) and output remaps are DRAFT/UNVERIFIED_ON_SILICON";
        }
        return ESP_OK;
    }

    // V102: 65 replaceable entries beyond basePatch102; only low-IF is
    // supported using the upstream SSB detector and scale tables verbatim.
    if (mode != TEF_IQ_LOWIF12) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    iq_set_layer(out, demodPatch102, demodPatch102Count);
    iq_set_layer(out, ssbPatch102, ssbPatch102Count);
    iq_set_layer(out, scalePatch102, scalePatch102Count);
    out->lut = demodLut102;
    out->lut_count = demodLut102Count;
    out->draft = false;
    out->verification_note =
        "V102 lowif12: verified upstream SSB detector/scale tables; stereo IQ not "
        "supported within the 65 replaceable slots";
    return ESP_OK;
}

int32_t tef6686_iq_calc_shift_for_offset_hz(int32_t offset_hz, uint32_t sample_rate_hz,
                                            bool mirrored)
{
    if (sample_rate_hz < 2u) {
        return TEF6686_IQ_PHASE_SHIFT_INVALID;
    }
    const int32_t half_rate = (int32_t)(sample_rate_hz / 2u);
    if (offset_hz <= -half_rate || offset_hz >= half_rate) {
        return TEF6686_IQ_PHASE_SHIFT_INVALID;
    }
    const int32_t effective = mirrored ? -offset_hz : offset_hz;
    // Match upstream integer truncation: shift = shift * 65536 / 40612.
    return (int32_t)(((int64_t)effective * 65536LL) / (int64_t)sample_rate_hz);
}

esp_err_t tef6686_iq_get_state_cells(uint16_t chip_version, tef_iq_cells_t *out)
{
    if (!out) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!iq_version_valid(chip_version)) {
        return ESP_ERR_INVALID_ARG;
    }

    memset(out, 0, sizeof(*out));
    out->chip_version = chip_version;
    out->lut_base = 0x0EA0;

    if (chip_version == 205) {
        out->amplitude = 0x0533;
        out->phase = 0x050F;
        out->sound = 0x0518;
        out->shift_cell = 0x17B9;
        out->shift_input = 0x17B8;
        out->oscillator = 0x0D75;
        out->audio_left_ptr = 0x18FC;
        out->audio_right_ptr = 0x18FD;
        out->audio_left_default = 0x18AD;
        out->audio_right_default = 0x18AE;
        out->iq_out_l = 0x1A5E;
        out->iq_out_r = 0x1A5F;
        out->memory_iq_i_cell = 0x1EF0;
        out->memory_iq_q_cell = 0x1EF1;
        out->iq_phase_q = 0x1A40;
        out->polar_state = 0x1A50;
        out->polar_buf = 0x1E40;
        out->polar_coef = 0x1F00;
        out->polar_tab = 0x1F20;
        out->polar_brows = 0x1F9C;
        out->polar_trows = 0x1FB8;
        out->tone_cell = 0x17C3;
        out->tone_step = 0x17C2;
        out->sam_switch = 0x17C7;
        out->lut_detector_entry = 47;
        out->lut_gain_entry = 46;
        out->lut_detector_on = 0x824D;
        out->lut_gain_on = 0x824B;
        out->lut_off = 0xDFFF;
        out->patch_code_base = 0x6000;
        out->detector_code_addr = 0x62C4;
        out->mode5_handler_code_addr = 0x61CA;
        out->scale_helper_code_addr = 0x62B4;
    } else {
        out->amplitude = 0x051A;
        out->phase = 0x04F6;
        out->sound = 0x04FF;
        out->shift_cell = 0x07F9;
        out->shift_input = 0x07F8;
        out->oscillator = 0x0CDC;
        out->audio_left_ptr = 0x0751;
        out->audio_right_ptr = 0x0752;
        out->audio_left_default = 0x08F9;
        out->audio_right_default = 0x08FA;
        out->iq_out_l = 0x0D1E;
        out->iq_out_r = 0x0D1F;
        out->memory_iq_i_cell = 0x1EF0;
        out->memory_iq_q_cell = 0x1EF1;
        out->iq_phase_q = 0; // Not populated: V102 stereo IQ is unsupported.
        out->polar_state = 0x0D10;
        out->polar_buf = 0x01C0;
        out->polar_coef = 0x0280;
        out->polar_tab = 0x02E0;
        out->polar_brows = 0x02A0;
        out->polar_trows = 0x0080;
        out->tone_cell = 0x07FE;
        out->tone_step = 0x07FD;
        out->sam_switch = 0x0803;
        out->lut_detector_entry = 29;
        out->lut_gain_entry = 33;
        out->lut_detector_on = 0x421D;
        out->lut_gain_on = 0x421B;
        out->lut_off = 0x3FFF;
        out->patch_code_base = 0x3800;
        out->detector_code_addr = 0x3999;
        out->mode5_handler_code_addr = 0x3ABE;
        out->scale_helper_code_addr = 0x3ACE;
    }
    return ESP_OK;
}
