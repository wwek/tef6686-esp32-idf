/*  SPDX-License-Identifier: GPL-3.0-or-later
 *
 *  TEF6686 Headless STM32F072C8T6 Firmware (PE5PVB v3.0.0 SSB/IQ DSP)
 *  Derived from FM-DX Tuner (Copyright (C) 2024-2025 Konrad Kosmatka).
 *  STM32F072C8T6 + TEF6686 adaptation and modifications by wwek.
 */

#include <stdbool.h>
#include "../Config.h"
#include <tusb.h>

#define AUDIO_CHANNELS (CFG_TUD_AUDIO_FUNC_1_N_CHANNELS_TX + 1)

/* Match 2-channel stereo descriptor (FL + FR) so Windows/macOS UAC2 drivers agree. */
static const audio_desc_channel_cluster_t s_cluster = {
    .bNrChannels = CFG_TUD_AUDIO_FUNC_1_N_CHANNELS_TX,
    .bmChannelConfig = (audio_channel_config_t)(AUDIO_CHANNEL_CONFIG_FRONT_LEFT |
                                                AUDIO_CHANNEL_CONFIG_FRONT_RIGHT),
    .iChannelNames = 0
};

static const uint8_t s_clk_valid = 1;
static const uint32_t s_sample_rate = CFG_TUD_AUDIO_FUNC_1_SAMPLE_RATE;
static audio_control_range_4_n_t(1) s_sample_range = {
    .wNumSubRanges = 1,
    .subrange[0] = {
        .bMin = CFG_TUD_AUDIO_FUNC_1_SAMPLE_RATE,
        .bMax = CFG_TUD_AUDIO_FUNC_1_SAMPLE_RATE,
        .bRes = 0
    }
};

static uint8_t s_mute[AUDIO_CHANNELS];
static int16_t s_volume[AUDIO_CHANNELS];
static const audio_control_range_2_n_t(1) s_volume_range = {
    .wNumSubRanges = 1,
    .subrange[0] = { .bMin = 0, .bMax = 0, .bRes = 1 }
};

bool tud_audio_get_req_entity_cb(uint8_t rhport,
                                 tusb_control_request_t const *p_request)
{
    const uint8_t ctrl_sel = TU_U16_HIGH(p_request->wValue);
    const uint8_t ch = TU_U16_LOW(p_request->wValue);
    const uint8_t entity = TU_U16_HIGH(p_request->wIndex);

    if (entity == 1U) {
        if (ctrl_sel == AUDIO_TE_CTRL_CONNECTOR) {
            return tud_audio_buffer_and_schedule_control_xfer(
                rhport, p_request, (void *)&s_cluster, sizeof(s_cluster));
        }
        return false;
    }

    if (entity == 2U && ch < AUDIO_CHANNELS) {
        if (ctrl_sel == AUDIO_FU_CTRL_MUTE && p_request->bRequest == AUDIO_CS_REQ_CUR) {
            return tud_control_xfer(rhport, p_request, &s_mute[ch], sizeof(s_mute[ch]));
        }
        if (ctrl_sel == AUDIO_FU_CTRL_VOLUME) {
            if (p_request->bRequest == AUDIO_CS_REQ_CUR) {
                return tud_control_xfer(rhport, p_request, &s_volume[ch], sizeof(s_volume[ch]));
            }
            if (p_request->bRequest == AUDIO_CS_REQ_RANGE) {
                return tud_audio_buffer_and_schedule_control_xfer(
                    rhport, p_request, (void *)&s_volume_range, sizeof(s_volume_range));
            }
        }
        return false;
    }

    if (entity == 4U) {
        if (ctrl_sel == AUDIO_CS_CTRL_SAM_FREQ) {
            if (p_request->bRequest == AUDIO_CS_REQ_CUR) {
                return tud_audio_buffer_and_schedule_control_xfer(
                    rhport, p_request, (void *)&s_sample_rate, sizeof(s_sample_rate));
            }
            if (p_request->bRequest == AUDIO_CS_REQ_RANGE) {
                return tud_audio_buffer_and_schedule_control_xfer(
                    rhport, p_request, (void *)&s_sample_range, sizeof(s_sample_range));
            }
        } else if (ctrl_sel == AUDIO_CS_CTRL_CLK_VALID) {
            return tud_audio_buffer_and_schedule_control_xfer(
                rhport, p_request, (void *)&s_clk_valid, sizeof(s_clk_valid));
        }
    }

    return false;
}

/* Handle host SET_CUR requests for RW MUTE/VOLUME on Feature Unit (entity 2)
 * and accept fixed 48 kHz SET_CUR on Clock Source (entity 4) without STALL. */
bool tud_audio_set_req_entity_cb(uint8_t rhport,
                                 tusb_control_request_t const *p_request,
                                 uint8_t *pBuff)
{
    (void)rhport;
    const uint8_t ctrl_sel = TU_U16_HIGH(p_request->wValue);
    const uint8_t ch = TU_U16_LOW(p_request->wValue);
    const uint8_t entity = TU_U16_HIGH(p_request->wIndex);

    if (entity == 2U && ch < AUDIO_CHANNELS && p_request->bRequest == AUDIO_CS_REQ_CUR && pBuff) {
        if (ctrl_sel == AUDIO_FU_CTRL_MUTE && p_request->wLength == 1U) {
            s_mute[ch] = pBuff[0] ? 1U : 0U;
            return true;
        }
        if (ctrl_sel == AUDIO_FU_CTRL_VOLUME && p_request->wLength == 2U) {
            s_volume[ch] = (int16_t)(((uint16_t)pBuff[1] << 8U) | pBuff[0]);
            return true;
        }
    }

    if (entity == 4U && ctrl_sel == AUDIO_CS_CTRL_SAM_FREQ &&
        p_request->bRequest == AUDIO_CS_REQ_CUR && pBuff && p_request->wLength == 4U) {
        uint32_t req_hz = (uint32_t)pBuff[0] |
                          ((uint32_t)pBuff[1] << 8U) |
                          ((uint32_t)pBuff[2] << 16U) |
                          ((uint32_t)pBuff[3] << 24U);
        return (req_hz == CFG_TUD_AUDIO_FUNC_1_SAMPLE_RATE);
    }

    return false;
}
