#include "usb_descriptors.h"
#include "audio_profile.h"
#include "tusb.h"

#define USB_CONFIG_LEN_CDC (TUD_CONFIG_DESC_LEN + TUD_CDC_DESC_LEN)
#define USB_CONFIG_LEN_UAC (TUD_CONFIG_DESC_LEN + TUD_CDC_DESC_LEN + TUD_AUDIO_MIC_TWO_CH_DESC_LEN)

static const uint8_t desc_configuration_cdc[] = {
    TUD_CONFIG_DESCRIPTOR(1, 2, 0, USB_CONFIG_LEN_CDC, TUSB_DESC_CONFIG_ATT_REMOTE_WAKEUP, 100),
    TUD_CDC_DESCRIPTOR(ITF_NUM_CDC, 4, CDC_NOTIF_EP, 8, CDC_OUT_EP, CDC_IN_EP, 64),
};

#if USB_COMPOSITE_AUDIO_ENABLED
static const uint8_t desc_configuration_tef_i2s[] = {
    TUD_CONFIG_DESCRIPTOR(1, ITF_NUM_TOTAL, 0, USB_CONFIG_LEN_UAC, TUSB_DESC_CONFIG_ATT_REMOTE_WAKEUP, 100),
    TUD_CDC_DESCRIPTOR(ITF_NUM_CDC, 4, CDC_NOTIF_EP, 8, CDC_OUT_EP, CDC_IN_EP, 64),
    TUD_AUDIO_MIC_TWO_CH_DESCRIPTOR(
        ITF_NUM_AUDIO_CTL,
        5,
        2,
        16,
        AUDIO_IN_EP,
        TUD_AUDIO_EP_SIZE(AUDIO_PROFILE_FIXED_SAMPLE_RATE, 2, 2)
    ),
};

static const uint8_t desc_configuration_external_i2s[] = {
    TUD_CONFIG_DESCRIPTOR(1, ITF_NUM_TOTAL, 0, USB_CONFIG_LEN_UAC, TUSB_DESC_CONFIG_ATT_REMOTE_WAKEUP, 100),
    TUD_CDC_DESCRIPTOR(ITF_NUM_CDC, 4, CDC_NOTIF_EP, 8, CDC_OUT_EP, CDC_IN_EP, 64),
    TUD_AUDIO_MIC_TWO_CH_DESCRIPTOR(
        ITF_NUM_AUDIO_CTL,
        5,
        2,
        16,
        AUDIO_IN_EP,
        TUD_AUDIO_EP_SIZE(AUDIO_PROFILE_FIXED_SAMPLE_RATE, 2, 2)
    ),
};
#endif

const uint8_t *usb_composite_get_config_desc(uint16_t *len)
{
#if USB_COMPOSITE_AUDIO_ENABLED
    const audio_profile_config_t *profile = audio_profile_get_active();

    if (!profile->i2s_enabled) {
        *len = sizeof(desc_configuration_cdc);
        return desc_configuration_cdc;
    }

    if (profile->i2s_master) {
        *len = sizeof(desc_configuration_external_i2s);
        return desc_configuration_external_i2s;
    }

    *len = sizeof(desc_configuration_tef_i2s);
    return desc_configuration_tef_i2s;
#else
    *len = sizeof(desc_configuration_cdc);
    return desc_configuration_cdc;
#endif
}

uint16_t usb_composite_get_config_desc_len(void)
{
#if USB_COMPOSITE_AUDIO_ENABLED
    const audio_profile_config_t *profile = audio_profile_get_active();

    if (!profile->i2s_enabled) {
        return sizeof(desc_configuration_cdc);
    }

    if (profile->i2s_master) {
        return sizeof(desc_configuration_external_i2s);
    }

    return sizeof(desc_configuration_tef_i2s);
#else
    return sizeof(desc_configuration_cdc);
#endif
}
