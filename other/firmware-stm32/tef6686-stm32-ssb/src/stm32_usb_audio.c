#include <stdbool.h>
#include "../Config.h"
#include <tusb.h>

#define AUDIO_CHANNELS (CFG_TUD_AUDIO_FUNC_1_N_CHANNELS_TX + 1)

static const audio_desc_channel_cluster_t s_cluster = {
    .bNrChannels = 1,
    .bmChannelConfig = (audio_channel_config_t)0,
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

static bool s_mute[AUDIO_CHANNELS];
static uint16_t s_volume[AUDIO_CHANNELS];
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
        if (ctrl_sel == AUDIO_FU_CTRL_MUTE) {
            return tud_control_xfer(rhport, p_request, &s_mute[ch], 1);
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
                return tud_control_xfer(rhport, p_request, (void *)&s_sample_rate, sizeof(s_sample_rate));
            }
            if (p_request->bRequest == AUDIO_CS_REQ_RANGE) {
                return tud_control_xfer(rhport, p_request, &s_sample_range, sizeof(s_sample_range));
            }
        } else if (ctrl_sel == AUDIO_CS_CTRL_CLK_VALID) {
            return tud_control_xfer(rhport, p_request, (void *)&s_clk_valid, sizeof(s_clk_valid));
        }
    }

    return false;
}
