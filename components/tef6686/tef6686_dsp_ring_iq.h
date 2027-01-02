// Non-intrusive 40 kHz pre-channel-filter complex I/Q capture engine.
// Ported from DXChat team L15 (LiveLocate.h / LiveRadio.cpp, GPL-3.0).
// Captures 128 complex int16 pairs (~3.15 ms window at 40.625 kHz / ~3.03 ms at
// 42.1875 kHz) directly from TEF6686 DSP RAM via 0xFA 0x81 block reads without
// touching the audio output path or requiring I2S.
// NOTE: V102 uses fixed ring cells from L15; V205 uses dynamic runtime probing
// and is EXPERIMENTAL / UNVERIFIED ON LOCAL V205 SILICON.
// Pure C with injected I2C ops so it is host-testable without ESP-IDF headers.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TEF_DSP_RING_IQ_PAIRS          128U
#define TEF_DSP_RING_IQ_WORDS          (TEF_DSP_RING_IQ_PAIRS * 2U)
#define TEF_DSP_RING_IQ_GUARD_LEFT     0x2E61U
#define TEF_DSP_RING_IQ_GUARD_RIGHT    0x52B3U

// Slow patch/slot/guard re-verification cadence (blocks between full checks).
#ifndef TEF_DSP_RING_IQ_VERIFY_PERIOD
#define TEF_DSP_RING_IQ_VERIFY_PERIOD  16U
#endif
// Number of 4-word groups read while holding the bus lock once.
#ifndef TEF_DSP_RING_IQ_READ_BATCH
#define TEF_DSP_RING_IQ_READ_BATCH     16U
#endif
// Words per 0xFA 0x81 block read (4, 8, or 16). Default 4 preserves the
// legacy 8-byte behavior; Kconfig or a -D override selects wide bursts.
#ifndef TEF_DSP_RING_IQ_BURST_WORDS
#ifdef CONFIG_TEF_DSP_RING_IQ_BURST_WORDS
#define TEF_DSP_RING_IQ_BURST_WORDS    CONFIG_TEF_DSP_RING_IQ_BURST_WORDS
#else
#define TEF_DSP_RING_IQ_BURST_WORDS    4U
#endif
#endif

typedef struct {
    int32_t center_hz;
    uint32_t twice_rate; // 84375 (42187.5 Hz) or 81250 (40625 Hz)
    bool inverted;       // True when center_hz >= 2.3 MHz (sideband mirror)
    int16_t iq[TEF_DSP_RING_IQ_WORDS];
} tef_dsp_ring_iq_raw_t;

typedef struct {
    void *ctx;
    bool (*read_mem)(void *ctx, uint16_t addr, uint16_t *out);
    bool (*write_mem)(void *ctx, uint16_t addr, uint16_t value);
    bool (*write_mem_fast)(void *ctx, uint16_t addr, uint16_t value);
    // Read `words` consecutive 16-bit DSP words (4, 8, or 16) starting at addr.
    bool (*read_burst)(void *ctx, uint16_t addr, int16_t *out, uint16_t words, bool v205);
    // Optional runtime burst size override (4, 8, or 16); 0 uses the build default.
    uint16_t burst_words;
    void (*delay_ms)(void *ctx, uint32_t ms);
    void (*delay_us)(void *ctx, uint32_t us);
    uint32_t (*now_ms)(void *ctx);
    uint32_t (*now_us)(void *ctx);
    // Optional bus lock held across each batch of block-read bursts.
    void (*lock)(void *ctx);
    void (*unlock)(void *ctx);
} tef_dsp_ring_iq_ops_t;

typedef struct {
    bool armed;
    bool failed;
    bool v205;
    bool nfm;
    bool ssb_patch;
    bool vector_saved;
    bool gain_saved;
    uint16_t chip_version;
    uint32_t generation;
    uint16_t slot;
    uint16_t inactive;
    uint16_t tap;
    uint16_t clock_cell;
    uint16_t old_gain;
    uint16_t old_vector;
    uint32_t pointers; // (i_cell << 16) | q_cell on V205
    int32_t center_hz;
    uint16_t rate_word;
    uint32_t next_ms;
    uint32_t frames;
    uint32_t poll_count;
    bool verify_next;
    int last_error;
} tef_dsp_ring_iq_ctx_t;

void tef_dsp_ring_iq_init(tef_dsp_ring_iq_ctx_t *ctx);

// Probe V205 decimator ring pointer cells dynamically (read-only).
bool tef_dsp_ring_iq_locate_v205(const tef_dsp_ring_iq_ops_t *ops,
                             uint16_t *out_i_cell, uint16_t *out_q_cell);

// Arm the DSP capture hook and run guard/trial/rate self-checks.
// Expects the active patch image to already include TEF_PATCH_LIVE.
bool tef_dsp_ring_iq_begin(tef_dsp_ring_iq_ctx_t *ctx, const tef_dsp_ring_iq_ops_t *ops,
                       uint16_t chip_version, uint32_t generation,
                       bool nfm, bool ssb_patch);

// Arm the continuous audio variant of the hook. It uses the same validation
// as tef_dsp_ring_iq_begin() but skips the 128-pair snapshot trial because the
// patched hook writes every sample pair to the fixed cells X[1EF0]/X[1EF1].
bool tef_dsp_ring_iq_audio_begin(tef_dsp_ring_iq_ctx_t *ctx, const tef_dsp_ring_iq_ops_t *ops,
                             uint16_t chip_version, uint32_t generation,
                             bool nfm, bool ssb_patch);

// Trigger one 128-pair capture and burst-read it into out.
// Returns true only when a complete, validated, non-constant frame is ready.
bool tef_dsp_ring_iq_poll(tef_dsp_ring_iq_ctx_t *ctx, const tef_dsp_ring_iq_ops_t *ops,
                      uint32_t active_generation, int32_t center_hz,
                      bool force_now, tef_dsp_ring_iq_raw_t *out);

// Safely disarm the hook and restore saved DSP words when still on the same patch.
void tef_dsp_ring_iq_end(tef_dsp_ring_iq_ctx_t *ctx, const tef_dsp_ring_iq_ops_t *ops,
                     uint32_t active_generation);

#ifdef __cplusplus
}
#endif
