// Network audio (RTP/UDP L16) sender. Mirrors the design in
// docs/rtp-udp-network-audio-design.md: a non-blocking consumer on audio_task
// feeds a fixed-size ring; an independent rtp_tx_task drains it, builds RTP L16
// packets and pushes them to a single UDP receiver. USB UAC is never blocked.
#pragma once

#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    bool     running;
    bool     test_tone;
    uint32_t packets_sent;
    uint32_t send_errors;
    uint32_t ring_drops;
    uint32_t ring_high_watermark;   // bytes
    char     last_peer[48];         // "host:port"
    char     last_error[32];
} net_audio_diagnostics_t;

// Start sending RTP/UDP to host:port. Creates the ring, socket and rtp_tx_task.
// Idempotent: if already running to the same peer, returns ESP_OK; if running
// to a different peer, it restarts the stream. Safe to call at runtime (no
// reboot required). host must be non-NULL and non-empty.
esp_err_t net_audio_start(const char *host, uint16_t port);

// Stop sending and release the socket/task/ring. Idempotent.
esp_err_t net_audio_stop(void);

// True while the RTP sender task is active.
bool net_audio_is_running(void);

// Test-tone mode: when enabled, the sender ignores the tuner audio ring and
// emits a multi-stage calibration tone (stereo separation / level / sweep /
// beats) so the full RTP→receiver chain can be verified without an FM signal.
// Toggling is instant (no restart). Returns the new state.
bool net_audio_set_test_tone(bool enabled);
bool net_audio_test_tone_enabled(void);

// Fill diagnostics for Web/USB status output.
void net_audio_get_diagnostics(net_audio_diagnostics_t *diag);
