// Pure-C 40 kHz complex I/Q spectrum and waterfall processor.
// Ported from DXChat team L15 (IqSpectrum.h / LiveScope.h, GPL-3.0).
// Host-compilable with zero ESP-IDF dependencies.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define IQ_SPEC_FFT_N         256U
#define IQ_SPEC_DETAIL_BINS   (2U * IQ_SPEC_FFT_N) // 512 bins
#define IQ_SCOPE_SPAN_HZ      40000
#define IQ_SCOPE_POINTS       501U // 80 Hz spacing across 40 kHz
#define IQ_SCOPE_PITCH_HZ     80
#define IQ_SCOPE_WIDTH        318U
#define IQ_SCOPE_ROWS         78U
#define IQ_SCOPE_PAGES        3U
#define IQ_SCOPE_PER_PAGE     (IQ_SCOPE_ROWS / IQ_SCOPE_PAGES)
#define IQ_SCOPE_PACKED_BYTES ((IQ_SCOPE_POINTS + 1U) / 2U)

typedef struct {
    int32_t dial_hz;
    int32_t center_hz;
    uint32_t twice_rate; // 84375 (42187.5 Hz) or 81250 (40625 Hz)
    bool inverted;
    bool half_block;
    int16_t iq[2U * IQ_SPEC_FFT_N];
} iq_spectrum_block_t;

typedef struct {
    int32_t center;
    int16_t delta;
    uint8_t packed[IQ_SCOPE_PACKED_BYTES]; // 4-bit color index per point (0..15)
} iq_scope_row_t;

typedef struct {
    // 512-point detail FFT scratch
    float re[IQ_SPEC_DETAIL_BINS];
    float im[IQ_SPEC_DETAIL_BINS];
    uint8_t raw_bins[IQ_SPEC_DETAIL_BINS];

    // Paginated waterfall history (supports PSRAM-optional low-RAM ESP32)
    iq_scope_row_t *history[IQ_SCOPE_PAGES];
    int capacity;
    int head;
    int count;

    // RF-grid anchored state
    int32_t base_dial;
    int32_t bias;
    int32_t center;
    int32_t dial;
    int32_t origin;
    uint32_t twice_rate;
    bool reverse;
    bool has_bias;

    // Display parameters
    int zoom;       // 0=40k, 1=20k, 2=10k, 3=5k
    int look;       // 0=paper, 1=cobalt, 2=amber
    int sideband;   // -1=LSB, 0=DSB/AM, +1=USB
    int filter_hz;
    int first_px;
    int last_px;

    // Temporal smoothing state
    float rolloff;
    float peak_db;
    float floor_dbfs;   // Estimated noise floor in dBFS
    float peak_snr_db;  // Highest bin SNR above noise floor (dB)
    float average[IQ_SCOPE_POINTS];
    uint8_t profile[IQ_SCOPE_POINTS]; // 0..255 trace height across full 40 kHz
    int16_t levels[IQ_SCOPE_POINTS];  // Q4 dB above noise floor
    uint8_t trail[IQ_SCOPE_POINTS];   // 0..240 waterfall persistence
    uint8_t trace[IQ_SCOPE_WIDTH];    // Zoomed/panned 318 px trace (0..255)
    int32_t axis[IQ_SCOPE_WIDTH];
    int32_t start_q[IQ_SCOPE_ROWS];
    uint16_t palette[61];
    int palette_index;
} iq_scope_t;

// Forward radix-2 complex FFT (unnormalized, n must be power of two).
void iq_fft_complex(float *re, float *im, int n);

// Compute 512-bin adaptive cosine-taper + 15% Hann spectrum in half-dB steps
// (1 = <=-127 dBFS, 255 = 0 dBFS).
void iq_spectrum_compute_detail(float *re, float *im, const int16_t *iq,
                                bool inverted, bool half_block, uint8_t *out);

// Initialize / release scope history. Caller may supply a custom page allocator
// (e.g. PSRAM-preferred with internal DRAM fallback on ESP32). NULL uses calloc/free.
bool iq_scope_init(iq_scope_t *s,
                   void *(*alloc_fn)(uint32_t size),
                   void (*free_fn)(void *ptr));
void iq_scope_deinit(iq_scope_t *s, void (*free_fn)(void *ptr));

// Feed one captured complex IQ block. Returns true if accepted into history.
bool iq_scope_push(iq_scope_t *s, const iq_spectrum_block_t *block);

// Instant RF-grid pan without new capture or FFT reset.
bool iq_scope_pan_to(iq_scope_t *s, int32_t dial_hz);
void iq_scope_set_zoom(iq_scope_t *s, unsigned zoom);
void iq_scope_style(iq_scope_t *s, int theme, int sideband, int filter_hz);
int iq_scope_span_hz(const iq_scope_t *s);
int32_t iq_scope_view_start_hz(const iq_scope_t *s);
int iq_scope_cursor_px(const iq_scope_t *s);

// Decode one waterfall row (0 = newest) into 318 RGB565 pixels.
void iq_scope_render_waterfall_row(const iq_scope_t *s, uint16_t *line,
                                   int age, uint16_t background);

// Extract 4-bit color index (0..15) for a given point (0..500) in row age.
int iq_scope_row_code(const iq_scope_t *s, int age, int point_idx);

#ifdef __cplusplus
}
#endif
