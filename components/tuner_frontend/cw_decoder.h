#pragma once

// Headless CW / RTTY / PSK31 decoder core ported from upstream TEF6686_ESP32
// cw.cpp without Arduino, TFT or GUI dependencies.
//
// The decoder consumes complex baseband I/Q samples from the TEF SSB tone
// filter (one sample pair per feed_sample call, typically every 1-2 ms).
// Host builds only need the pure feed API; the FreeRTOS sampling helper is
// compiled only when ESP_PLATFORM is defined and uses an injected reader
// callback so this module has no hard dependency on the tuner driver.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CW_DECODER_LINE_MAX 64
#define CW_DECODER_LINE_SLOTS 4
#define CW_DECODER_TEXT_RING_SIZE 256

#define CW_DECODER_OK 0
#define CW_DECODER_ERR_INVALID_ARG (-1)
#define CW_DECODER_ERR_NO_MEM (-2)
#define CW_DECODER_ERR_STATE (-3)

typedef enum {
    CW_DECODER_MODE_OFF = 0,
    CW_DECODER_MODE_CW,
    CW_DECODER_MODE_RTTY,
    CW_DECODER_MODE_PSK31,
} cw_decoder_mode_t;

typedef void (*cw_decoder_char_cb_t)(void *user_ctx, char c);
typedef void (*cw_decoder_line_cb_t)(void *user_ctx, const char *line);

typedef struct {
    cw_decoder_mode_t mode;
    // RTTY profile: 0 = 45.45 Bd / 170 Hz, 1 = 50 Bd / 450 Hz,
    // 2 = 75 Bd / 170 Hz.
    uint8_t rtty_mode;
    bool rtty_reverse;
    bool mirrored;
    cw_decoder_char_cb_t on_char;
    cw_decoder_line_cb_t on_line;
    void *user_ctx;
} cw_decoder_config_t;

typedef struct {
    cw_decoder_mode_t mode;
    float snr_db;
    float wpm;       // CW
    float offset_hz; // CW/PSK tone offset, RTTY uses shift_hz/tone_hz
    float baud;      // RTTY/PSK31
    float shift_hz;  // RTTY mark-space shift
    float tone_hz;   // RTTY center of mark/space
    uint32_t chars_decoded;
    uint32_t lines_emitted;
} cw_decoder_stats_t;

#ifdef ESP_PLATFORM
// Reader callback: return true when a new sample pair was produced.
// t_us must be monotonic and have microsecond resolution.
typedef bool (*cw_decoder_sample_reader_t)(void *reader_ctx,
                                           uint64_t *t_us,
                                           int16_t *i_val,
                                           int16_t *q_val);
#endif

// Internal algorithm state. Kept public so the decoder needs no heap
// allocation and can live in a static or task context.
typedef struct {
    bool down;
    bool pending;
    bool spaced;
    uint64_t changed_us;
    uint64_t edge_us;
    uint64_t mark_at_us;
    float level;
    float peak;
    float noise;
    float mean;
    float square;
    float offset_hz;
    uint16_t marks[12];
    uint16_t limit_ms;
    uint8_t mark_count;
    uint8_t code;
} cw_decoder_cw_state_t;

typedef struct {
    float level;
    float peak;
    float noise;
    float hz;
    float mark_hz;
    float space_hz;
    float mean;
    float square;
    bool mark;
    bool figures;
    bool receiving;
    int8_t bit;
    int sum;
    uint8_t code;
    uint64_t start_us;
    uint64_t char_at_us;
} cw_decoder_rtty_state_t;

typedef struct {
    float level;
    float peak;
    float noise;
    float hz;
    float mean;
    float square;
    float quality;
    float parts[16];
    float zi;
    float zq;
    float last_i;
    float last_q;
    uint64_t window_at_us;
    uint64_t last_window_at_us;
    uint64_t char_at_us;
    uint8_t border;
    bool summing;
    bool last;
    uint16_t bits;
} cw_decoder_psk_state_t;

typedef struct cw_decoder {
    cw_decoder_config_t config;
    cw_decoder_cw_state_t cw;
    cw_decoder_rtty_state_t rtty;
    cw_decoder_psk_state_t psk;

    bool has_prev;
    uint64_t prev_t_us;
    int16_t prev_i;
    int16_t prev_q;
    uint64_t last_t_us;

    char line_buf[CW_DECODER_LINE_MAX];
    uint8_t line_len;
    char line_history[CW_DECODER_LINE_SLOTS][CW_DECODER_LINE_MAX];
    uint8_t line_head;
    uint8_t line_count;

    char text_ring[CW_DECODER_TEXT_RING_SIZE];
    uint32_t text_head;
    uint32_t text_tail;
    uint32_t text_count;

    uint32_t chars_decoded;
    uint32_t lines_emitted;
    cw_decoder_stats_t stats;

    void *lock;
#ifdef ESP_PLATFORM
    void *task_handle;
    void *task_done;
    volatile bool task_running;
    cw_decoder_sample_reader_t sample_reader;
    void *reader_ctx;
#endif
} cw_decoder_t;

// Initialize and reset the decoder. cfg may be NULL for mode OFF defaults.
int cw_decoder_init(cw_decoder_t *ctx, const cw_decoder_config_t *cfg);

// Clear algorithm state, line history and pending text, keeping config.
void cw_decoder_reset(cw_decoder_t *ctx);

// Replace configuration and reset decoder state.
int cw_decoder_set_config(cw_decoder_t *ctx, const cw_decoder_config_t *cfg);

// Feed one complex baseband sample pair. Returns 0 on success.
int cw_decoder_feed_sample(cw_decoder_t *ctx,
                           uint64_t t_us,
                           int16_t i_val,
                           int16_t q_val);

// Copy the most recent lines (oldest first, including the active partial
// line as the last entry). lines must hold at least max_lines rows of
// CW_DECODER_LINE_MAX bytes. Returns the number of rows written.
int cw_decoder_get_lines(cw_decoder_t *ctx,
                         char lines[][CW_DECODER_LINE_MAX],
                         int max_lines);

// Drain pending decoded text into out (NUL-terminated). Returns byte count.
size_t cw_decoder_poll_text(cw_decoder_t *ctx, char *out, size_t out_size);

// Snapshot current decoder statistics.
void cw_decoder_get_stats(cw_decoder_t *ctx, cw_decoder_stats_t *out);

#ifdef ESP_PLATFORM
// Start/stop the FreeRTOS sampler task using an injected I/Q reader.
int cw_decoder_start_task(cw_decoder_t *ctx,
                          cw_decoder_sample_reader_t reader,
                          void *reader_ctx);
void cw_decoder_stop_task(cw_decoder_t *ctx);
#endif

#ifdef __cplusplus
}
#endif
