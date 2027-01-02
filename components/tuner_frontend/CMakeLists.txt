set(TUNER_FRONTEND_REQUIRES
    tef6686
    esp_driver_i2s
    esp_ringbuf
    espressif__esp-dsp
    esp_timer
    freertos
    lwip
    nvs_flash
)

if(IDF_TARGET STREQUAL "esp32s2" OR IDF_TARGET STREQUAL "esp32s3" OR IDF_TARGET STREQUAL "esp32p4")
    list(APPEND TUNER_FRONTEND_REQUIRES esp_tinyusb)
endif()

idf_component_register(
    SRCS
        "audio.c"
        "audio_buffer.c"
        "audio_enhancer.c"
        "audio_fanout.c"
        "audio_profile.c"
        "i2s_pin_config.c"
        "cw_decoder.c"
        "lf_time_decoder.c"
        "dx_logbook.c"
        "eibi_db.c"
        "ima_adpcm.c"
        "iq_spectrum.c"
        "net_audio.c"
        "rtsp_audio.c"
        "quality_history.c"
        "rds2_decoder.c"
        "rds2_rft.c"
        "rds_decoder.c"
        "rds_raw.c"
        "tuner_controller.c"
        "tuner_rules.c"
        "tuner_spectrum.c"
    INCLUDE_DIRS
        "."
    REQUIRES
        ${TUNER_FRONTEND_REQUIRES}
)
