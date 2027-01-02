#pragma once

#include "esp_err.h"
#include "tef6686_patch.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Phase 3A IQ over soundcard patch design and truthful capability/cell
// metadata for TEF6686 V205/V102.
//
// Scope and verification status:
//   - The 48-bit patch word is one DSP instruction bundle stored at the
//     patch overlay address (V205: 0x6000 + item, V102: 0x3800 + item).
//   - TEF_IQ_LOWIF12 reuses the upstream, silicon-validated SSB detector and
//     scale tables verbatim. It produces a single real low-IF stream.
//   - TEF_IQ_STEREO_OFFSET and TEF_IQ_ZERO_IF use the same detector for I and
//     a second detector copy for Q. The Q phase offset (-0x4000, i.e. -pi/2
//     in the 16-bit full-turn phase circle) and the output-cell remap are
//     DRAFT / UNVERIFIED_ON_SILICON until calibrated on real hardware.
//   - These tables are intentionally isolated from tef6686_patch.c so
//     Phase 3B can register the PATCH_IQ variant and wire the audio path.

// Internal AM detector sample rate used by the upstream SSB patch.
#define TEF6686_IQ_DSP_SAMPLE_RATE_HZ 40612u
// Fixed UAC output rate of the existing audio bridge.
#define TEF6686_IQ_UAC_SAMPLE_RATE_HZ 48000u

// 16-bit full-turn phase units: one quarter turn = 0x4000 = 90 degrees.
#define TEF6686_IQ_PHASE_FULL_TURN 0x10000u
#define TEF6686_IQ_PHASE_QUARTER_TURN 0x4000u
#define TEF6686_IQ_PHASE_SHIFT_INVALID INT32_MIN

// Low-IF center frequency and stereo offset choices.
#define TEF6686_IQ_LOWIF12_OFFSET_HZ 12000
#define TEF6686_IQ_DEFAULT_STEREO_OFFSET_HZ 8000
#define TEF6686_IQ_ANALOG_MIN_OFFSET_HZ 6000

// Patch-budget figures verified from the upstream v3.0.0 tables.
// V205 can replace 161 polar + SSB/AIR variant entries; the union of entries
// available relative to basePatch205 is 261. V102 only has 65 entries beyond
// basePatch102, so it cannot carry a second detector copy.
#define TEF6686_IQ_V205_REPLACEABLE_SLOTS 261u
#define TEF6686_IQ_V102_REPLACEABLE_SLOTS 65u
#define TEF6686_IQ_V205_STEREO_OVERLAY_ENTRIES 29u

typedef enum {
    TEF_IQ_OFF = 0,
    // Real low-IF: L = R = real IF centered at +12 kHz.
    TEF_IQ_LOWIF12 = 1,
    // Complex low-IF: L = I, R = Q; center offset configurable (6/8/12 kHz).
    TEF_IQ_STEREO_OFFSET = 2,
    // Complex zero-IF: L = I, R = Q; center at 0 Hz (digital I2S only).
    TEF_IQ_ZERO_IF = 3,
    // Raw DSP-ring memory IQ copied per sample into fixed cells X[1EF0]=I,
    // X[1EF1]=Q, then routed to the audio source pointers (I2S + analog DAC).
    TEF_IQ_MEMORY = 4,
} tef_iq_mode_t;

#define TEF_IQ_MODE_BIT(mode) (1u << (unsigned)(mode))

typedef struct {
    uint16_t chip_version;
    // Bits for active modes only (LOWIF12/STEREO_OFFSET/ZERO_IF). OFF is
    // always supported by unloading the IQ variant.
    uint32_t supported_modes_mask;
    bool lowif12_supported;
    bool stereo_offset_supported;
    bool zero_if_supported;
    bool memory_iq_supported;
    // True when the mode is implemented by upstream silicon-validated tables.
    bool lowif12_verified_on_silicon;
    // True when the mode uses the draft Q-phase overlay in this module.
    bool stereo_modes_draft_on_silicon;
    uint32_t dsp_sample_rate_hz;
    uint32_t uac_sample_rate_hz;
    int32_t lowif_offset_hz;
    int32_t default_offset_hz;
    int32_t offset_choices_hz[4];
    uint8_t offset_choice_count;
    uint16_t variant_replaceable_slots;
    uint16_t stereo_overlay_entries;
    bool analog_path_supported;
    bool zero_if_requires_digital_i2s;
    bool requires_audio_enhancer_bypass;
    bool requires_tef_postprocessing_bypass;
} tef_iq_caps_t;

// Data-memory cells and patch-address facts for V205/V102.
// All addresses are DSP data-memory X[addr] cells unless suffixed _code_addr.
typedef struct {
    uint16_t chip_version;
    // AM detector hook cells (verified from upstream comments/tables).
    uint16_t amplitude;         // V205 X[0533], V102 X[051A]
    uint16_t phase;             // V205 X[050F], V102 X[04F6]
    uint16_t sound;             // V205 X[0518], V102 X[04FF]
    uint16_t shift_cell;        // V205 X[17B9], V102 X[07F9]
    uint16_t shift_input;       // V205 X[17B8], V102 X[07F8] (read by detector)
    uint16_t oscillator;        // V205 X[0D75], V102 X[0CDC] (scale routine)
    // Audio L/R source pointers and their factory restores.
    uint16_t audio_left_ptr;    // V205 X[18FC], V102 X[0751]
    uint16_t audio_right_ptr;   // V205 X[18FD], V102 X[0752]
    uint16_t audio_left_default;  // V205 0x18AD, V102 0x08F9
    uint16_t audio_right_default; // V205 0x18AE, V102 0x08FA
    // Two-channel output cells reused from the exclusive polar variant.
    uint16_t iq_out_l;          // V205 0x1A5E, V102 0x0D0E
    uint16_t iq_out_r;          // V205 0x1A5F, V102 0x0D0F
    // Scratch cell reserved for the draft Q phase (V205 only; -pi/2 offset).
    uint16_t memory_iq_i_cell;  // X[1EF0] fixed I cell for TEF_IQ_MEMORY
    uint16_t memory_iq_q_cell;  // X[1EF1] fixed Q cell for TEF_IQ_MEMORY
    uint16_t iq_phase_q;
    // Polar scratch map reused by the exclusive IQ variant.
    uint16_t polar_state;       // V205 0x1A50, V102 0x0D10
    uint16_t polar_buf;         // V205 0x1E40, V102 0x01C0
    uint16_t polar_coef;        // V205 0x1F00, V102 0x0280
    uint16_t polar_tab;         // V205 0x1F20, V102 0x02E0
    uint16_t polar_brows;       // V205 0x1F9C, V102 0x02A0
    uint16_t polar_trows;       // V205 0x1FB8, V102 0x0080
    uint16_t tone_cell;         // V205 0x17C3, V102 0x07FE
    uint16_t tone_step;         // V205 0x17C2, V102 0x07FD
    uint16_t sam_switch;        // V205 0x17C7, V102 0x0803
    // ROM-to-patch vector table and detector hook entry.
    uint16_t lut_base;          // X[0EA0]
    uint16_t lut_detector_entry;// V205 47, V102 29
    uint16_t lut_gain_entry;    // V205 46, V102 33 (must stay off for IQ)
    uint16_t lut_detector_on;   // V205 0x824D, V102 0x421D
    uint16_t lut_gain_on;       // V205 0x824B, V102 0x421B
    uint16_t lut_off;           // V205 0xDFFF, V102 0x3FFF
    // Patch overlay code addresses (verified from upstream call targets).
    uint16_t patch_code_base;       // V205 0x6000, V102 0x3800
    uint16_t detector_code_addr;    // V205 0x62C4, V102 0x3999
    uint16_t mode5_handler_code_addr; // V205 0x61CA, V102 0x3ABE
    uint16_t scale_helper_code_addr;  // V205 0x62B4, V102 0x3ACE
} tef_iq_cells_t;

#define TEF_IQ_MAX_PATCH_LAYERS 4

// Ordered overlay layers. The caller (Phase 3B patch loader) must apply them
// in order after basePatch/baseLut. LUT contains the upstream demod LUT; the
// runtime detector enable write is described by lut_detector_on/entry.
typedef struct {
    const tef_patch_word_t *patch_layers[TEF_IQ_MAX_PATCH_LAYERS];
    size_t patch_layer_counts[TEF_IQ_MAX_PATCH_LAYERS];
    size_t patch_layer_count;
    const tef_lut_word_t *lut;
    size_t lut_count;
    uint16_t patch_total_items;
    uint16_t lut_total_items;
    bool draft;
    const char *verification_note;
} tef_iq_patch_tables_t;

// Fill truthful capabilities for a detected chip patch version (102 or 205).
esp_err_t tef6686_iq_get_caps(uint16_t chip_version, tef_iq_caps_t *out);

// Return the ordered patch layers and LUT overrides for an IQ mode.
// TEF_IQ_OFF and TEF_IQ_MEMORY return an empty layer set (memory IQ uses the
// continuous live-hook variant instead). V102 stereo modes return
// ESP_ERR_NOT_SUPPORTED because its 65 spare entries cannot host the Q copy.
esp_err_t tef6686_iq_get_patch_tables(uint16_t chip_version, tef_iq_mode_t mode,
                                      tef_iq_patch_tables_t *out);

// Compute the signed per-sample phase advance for a desired IF offset.
// Units are 1/65536 turn, matching the upstream SetShift() scaling
// (offset_hz * 65536 / sample_rate_hz). mirrored negates the value, matching
// the upstream MW/air mirror rule. Returns TEF6686_IQ_PHASE_SHIFT_INVALID on
// zero sample rate or |offset_hz| >= sample_rate_hz / 2.
int32_t tef6686_iq_calc_shift_for_offset_hz(int32_t offset_hz, uint32_t sample_rate_hz,
                                            bool mirrored);

// Return the verified V205/V102 detector, routing, polar-scratch and LUT
// cells. Fails explicitly for unsupported chip versions or NULL output.
esp_err_t tef6686_iq_get_state_cells(uint16_t chip_version, tef_iq_cells_t *out);

// Human-readable mode name ("off", "lowif12", "stereo_offset", "zero_if", "memory").
const char *tef6686_iq_mode_name(tef_iq_mode_t mode);

// Merge the exclusive IQ layer set for the requested mode over the factory
// image and send patch + LUT blocks. V102 stereo modes return
// ESP_ERR_NOT_SUPPORTED through tef6686_iq_get_patch_tables().
esp_err_t tef_patch_send_iq(uint16_t chip_version, tef_iq_mode_t mode, bool fast,
                            const tef_patch_transport_t *transport);
