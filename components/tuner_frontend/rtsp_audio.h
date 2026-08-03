// Minimal RTSP session control for network audio.
// Drives the existing RTP/UDP L16 pusher (net_audio) on PLAY/TEARDOWN.
// Not SAT>IP: no MPEG-TS, no MP2, no tune-via-RTSP.
#pragma once

#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>

#define RTSP_AUDIO_PORT_DEFAULT 8554

typedef struct {
    bool     listening;
    bool     session_ready;   // SETUP done
    bool     playing;         // PLAY active (net_audio should be running)
    uint16_t listen_port;
    char     peer[48];        // "ip:rtp_port" after SETUP/PLAY
    char     session[16];
} rtsp_audio_diagnostics_t;

// Start the RTSP listen task on `port`. Idempotent for the same port.
// Hot-restartable: changing port stops and rebinds.
esp_err_t rtsp_audio_start(uint16_t port);

// Stop listening; TEARDOWN any active session and stop net_audio if this
// module started it.
esp_err_t rtsp_audio_stop(void);

bool rtsp_audio_is_listening(void);
bool rtsp_audio_is_playing(void);

void rtsp_audio_get_diagnostics(rtsp_audio_diagnostics_t *diag);
