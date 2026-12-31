const I18N_MESSAGES={
en:{
lang_label:"中文",
nav_status:"Status",
nav_settings:"Settings",
nav_system:"System",
auth_login:"Log in",
auth_logging_in:"Logging in...",
auth_logged_in:"Logged in",
auth_logged_out:"Logged out.",
auth_login_again:"Log in again.",
auth_title:"Web Admin",
auth_prompt:"Log in to change settings and control the device.",
auth_cancel:"Cancel",
auth_password_required:"Password required.",
auth_password_short:"Password",
status_title:"TEF6686-ESP32-IDF",
status_connected:"Connected",
status_disconnected:"Disconnected",
status_stereo:"Stereo",
status_seeking:"Seeking",
status_signal:"Signal Quality",
status_level:"Level",
status_snr:"SNR",
status_usn:"USN",
status_wam:"WAM",
status_offset:"Offset",
status_dev:"Deviation",
spec_title:"Spectrum Analyzer",
spec_tab_mpx:"FM MPX",
spec_tab_sweep:"Band Sweep",
spec_idle:"Idle",
spec_live:"Live",
spec_sweeping:"Sweeping",
spec_start:"Start",
spec_stop:"Stop",
spec_peak_hold:"Peak Hold",
spec_reset:"Reset",
spec_wf_toggle:"Waterfall",
spec_wf_clear:"Clear WF",
spec_smooth_fast:"Smooth: Fast",
spec_smooth_avg:"Smooth: Avg",
spec_smooth_slow:"Smooth: Slow",
spec_mpx_approx_note:"Approx. · ~317.4 Hz FFT bin",
spec_mpx_harm_lbl:"19k Harmonics (38k/57k/76k)",
spec_mpx_snr_lbl:"Subcarrier SNR (vs Floor)",
spec_rds_geo:"PI Country / Coverage",
spec_rds_pin:"PIN (1A)",
spec_rds_filter_all:"All",
spec_rds_frames_clear:"Clear",
spec_mpx_audit_mod:"Modulation & BS.412 (Approx.)",
spec_mpx_bs412_lbl:"BS.412 (60s / Inst)",
spec_mpx_crest_lbl:"Crest Factor (Approx.)",
spec_mpx_crest_tight:"Compressed",
spec_mpx_crest_bal:"Balanced",
spec_mpx_crest_dyn:"Dynamic",
spec_mpx_dev_hist:"Deviation History",
spec_mpx_audit_pilot:"19k Pilot Ruler & Peaks",
spec_mpx_audit_polar:"OIRT 31.25k Polar Ruler & Peaks",
spec_mpx_pilot_std:"ITU 8-10% (±6.0-7.5 kHz)",
spec_mpx_polar_std:"OIRT 31.25 kHz Polar Subcarrier",
spec_mpx_pilot_ok:"In spec",
spec_mpx_pilot_low:"Low",
spec_mpx_pilot_high:"High",
spec_mpx_peaks_lbl:"Parabolic Peaks (est.)",
spec_mpx_audit_health:"Cutoff / SCA / Multipath",
spec_mpx_cutoff_lbl:"0-15k Audio Cutoff",
spec_mpx_cutoff_quiet:"Quiet / waiting",
spec_mpx_cutoff_12k:"~12 kHz roll-off",
spec_mpx_cutoff_15k:"~15 kHz standard",
spec_mpx_cutoff_16k:"~16 kHz wide",
spec_mpx_sca_lbl:"67k SCA / 66.5-76k RDS2",
spec_mpx_sca_alert:"Spike alert",
spec_mpx_sca_clean:"No hidden spike",
spec_mpx_slope_lbl:"23-53k Slope / Multipath",
spec_mpx_mp_ok:"Clean",
spec_mpx_mp_mild:"Mild HF / MP",
spec_mpx_mp_high:"Multipath alert",
spec_rds_di:"DI Flags",
spec_rds_di_st:"Stereo",
spec_rds_di_ah:"Art.Head",
spec_rds_di_cmp:"Compr.",
spec_rds_di_dpty:"DynPTY",
spec_rds_rtplus:"RT+ (11A)",
spec_rds_oda:"ODA (3A)",
spec_rds_tmc:"TMC (8A)",
spec_rds_tmc_idle:"Not detected",
spec_sweep_once:"Sweep",
spec_sweep_auto:"Auto Sweep",
spec_scale_auto:"Auto scale",
spec_scale_fixed:"0-80 dB",
spec_band:"Band",
spec_band_cur:"Current band",
spec_band_air:"AIR (118-137 MHz)",
spec_sw_band:"SW meter band",
spec_sw_window:"Around tuned",
spec_zoom:"Zoom",
spec_zoom_full:"Full band",
spec_mpx_peak:"Peak Dev",
spec_mpx_max_dev:"Max Dev Hold",
spec_mpx_pilot:"19k Pilot",
spec_mpx_polar:"31.25k Polar",
spec_mpx_rds:"57k RDS",
spec_mpx_power:"MPX Power",
spec_mpx_range:"Range / Rate",
spec_mpx_lpr:"L+R (0-15k)",
spec_mpx_lmr:"L-R (23-53k)",
spec_mpx_diff:"L-R vs L+R",
spec_mpx_sca:">60k SCA/RDS2",
spec_mpx_baseband:"Baseband",
spec_mpx_over:"OVER",
spec_mpx_sca_act:"Active",
spec_mpx_sca_floor:"Floor",
spec_rds_detail:"RDS Baseband Decoder",
spec_rds_stats:"RDS Groups & BLER",
spec_rds_bler:"BLER",
spec_rds_groups:"Groups",
spec_rds_af:"AF List",
spec_rds_eon:"EON Linked",
spec_rds_raw_rt:"Raw RT",
spec_rds_frames:"Raw Frames (A B C D)",
spec_rds_none:"Waiting for RDS data...",
spec_mpx_hint:"Real-time 0-73 kHz FM baseband MPX analyzer (L+R / 19k Pilot / 38k L-R / 57k RDS / >60k SCA + ITU-R BS.412 power). Click Start to sample.",
spec_mpx_fm_only:"FM MPX spectrum is only available in normal FM / OIRT WFM mode.",
spec_sweep_hint:"Click any peak on the sweep plot to tune directly. Audio is muted while sweeping.",
spec_sweep_progress:"Sweeping {pct}% ({scanned}/{total})",
spec_sweep_done:"Sweep complete: {lo} - {hi} ({count} pts)",
spec_sweep_hover:"Cursor: {freq} · {level}",
spec_sweep_tuned:"Tuned to {freq}",
spec_sweep_no_auth:"Log in to start a band sweep.",
spec_sweep_busy:"Tuner busy with seek, scan, or raw IQ/DISC mode.",
spec_err:"Spectrum error: {err}",
status_firmware:"Firmware",
status_uptime:"Uptime",
yes:"Yes",
no:"No",
enabled:"Enabled",
disabled:"Disabled",
settings_title:"Settings · TEF6686-ESP32-IDF",
settings_admin:"Web Admin",
settings_admin_active:"Web Admin active",
settings_logged_in:"Logged in",
settings_logged_in_default:"Logged in with default password",
settings_logout:"Log out",
settings_login_again:"Log in again.",
settings_audio_input:"Audio input",
settings_reboot_required:"Reboot required",
settings_input_profile:"Input mode",
settings_default:"Default",
settings_tef_digital_i2s:"TEF digital I2S",
settings_external_adc:"External ADC",
settings_save_profile:"Save input",
settings_profile_saved:"Saved. Reboot required.",
settings_tef_module:"TEF module",
settings_tef_xtal:"Crystal",
settings_save_tef_config:"Save TEF config",
settings_tef_config_saved:"Saved. Reboot required.",
settings_tef_config_saved_active:"Saved. Current boot already uses this crystal.",
settings_audio_processing:"Audio processing",
settings_audio_enhancer:"DSP enhancement",
settings_audio_enhancer_toggle:"Enable DSP enhancement",
settings_audio_enhancer_preset:"DSP preset",
settings_dsp_preset_external_adc:"External ADC DSP",
settings_dsp_preset_tef_digital_clean:"TEF digital I2S clean",
settings_dsp_preset_voice_clarity:"Voice clarity",
settings_dsp_preset_weak_signal_soft:"Weak signal soft",
settings_audio_enhancer_saving:"Saving...",
settings_audio_enhancer_saved:"DSP enhancement updated.",
settings_current:"Current",
settings_wifi_power_state:"Wi-Fi power",
settings_wifi_power_off:"Radio off",
settings_wifi_power_normal:"Normal",
settings_wifi_power_sleep:"Power save",
settings_apply_wifi_power:"Apply",
settings_wifi_connected:"connected",
settings_wifi_not_connected:"not connected",
settings_ssid:"SSID",
settings_wifi_password:"Password",
settings_save_wifi:"Save Wi-Fi",
settings_clear_wifi:"Clear Wi-Fi",
settings_wifi_ssid_required:"Wi-Fi SSID required",
settings_validating_wifi:"Checking Wi-Fi...",
settings_wifi_saved:"Wi-Fi saved.",
settings_wifi_saved_reopen:"Wi-Fi saved. Reopen {ip} if this page disconnects.",
settings_wifi_cleared:"Wi-Fi network cleared.",
settings_network_access:"Network",
settings_network_note:"Changing Wi-Fi can move this page. Make sure you can reopen the new address.",
settings_tuner_runtime:"Tuner & Audio",
settings_tuner_note:"Changes apply immediately; no reboot needed.",
settings_device_runtime:"Device & USB Audio",
settings_device_note:"Changes apply after saving in this section.",
settings_uac_digital_gain:"UAC digital gain dB",
settings_hardware_profile:"Hardware Profile",
settings_hardware_note:"Hardware changes below take effect after reboot.",
settings_runtime_runtime:"Live",
settings_volume:"Volume %",
settings_deemphasis:"De-emphasis",
settings_off:"Off",
settings_fm_bandwidth:"FM bandwidth kHz",
settings_am_bandwidth:"AM bandwidth kHz",
settings_agc:"AGC",
settings_antenna:"Antenna",
settings_audio_mode:"Audio mode",
settings_auto_stereo:"Auto stereo",
settings_mono:"Mono",
settings_mpx:"MPX",
settings_squelch:"Squelch dB",
settings_muted:"Muted",
settings_fm_softmute:"FM soft mute",
settings_am_softmute:"AM soft mute",
settings_ims:"IMS",
settings_eq:"EQ",
settings_auto_squelch:"Auto squelch",
settings_save_tuner:"Save tuner settings",
settings_tuner_saved:"Tuner settings saved.",
settings_ble_toggle:"Enable Bluetooth control",
settings_ble_saving:"Saving...",
settings_ble_saved_reboot:"Bluetooth setting saved. Reboot required.",
settings_tcp_toggle:"Enable TCP control port",
settings_tcp_password:"TCP password",
settings_tcp_saving:"Saving...",
settings_tcp_saved_reboot:"TCP setting saved. Reboot required.",
settings_tcp_password_empty:"Password cannot be empty.",
settings_tcp_port:"TCP port",
settings_tcp_port_invalid:"Port must be 1..65535.",
settings_net_audio:"Network Audio (RTP)",
settings_net_audio_note:"Fixed RTP/UDP destination. Kept even when RTSP temporarily redirects the same stream; not a second stream.",
settings_net_audio_toggle:"Enable fixed RTP/UDP push",
settings_net_audio_host:"Receiver host",
settings_net_audio_port:"RTP port",
settings_net_audio_saving:"Saving...",
settings_net_audio_applied:"Network audio setting applied.",
settings_net_audio_test_tone:"Send test tone",
settings_net_audio_playing:"Playing...",
settings_rtsp:"RTSP (session control)",
settings_rtsp_note:"TCP control only (default :8554). PLAY redirects the same RTP stream to the client; TEARDOWN stops it. Use one mode at a time.",
settings_rtsp_toggle:"Enable RTSP server",
settings_rtsp_port:"RTSP port (TCP)",
settings_rtsp_saving:"Saving...",
settings_rtsp_applied:"RTSP setting applied.",
settings_rtsp_listening:"Listening",
settings_rtsp_playing:"Playing",
settings_apply:"Apply",
settings_save_device:"Save device settings",
settings_device_saved:"Device settings saved.",
settings_saving:"Saving...",
settings_clearing:"Clearing...",
settings_required:"{label} required",
settings_must_number:"{label} must be a number",
settings_gain_range:"Gain must be 0..10 dB.",
system_title:"System · TEF6686-ESP32-IDF",
system_admin_section:"System, Security & OTA",
system_firmware:"Firmware",
system_hardware:"Hardware",
system_runtime:"Runtime",
system_wifi:"Wi-Fi",
system_ota_upgrade:"OTA Upgrade",
system_maintenance:"Maintenance",
system_security:"Security",
system_audio:"Audio",
system_status_readonly:"Status",
system_action_admin:"Action",
system_firmware_note:"Current firmware and OTA slot state.",
system_wifi_note:"Current network mode and address.",
system_runtime_note:"Memory and uptime diagnostics.",
system_audio_note:"Current audio input and enhancement state.",
system_ota_note:"Upload *_app.bin, then reboot into the new slot. Pending settings are saved first.",
system_security_note:"Change the admin password for Settings and System.",
system_maintenance_note:"Restart the device. Settings are kept; audio briefly stops.",
system_hardware_note:"Board capabilities and TEF crystal.",
system_audio_profile:"Input mode",
system_audio_enhancer:"DSP enhancement",
system_version:"Version",
system_running:"Running",
system_boot:"Boot",
system_next:"Next OTA",
system_chip_model:"Chip Model",
system_chip_revision:"Revision",
system_cpu_cores:"CPU Cores",
system_flash_size:"Flash Size",
system_psram:"PSRAM",
system_tef_xtal:"TEF crystal",
system_tef_tuner:"TEF tuner",
system_tef_fmsi_unlocked:"FMSI unlocked",
system_tef_fmsi_native:"FMSI native",
system_free_heap:"Free Heap",
system_minimum_free_heap:"Min Free Heap",
system_largest_free_block:"Largest Free Block",
system_internal_free:"Internal RAM Free",
system_psram_free:"PSRAM Free",
system_not_available:"N/A",
system_uptime:"Uptime",
system_wifi_mode:"Mode",
system_wifi_connected:"Connected",
system_wifi_ip:"IP",
system_wifi_ap_ssid:"AP SSID",
system_note:"System status and local firmware upgrade.",
system_password_state:"Password",
system_default_password_active:"default password active",
system_user_password_active:"user password active",
system_new_password:"New password",
system_confirm_password:"Confirm password",
system_change_password:"Change password",
system_password_length:"Password must be 4..63 characters",
system_password_mismatch:"Passwords do not match",
system_password_changed:"Password changed. Log in again.",
system_usb_reset:"Reset the Web Admin password via USB serial command.",
system_changing:"Changing...",
system_login_again:"Log in again.",
system_ota_current:"Current firmware",
system_ota_target:"Target slot",
system_ota_file:"OTA app image",
system_ota_choose:"Choose *_app.bin built for this device. Never upload *_flash.bin.",
system_ota_upload:"Upload and install",
system_ota_progress:"Progress",
system_ota_login_hint:"OTA upgrade requires Web Admin login in this browser session.",
system_ota_no_file:"Choose a firmware .bin first.",
system_ota_flash_file:"Do not upload *_flash.bin here. Choose *_app.bin for OTA.",
system_ota_uploading:"Uploading...",
system_ota_written:"Upgrade written to {partition}. Reboot to start it.",
system_ota_failed:"OTA failed: {error}",
system_ota_idle:"No upgrade in progress.",
system_ota_reboot:"Reboot to upgraded slot",
system_ota_rebooting:"Device is rebooting. Reopen the page after it comes back.",
system_restart:"Restart",
system_soft_reboot:"Soft reboot",
system_reboot_device:"Reboot device",
system_reboot_confirm:"Reboot now? Audio briefly stops; settings are saved first.",
system_reboot_login_hint:"Reboot requires Web Admin login.",
system_rebooting:"Rebooting...",
system_rebooting_msg:"Device is rebooting. Reopen the page after it comes back.",
system_reboot_failed:"Reboot failed: {error}",
audio_title:"Web Audio",
audio_play:"Play",
audio_stop:"Stop",
audio_format:"Format",
audio_fmt_pcm:"PCM lossless (48k)",
audio_fmt_adpcm:"ADPCM low bitrate (397k)",
audio_volume:"Volume (local)",
audio_status_stopped:"Stopped",
audio_status_connecting:"Connecting...",
audio_status_playing:"Playing",
audio_status_error:"Stream error",
audio_connected:"Connected, buffering...",
audio_no_auth:"Login required for Web audio.",
audio_worklet_fallback:"Low-latency audio unavailable; using compatible mode.",
audio_raw_warning:"DISC / IQ output: monitoring volume is capped at 25% for hearing safety.",
audio_closed_auth:"Audio rejected: login required.",
audio_closed_capacity:"Audio rejected: 2 stream limit reached.",
audio_closed_generic:"Audio stream closed.",
audio_rate:"Bitrate",
audio_buffer:"Buffer",
audio_drops:"Drops",
audio_raw_badge:"DISC / IQ",
audio_error:"Audio error: {error}",
v3_disc_profile:"DISC profile",
v3_iq_bw:"IQ bandwidth",
v3_iq_offset:"IQ offset",
v3_decoder_text:"Decoded text",
v3_login_required:"Login required to change modes.",
v3_mode_set:"Mode applied.",
v3_disc_set:"DISC applied.",
v3_iq_set:"IQ applied.",
v3_error:"Mode error: {error}",
system_nvs_health:"Storage Health",
system_nvs_health_note:"Flash entries, wear, and pending writes since boot.",
system_nvs_used:"Used / total entries",
system_nvs_free:"Free space",
system_nvs_commits:"Writes this boot",
system_nvs_skipped:"Skipped duplicate writes",
system_nvs_dirty:"Pending write",
system_nvs_last_error:"Last error",
system_nvs_ok:"Healthy",
system_nvs_warn:"Low free space",
system_nvs_none:"None",
system_nvs_stats_error:"Stats error: {error}",
system_nvs_stats_label:"Stats error",
system_fanout:"Audio Streams",
system_fanout_note:"Active audio outputs and browser streams.",
system_fanout_clients:"Browser streams",
system_fanout_codec:"Codec",
system_fanout_ring:"Ring / written frames",
system_fanout_rejected:"Rejected capacity / auth",
system_fanout_unavailable:"Audio output unavailable",
system_fanout_no_clients:"No active audio streams",
system_fanout_consumer_line:"read {read} · drop {drop} · overrun {overrun} · buf {buf}",
system_fanout_client_line:"slot {slot} {codec} · seq {seq} · sent {frames} fr · err {err}",
status_running:"Running",
status_mono:"Mono",
badge_seeking:"Seeking...",
badge_disc:"DISC · {profile}",
badge_iq:"IQ · {off} Hz",
badge_iq_draft:"IQ · {off} Hz · Exp.",
badge_offline:"Offline · reconnecting",
api_err_iq_am_band_only:"IQ only supports LW / MW / SW bands.",
api_err_unsupported:"This device or firmware does not support that option.",
api_err_busy:"Device busy (scanning, seeking, or DISC / IQ active). Try again shortly.",
api_err_invalid_arg:"Invalid setting.",
api_err_invalid_port:"Port must be 1..65535.",
api_err_invalid_ota_app_image:"Not a valid OTA app image.",
api_err_rate_limited:"Too many attempts. Try again later.",
api_err_auth_required:"Login required.",
api_err_auth_locked:"Too many failed logins. Account temporarily locked.",
api_err_invalid_password:"Incorrect password.",
api_err_invalid_token:"Session expired or invalid. Please log in again.",
api_err_invalid_json:"Invalid request format.",
api_err_not_found:"Requested resource was not found.",
api_err_method_not_allowed:"HTTP method not allowed for this endpoint.",
api_err_nvs_flush_failed:"Saving settings failed; action cancelled.",
api_err_out_of_memory:"Device out of memory. Try again shortly.",
api_err_mpx_requires_fm_wfm:"MPX analyzer requires FM / OIRT WFM mode.",
api_err_mpx_capture_timeout:"MPX baseband capture timed out.",
api_err_mpx_buffer_overflow:"MPX spectrum response overflowed.",
api_err_sweep_buffer_overflow:"Sweep spectrum response overflowed.",
api_err_invalid_action:"Invalid action parameter.",
api_err_tuner_busy:"Tuner is busy with another scan.",
api_err_unsupported_sweep_band:"Selected band does not support spectrum sweep.",
api_err_sweep_blocked_by_state:"Cannot sweep while seeking or in DISC / IQ raw mode.",
api_err_invalid_sweep_range:"Invalid sweep frequency range or band.",
api_err_audio_bus_unavailable:"Audio bus is unavailable.",
api_err_audio_hdr_format:"Audio stream header format error.",
api_err_audio_stream_busy:"Audio stream client limit reached.",
api_err_audio_stream_oom:"Insufficient memory for audio stream.",
api_err_digital_audio_not_supported:"Digital audio is not supported on this board.",
api_err_i2s_audio_not_supported:"I2S audio is not supported on this board.",
api_err_disabled_by_firmware:"Feature disabled in this firmware build.",
api_err_confirm_required:"Confirmation required.",
api_err_confirmation_required:"Confirmation required.",
api_err_missing_enabled:"Missing enabled flag.",
api_err_invalid_http_url:"Invalid HTTP URL.",
api_err_url_too_long:"URL is too long.",
api_err_invalid_preset:"Invalid audio enhancer preset.",
api_err_invalid_profile:"Invalid audio input profile.",
api_err_invalid_size:"Invalid firmware size.",
api_err_invalid_static_ip:"Invalid static IP configuration.",
api_err_invalid_xtal:"Invalid TEF6686 crystal selection.",
api_err_storage_unavailable:"On-device LittleFS storage is unavailable.",
api_err_logbook_write_failed:"Failed to write logbook entry.",
api_err_logbook_clear_failed:"Failed to clear logbook.",
api_err_logbook_quota_full:"Logbook storage quota is full.",
api_err_wifi_required_or_busy:"Wi-Fi connection required or download already in progress.",
api_err_no_update_partition:"No OTA update partition available.",
api_err_ota_begin_failed:"Failed to start OTA update.",
api_err_ota_recv_failed:"Failed to receive OTA firmware data.",
api_err_ota_write_failed:"Failed to write OTA firmware to flash.",
api_err_ota_end_failed:"OTA firmware validation failed.",
api_err_set_boot_partition_failed:"Failed to switch OTA boot partition.",
api_err_reboot_task_failed:"Failed to schedule device reboot.",
settings_tcp_status_listening:"Listening on TCP port {port}",
settings_tcp_status_connected:"Listening on TCP port {port} · Client connected",
settings_tcp_status_disabled:"Not listening · Disabled",
settings_tcp_status_password_not_set:"Not listening · TCP password not set",
settings_tcp_status_wifi_not_ready:"Not listening · Wi-Fi not ready",
settings_tcp_status_reboot_required:"Not listening · Reboot required to apply",
tune_down:"Lower frequency",
tune_up:"Raise frequency",
seek_down:"Seek lower station",
seek_up:"Seek higher station",
seek_stop:"Stop seeking",
tune_hint:"F/Click freq to type · Wheel or ←/→ tune (Shift x5) · ↑/↓ step · Space play · M mute",
tune_login_required:"Login required to tune.",
tune_raw_blocked:"Exit DISC / IQ before tuning.",
tune_bad_input:"Invalid frequency for {band}.",
tune_error:"Tune failed: {error}",
audio_mute:"Mute",
audio_unmute:"Unmute",
audio_reconnect:"Reconnect",
audio_wave:"Waveform",
ctx_title_fm:"FM options",
ctx_title_nfm:"NFM options",
ctx_title_am:"AM options",
ctx_title_ssb:"SSB options",
ctx_title_decoder:"Decoder",
ctx_title_disc:"Discriminator output",
ctx_title_iq:"I/Q output",
v3_am_filter:"AM filter",
v3_am_auto:"Default",
v3_fm_bw:"FM bandwidth",
v3_fm_auto:"Auto",
v3_no_mute:"Keep audio while tuning",
v3_ssb_agc:"AGC speed",
v3_agc_slow:"AGC slow",
v3_agc_fast:"AGC fast",
v3_side_both:"Both",
v3_polar_off:"Polar off",
v3_polar_stereo:"Polar stereo",
v3_polar_mono:"Polar mono",
v3_polar_state:"Polar: {active} · Locked: {locked}",
v3_fmsi_on:"FMSI on",
v3_fmsi_off:"FMSI off",
v3_decoder_switch:"Decoder",
v3_dec_running:"Running",
v3_dec_stopped:"Stopped",
rtty_0:"45/170",
rtty_1:"50/450",
rtty_2:"75/170",
v3_reverse:"Reverse",
v3_copy:"Copy",
v3_clear:"Clear",
v3_autoscroll:"Auto-scroll",
v3_copied:"Copied.",
v3_copy_failed:"Copy failed.",
v3_exit_raw:"Exit & resume",
v3_exit_disc:"Exit DISC",
v3_exit_iq:"Exit I/Q",
v3_saved:"Applied.",
v3_raw_exit_ok:"Exited; normal listening restored.",
v3_draft_tag:"experimental, uncalibrated",
v3_disc_analog_note:"External ADC: coupling may weaken low 4FSK; prefer TEF digital I2S for digital modes.",
v3_iq_v102_hint:"This chip supports 12 kHz low-IF only; stereo and zero-IF are disabled.",
v3_iq_analog_hint:"External ADC: zero-IF disabled.",
v3_iq_draft_hint:"Experimental, awaiting hardware calibration. Use 12 kHz low-IF for stable reception.",
iq_off_12:"12 kHz low-IF (recommended)",
iq_off_8:"8 kHz stereo (experimental)",
iq_off_6:"6 kHz stereo (experimental)",
iq_off_0:"0 Hz zero-IF (experimental)",
disc_prof_auto:"auto · by band",
disc_prof_nfm12:"nfm12 · DMR / P25 / NXDN",
disc_prof_nfm17:"nfm17 · DMR / P25 / NXDN",
disc_prof_fm28:"fm28 · APRS / AIS / 9600",
disc_prof_fm32:"fm32 · wide FM",
disc_prof_fm36:"fm36 · wide FM",
disc_prof_fm42:"fm42 · wide FM",
disc_prof_fm48:"fm48 · widest FM",
guide_disc_onair:"TEF668X Audio · Real (mono) · IF Centre 0 Hz",
guide_disc_dsd:"TEF668X Audio 48k/16-bit/stereo · host AGC off",
guide_disc_direwolf:"AUDIO 48000 1 · MODEM 9600 (use fm28)",
guide_disc_multimon:"arecord -f S16_LE -r 48000 -c 1 | multimon-ng -t raw -",
guide_iq_onair:"TEF668X Audio · Real (mono) · IF Centre 12000 Hz",
guide_iq_dream:"IF/real · LO 12 kHz",
guide_iq_sdr:"real IF (not complex I/Q)",
guide_iq_exp_onair:"I/Q Stereo (L=I, R=Q) · IF Centre 8000 / 0 Hz",
guide_iq_exp_sdr:"complex I/Q · LO 0 / 6 / 8 kHz · software AGC/DC removal off",
raw_banner:"Output: {detail} · processing bypassed · browser monitoring capped at 25%.",
settings_advanced_tuner:"Advanced tuner parameters",
settings_fm_bw_hint:"0 = auto; manual 56..311 kHz.",
settings_am_bw_hint:"Typical 3/4/6/8 kHz; 14 custom filters are in the home mode panel.",
settings_agc_0:"0 · Max sensitivity",
settings_agc_1:"1 · Standard",
settings_agc_2:"2 · Medium attenuation",
settings_agc_3:"3 · Strong attenuation",
settings_squelch_hint:"-1 or 0 = squelch off.",
settings_wifi_power_off_warn:"Radio off disconnects this page immediately. Recover via USB serial command or re-provisioning. Continue?",
settings_net_audio_diag:"RTP status",
settings_net_audio_diag_line:"Packets {packets} · errors {errors} · ring drops {drops} · peer {peer} · last error {err}",
settings_refresh_diag:"Refresh",
settings_ble_tcp_section:"Control Ports (BLE / TCP)",
settings_ble_tcp_note:"Bluetooth and TCP settings take effect after reboot.",
settings_rtp_section:"Network Audio & Control Ports",
settings_goto_reboot:"Go to System to reboot →",
settings_default_pw_warn:"Default Web Admin password is active. Change it in System > Security.",
settings_go_change_pw:"Change password →",
settings_tcp_password_placeholder:"Enter TCP password",
settings_tcp_password_set_placeholder:"Set — enter new to change",
settings_net_audio_host_placeholder:"e.g. 192.168.1.50",
settings_net_audio_section:"Network Audio (RTP / RTSP)",
settings_audio_device_section:"DSP & Device Runtime",
settings_dirty_badge:"Unsaved",
settings_dirty_summary:"{count} unsaved section(s) — click to review",
settings_pw_show:"Show",
settings_pw_hide:"Hide",
settings_wifi_pw_hint:"Leave blank only for open networks; saved when clicking Save Wi-Fi.",
settings_tcp_pw_hint_set:"Password is set; leave blank to keep unchanged, or enter a new password to change it.",
settings_tcp_pw_hint_unset:"No password set — TCP listener (default :7373) will not start until a password is set.",
settings_tcp_badge_listening:"Listening :{port}",
settings_tcp_badge_connected:"Connected :{port}",
settings_tcp_badge_disabled:"Disabled",
settings_tcp_badge_password_not_set:"No password",
settings_tcp_badge_wifi_not_ready:"Wi-Fi wait",
settings_tcp_badge_reboot_required:"Reboot needed",
settings_rtp_running:"Pushing",
settings_rtp_idle:"Idle",
settings_rtsp_idle:"Stopped",
system_default_pw_banner:"Default Web Admin password is active. Change it below in Security.",
system_go_security:"Go to Security →",
system_nvs_hint:"Deduplication and 2–3 s debounce reduce flash wear; pending writes flush within seconds or before reboot/OTA.",
system_fanout_total:"Total streams served",
system_wifi_rssi:"RSSI",
system_wifi_channel:"Primary channel",
system_wifi_disconnects:"Disconnects",
system_audio_sample_rate:"Sample rate",
system_audio_i2s_role:"I2S role",
system_audio_enhancer_preset:"DSP preset",
system_audio_digital_gain:"Digital gain",
system_diag_title:"Diagnostics (I2S / HTTP)",
system_diag_http_clients:"HTTP active clients",
system_diag_audio_running:"Audio task running",
system_diag_loop:"Audio loop avg / max (us)",
system_diag_i2s_timeout:"I2S read timeouts",
system_diag_i2s_error:"I2S read errors",
system_diag_ota_recv_fail:"OTA recv failures",
system_diag_http_asset:"HTTP asset avg / max (us)",
system_actions_title:"Security, OTA & Reboot",
system_ota_warning:"Never upload *_flash.bin; pending settings save first; keep power on while flashing.",
system_ota_file_selected:"Selected: {name} · {size}",
system_ota_file_none:"No file selected.",
system_copy_diag:"Copy diagnostics",
system_copy_diag_ok:"Diagnostics copied.",
system_copy_diag_fail:"Copy failed."
},
zh:{
lang_label:"EN",
nav_status:"首页",
nav_settings:"设置",
nav_system:"系统",
auth_login:"登录",
auth_logging_in:"登录中...",
auth_logged_in:"已登录",
auth_logged_out:"已退出登录。",
auth_login_again:"请重新登录。",
auth_title:"Web 管理",
auth_prompt:"登录后可修改设置并控制设备。",
auth_cancel:"取消",
auth_password_required:"请输入密码。",
auth_password_short:"密码",
status_title:"TEF6686-ESP32-IDF",
status_connected:"已连接",
status_disconnected:"未连接",
status_stereo:"立体声",
status_seeking:"搜索中",
status_signal:"信号质量",
status_level:"电平",
status_snr:"信噪比",
status_usn:"USN",
status_wam:"WAM",
status_offset:"频偏",
status_dev:"调制频偏",
spec_title:"频谱分析仪",
spec_tab_mpx:"FM MPX 频谱",
spec_tab_sweep:"波段扫频",
spec_idle:"待机",
spec_live:"实时",
spec_sweeping:"扫频中",
spec_start:"启动",
spec_stop:"停止",
spec_peak_hold:"峰值保持",
spec_reset:"复位",
spec_wf_toggle:"瀑布图",
spec_wf_clear:"清零瀑布",
spec_smooth_fast:"平滑: 快",
spec_smooth_avg:"平滑: 均衡",
spec_smooth_slow:"平滑: 慢",
spec_mpx_approx_note:"近似估算 · 基于 317.4 Hz FFT bin",
spec_mpx_harm_lbl:"19k 谐波比 (38k/57k/76k)",
spec_mpx_snr_lbl:"各副载波 SNR（相对底噪）",
spec_rds_geo:"PI 国别 / 覆盖范围",
spec_rds_pin:"节目编号 PIN (1A)",
spec_rds_filter_all:"全部组",
spec_rds_frames_clear:"清零",
spec_mpx_audit_mod:"调制与 BS.412 体检（近似）",
spec_mpx_bs412_lbl:"BS.412（60s / 瞬时近似）",
spec_mpx_crest_lbl:"峰值因子 Crest（近似）",
spec_mpx_crest_tight:"重度压缩",
spec_mpx_crest_bal:"动态均衡",
spec_mpx_crest_dyn:"高动态",
spec_mpx_dev_hist:"瞬时频偏历史分布",
spec_mpx_audit_pilot:"19k 导频标尺与抛物线峰频",
spec_mpx_audit_polar:"OIRT 31.25k 极坐标标尺与峰频",
spec_mpx_pilot_std:"ITU 标准 8-10% (±6.0-7.5 kHz)",
spec_mpx_polar_std:"OIRT 31.25 kHz 极坐标副载波",
spec_mpx_pilot_ok:"标准区间",
spec_mpx_pilot_low:"偏低",
spec_mpx_pilot_high:"偏高",
spec_mpx_peaks_lbl:"抛物线插值峰频（近似）",
spec_mpx_audit_health:"截断 / 隐藏副载波 / 多径体检",
spec_mpx_cutoff_lbl:"0-15k 音频高频截断",
spec_mpx_cutoff_quiet:"音频静默 / 待测",
spec_mpx_cutoff_12k:"~12 kHz 截断",
spec_mpx_cutoff_15k:"~15 kHz 标准截断",
spec_mpx_cutoff_16k:"~16 kHz 宽带延伸",
spec_mpx_sca_lbl:"67k SCA / 66.5-76k 隐藏副载波",
spec_mpx_sca_alert:"异频尖峰告警",
spec_mpx_sca_clean:"未见异常尖峰",
spec_mpx_slope_lbl:"23-53k 底噪斜率 / 多径",
spec_mpx_mp_ok:"底噪正常",
spec_mpx_mp_mild:"高频抬升 / 轻度多径",
spec_mpx_mp_high:"多径干扰明显",
spec_rds_di:"DI 标志位",
spec_rds_di_st:"立体声",
spec_rds_di_ah:"人工头",
spec_rds_di_cmp:"压缩",
spec_rds_di_dpty:"动态PTY",
spec_rds_rtplus:"RT+ 标签 (11A)",
spec_rds_oda:"ODA 应用 (3A)",
spec_rds_tmc:"TMC 交通 (8A)",
spec_rds_tmc_idle:"未检测到",
spec_sweep_once:"单次扫频",
spec_sweep_auto:"连续扫频",
spec_scale_auto:"自动量程",
spec_scale_fixed:"固定 0-80 dB",
spec_band:"波段",
spec_band_cur:"跟随当前波段",
spec_band_air:"AIR 航空 (118-137 MHz)",
spec_sw_band:"短波米波段",
spec_sw_window:"当前频率附近",
spec_zoom:"缩放",
spec_zoom_full:"全波段",
spec_mpx_peak:"实时频偏",
spec_mpx_max_dev:"最大频偏保持",
spec_mpx_pilot:"19k 导频",
spec_mpx_polar:"31.25k 极化",
spec_mpx_rds:"57k RDS",
spec_mpx_power:"MPX 功率",
spec_mpx_range:"量程 / 采样率",
spec_mpx_lpr:"L+R (0-15k)",
spec_mpx_lmr:"L-R (23-53k)",
spec_mpx_diff:"L-R / L+R 差",
spec_mpx_sca:">60k SCA/RDS2",
spec_mpx_baseband:"基带状态",
spec_mpx_over:"过调",
spec_mpx_sca_act:"有副载波",
spec_mpx_sca_floor:"底噪",
spec_rds_detail:"RDS 深度解码信息",
spec_rds_stats:"RDS 组统计与 BLER 误码",
spec_rds_bler:"块误码率 BLER",
spec_rds_groups:"已解码组",
spec_rds_af:"替代频率 AF",
spec_rds_eon:"关联台 EON",
spec_rds_raw_rt:"原始 RT",
spec_rds_frames:"原始 4 块帧 (A B C D)",
spec_rds_none:"等待 RDS 数据...",
spec_mpx_hint:"实时 0-73 kHz FM 复合基带分析（L+R / 19k 导频 / 38k L-R / 57k RDS / >60k SCA + ITU-R BS.412 功率，不中断音频）。点击“启动”开始采集。",
spec_mpx_fm_only:"FM MPX 频谱仅在常规 FM / OIRT WFM 模式下可用。",
spec_sweep_hint:"点击频谱图上任意电台波峰即可直接调谐。扫频期间会自动静音并在完成后恢复原台。",
spec_sweep_progress:"扫频进度 {pct}% ({scanned}/{total})",
spec_sweep_done:"扫频完成：{lo} - {hi}（{count} 点）",
spec_sweep_hover:"指针：{freq} · {level}",
spec_sweep_tuned:"已调谐至 {freq}",
spec_sweep_no_auth:"请先登录后再启动波段扫频。",
spec_sweep_busy:"当前正在搜台、扫描或处于 RAW IQ/DISC 模式，无法扫频。",
spec_err:"频谱错误：{err}",
status_firmware:"固件",
status_uptime:"运行时长",
yes:"是",
no:"否",
enabled:"已启用",
disabled:"未启用",
settings_title:"设置 · TEF6686-ESP32-IDF",
settings_admin:"Web Admin",
settings_admin_active:"Web Admin 已登录",
settings_logged_in:"已登录",
settings_logged_in_default:"正在使用默认密码",
settings_logout:"退出登录",
settings_login_again:"请重新登录。",
settings_audio_input:"音频输入",
settings_reboot_required:"需要重启",
settings_input_profile:"输入模式",
settings_default:"默认",
settings_tef_digital_i2s:"TEF 数字 I2S",
settings_external_adc:"外部 ADC",
settings_save_profile:"保存输入",
settings_profile_saved:"已保存，重启后生效。",
settings_tef_module:"TEF 模块",
settings_tef_xtal:"晶振",
settings_save_tef_config:"保存 TEF 配置",
settings_tef_config_saved:"已保存，重启后生效。",
settings_tef_config_saved_active:"已保存，当前启动已在用这个晶振。",
settings_audio_processing:"音频处理",
settings_audio_enhancer:"DSP 增强",
settings_audio_enhancer_toggle:"启用 DSP 增强",
settings_audio_enhancer_preset:"DSP 预设",
settings_dsp_preset_external_adc:"外部 ADC 专用 DSP",
settings_dsp_preset_tef_digital_clean:"TEF 数字 I2S 轻量修正",
settings_dsp_preset_voice_clarity:"语音清晰",
settings_dsp_preset_weak_signal_soft:"弱台柔化",
settings_audio_enhancer_saving:"保存中...",
settings_audio_enhancer_saved:"DSP 增强已更新。",
settings_current:"当前",
settings_wifi_power_state:"Wi-Fi 电源",
settings_wifi_power_off:"关闭射频",
settings_wifi_power_normal:"正常",
settings_wifi_power_sleep:"省电模式",
settings_apply_wifi_power:"应用",
settings_wifi_connected:"已连接",
settings_wifi_not_connected:"未连接",
settings_ssid:"SSID",
settings_wifi_password:"密码",
settings_save_wifi:"保存 Wi-Fi",
settings_clear_wifi:"清除 Wi-Fi",
settings_wifi_ssid_required:"请填写 Wi-Fi SSID",
settings_validating_wifi:"正在检查 Wi-Fi...",
settings_wifi_saved:"Wi-Fi 已保存。",
settings_wifi_saved_reopen:"Wi-Fi 已保存。如页面断开，请重新打开 {ip}。",
settings_wifi_cleared:"Wi-Fi 网络已清除。",
settings_network_access:"网络",
settings_network_note:"修改 Wi-Fi 后访问地址可能变化，请确认能重新打开新地址。",
settings_tuner_runtime:"调谐与音频",
settings_tuner_note:"实时生效，无需重启。",
settings_device_runtime:"设备与 USB 音频",
settings_device_note:"修改后请在本区保存。",
settings_uac_digital_gain:"UAC 数字增益 dB",
settings_hardware_profile:"硬件配置",
settings_hardware_note:"以下硬件选项重启后生效。",
settings_runtime_runtime:"实时",
settings_volume:"音量 %",
settings_deemphasis:"去加重",
settings_off:"关闭",
settings_fm_bandwidth:"FM 带宽 kHz",
settings_am_bandwidth:"AM 带宽 kHz",
settings_agc:"AGC",
settings_antenna:"天线",
settings_audio_mode:"音频模式",
settings_auto_stereo:"自动立体声",
settings_mono:"单声道",
settings_mpx:"MPX",
settings_squelch:"静噪 dB",
settings_muted:"静音",
settings_fm_softmute:"FM 软静音",
settings_am_softmute:"AM 软静音",
settings_ims:"IMS",
settings_eq:"EQ",
settings_auto_squelch:"自动静噪",
settings_save_tuner:"保存调谐设置",
settings_tuner_saved:"调谐设置已保存。",
settings_ble_toggle:"启用蓝牙控制",
settings_ble_saving:"保存中...",
settings_ble_saved_reboot:"蓝牙设置已保存，重启后生效。",
settings_tcp_toggle:"启用 TCP 控制端口",
settings_tcp_password:"TCP 密码",
settings_tcp_saving:"保存中...",
settings_tcp_saved_reboot:"TCP 设置已保存，重启后生效。",
settings_tcp_password_empty:"密码不能为空。",
settings_tcp_port:"TCP 端口",
settings_tcp_port_invalid:"端口须为 1..65535。",
settings_net_audio:"网络音频 (RTP)",
settings_net_audio_note:"固定 RTP/UDP 推送地址。RTSP 临时接管同一条流时仍会保留，不会另开一路。",
settings_net_audio_toggle:"启用固定 RTP/UDP 推送",
settings_net_audio_host:"接收端地址",
settings_net_audio_port:"RTP 端口",
settings_net_audio_saving:"保存中...",
settings_net_audio_applied:"网络音频设置已应用。",
settings_net_audio_test_tone:"发送测试音",
settings_net_audio_playing:"播放中...",
settings_rtsp:"RTSP（会话控制）",
settings_rtsp_note:"仅 TCP 控制（默认 :8554）。PLAY 将同一条 RTP 流切到客户端，TEARDOWN 停止推送。建议同一时间只用一种模式。",
settings_rtsp_toggle:"启用 RTSP 服务",
settings_rtsp_port:"RTSP 端口 (TCP)",
settings_rtsp_saving:"保存中...",
settings_rtsp_applied:"RTSP 设置已应用。",
settings_rtsp_listening:"监听中",
settings_rtsp_playing:"播放中",
settings_apply:"应用",
settings_save_device:"保存设备设置",
settings_device_saved:"设备设置已保存。",
settings_saving:"保存中...",
settings_clearing:"清除中...",
settings_required:"请填写 {label}",
settings_must_number:"{label} 必须是数字",
settings_gain_range:"增益必须在 0..10 dB 之间。",
system_title:"系统 · TEF6686-ESP32-IDF",
system_admin_section:"系统、安全与 OTA",
system_firmware:"固件",
system_hardware:"硬件",
system_runtime:"运行状态",
system_wifi:"Wi-Fi",
system_ota_upgrade:"OTA 升级",
system_maintenance:"维护",
system_security:"安全",
system_audio:"音频",
system_status_readonly:"状态",
system_action_admin:"操作",
system_firmware_note:"当前固件与 OTA 分区状态。",
system_wifi_note:"当前网络模式和地址。",
system_runtime_note:"内存与运行时长。",
system_audio_note:"当前音频输入与增强状态。",
system_ota_note:"上传 *_app.bin 后重启即可切换到新固件；升级前会先保存待写入设置。",
system_security_note:"修改设置页和系统页共用的管理员密码。",
system_maintenance_note:"重启设备，配置保持不变；音频会短暂中断。",
system_hardware_note:"硬件能力与 TEF 晶振。",
system_audio_profile:"输入模式",
system_audio_enhancer:"DSP 增强",
system_version:"版本",
system_running:"当前运行",
system_boot:"启动分区",
system_next:"下一个 OTA 槽",
system_chip_model:"芯片型号",
system_chip_revision:"版本修订",
system_cpu_cores:"CPU 核心数",
system_flash_size:"Flash 大小",
system_psram:"PSRAM",
system_tef_xtal:"TEF 晶振",
system_tef_tuner:"TEF 调谐芯片",
system_tef_fmsi_unlocked:"FMSI 已解锁",
system_tef_fmsi_native:"原生 FMSI",
system_free_heap:"当前空闲堆",
system_minimum_free_heap:"历史最小空闲堆",
system_largest_free_block:"最大连续空闲块",
system_internal_free:"内部 RAM 空闲",
system_psram_free:"PSRAM 空闲",
system_not_available:"无",
system_uptime:"运行时长",
system_wifi_mode:"模式",
system_wifi_connected:"已连接",
system_wifi_ip:"IP",
system_wifi_ap_ssid:"AP SSID",
system_note:"查看系统状态并执行本地固件升级。",
system_password_state:"密码状态",
system_default_password_active:"正在使用默认密码",
system_user_password_active:"正在使用用户密码",
system_new_password:"新密码",
system_confirm_password:"确认密码",
system_change_password:"修改密码",
system_password_length:"密码长度须为 4 到 63 个字符",
system_password_mismatch:"两次输入的密码不一致",
system_password_changed:"密码已修改，请重新登录。",
system_usb_reset:"可通过 USB 串口命令重置 Web Admin 密码。",
system_changing:"修改中...",
system_login_again:"请重新登录。",
system_ota_current:"当前固件",
system_ota_target:"目标槽",
system_ota_file:"OTA app 镜像",
system_ota_choose:"请选择为本设备构建的 *_app.bin，切勿上传 *_flash.bin。",
system_ota_upload:"上传并安装",
system_ota_progress:"进度",
system_ota_login_hint:"OTA 升级需要先登录 Web Admin。",
system_ota_no_file:"请先选择固件 .bin。",
system_ota_flash_file:"这里不能上传 *_flash.bin，请选择用于 OTA 的 *_app.bin。",
system_ota_uploading:"上传中...",
system_ota_written:"升级已写入 {partition}，重启后启用。",
system_ota_failed:"OTA 失败：{error}",
system_ota_idle:"当前没有升级任务。",
system_ota_reboot:"重启到升级固件",
system_ota_rebooting:"设备正在重启，恢复后请重新打开页面。",
system_restart:"重启",
system_soft_reboot:"软重启",
system_reboot_device:"重启设备",
system_reboot_confirm:"现在重启？音频会短暂中断，设置会先自动保存。",
system_reboot_login_hint:"重启需要先登录 Web Admin。",
system_rebooting:"重启中...",
system_rebooting_msg:"设备正在重启，恢复后请重新打开页面。",
system_reboot_failed:"重启失败：{error}",
audio_title:"网页音频",
audio_play:"播放",
audio_stop:"停止",
audio_format:"格式",
audio_fmt_pcm:"PCM 无损 (48k)",
audio_fmt_adpcm:"ADPCM 省流 (397k)",
audio_volume:"音量（本地）",
audio_status_stopped:"已停止",
audio_status_connecting:"连接中...",
audio_status_playing:"播放中",
audio_status_error:"音频流错误",
audio_connected:"已连接，正在缓冲...",
audio_no_auth:"网页音频需要先登录。",
audio_worklet_fallback:"低延迟音频不可用，已切换兼容模式。",
audio_raw_warning:"DISC / IQ 直出：监听音量已限幅 25%，保护听力。",
audio_closed_auth:"音频被拒绝：需要登录。",
audio_closed_capacity:"音频被拒绝：已达到 2 路并发上限。",
audio_closed_generic:"音频流已关闭。",
audio_rate:"码率",
audio_buffer:"缓冲",
audio_drops:"丢帧",
audio_raw_badge:"DISC / IQ",
audio_error:"音频错误：{error}",
v3_disc_profile:"DISC 档位",
v3_iq_bw:"IQ 带宽",
v3_iq_offset:"IQ 偏置",
v3_decoder_text:"解码文本",
v3_login_required:"切换模式需要先登录。",
v3_mode_set:"模式已切换。",
v3_disc_set:"DISC 已应用。",
v3_iq_set:"IQ 已应用。",
v3_error:"模式切换失败：{error}",
system_nvs_health:"存储健康",
system_nvs_health_note:"启动以来的闪存写入、去重与待写入状态。",
system_nvs_used:"已用 / 总条目",
system_nvs_free:"空闲率",
system_nvs_commits:"本次启动写入",
system_nvs_skipped:"省下的重复写入",
system_nvs_dirty:"待写入",
system_nvs_last_error:"最近错误",
system_nvs_ok:"健康",
system_nvs_warn:"空闲不足",
system_nvs_none:"无",
system_nvs_stats_error:"统计错误：{error}",
system_nvs_stats_label:"统计错误",
system_fanout:"音频分发",
system_fanout_note:"当前音频输出与浏览器音频流。",
system_fanout_clients:"浏览器音频流",
system_fanout_codec:"编码",
system_fanout_ring:"环形缓冲 / 已写帧",
system_fanout_rejected:"限流拒绝 / 鉴权拒绝",
system_fanout_unavailable:"音频分发不可用",
system_fanout_no_clients:"当前没有活跃音频流",
system_fanout_consumer_line:"读 {read} · 丢 {drop} · 溢出 {overrun} · 缓冲 {buf}",
system_fanout_client_line:"槽 {slot} {codec} · 序号 {seq} · 已发 {frames} 帧 · 错误 {err}",
status_running:"运行中",
status_mono:"单声道",
badge_seeking:"搜台中...",
badge_disc:"DISC · {profile}",
badge_iq:"IQ · {off} Hz",
badge_iq_draft:"IQ · {off} Hz · 实验",
badge_offline:"已断开 · 重连中",
api_err_iq_am_band_only:"IQ 仅支持 LW / MW / SW 波段。",
api_err_unsupported:"当前设备或固件不支持该选项。",
api_err_busy:"设备正忙（扫台、搜索或 DISC / IQ 输出中），请稍后再试。",
api_err_invalid_arg:"参数无效。",
api_err_invalid_port:"端口须为 1..65535。",
api_err_invalid_ota_app_image:"不是有效的 OTA app 镜像。",
api_err_rate_limited:"尝试过多，请稍后再试。",
api_err_auth_required:"需要登录。",
api_err_auth_locked:"密码错误次数过多，已临时锁定，请稍后再试。",
api_err_invalid_password:"密码错误。",
api_err_invalid_token:"登录会话已过期或无效，请重新登录。",
api_err_invalid_json:"请求 JSON 格式无效。",
api_err_not_found:"请求的接口或资源不存在。",
api_err_method_not_allowed:"当前接口不支持该请求方法。",
api_err_nvs_flush_failed:"设置保存失败，操作已取消。",
api_err_out_of_memory:"设备内存不足，请稍后再试。",
api_err_mpx_requires_fm_wfm:"MPX 基带分析仪仅支持 FM / OIRT WFM 模式。",
api_err_mpx_capture_timeout:"MPX 基带采样超时，请重试。",
api_err_mpx_buffer_overflow:"MPX 频谱数据缓冲溢出。",
api_err_sweep_buffer_overflow:"扫频结果缓冲溢出。",
api_err_invalid_action:"无效的操作指令。",
api_err_tuner_busy:"调谐器正忙于其他扫描任务。",
api_err_unsupported_sweep_band:"当前波段不支持频谱扫频。",
api_err_sweep_blocked_by_state:"搜台或 DISC / IQ 原始模式下无法扫频。",
api_err_invalid_sweep_range:"扫频频率范围或波段无效。",
api_err_audio_bus_unavailable:"音频总线当前不可用。",
api_err_audio_hdr_format:"音频流头格式异常。",
api_err_audio_stream_busy:"音频流连接数已达上限。",
api_err_audio_stream_oom:"音频流分配内存不足。",
api_err_digital_audio_not_supported:"当前板型不支持数字音频功能。",
api_err_i2s_audio_not_supported:"当前板型不支持 I2S 数字音频。",
api_err_disabled_by_firmware:"当前固件未启用此功能。",
api_err_confirm_required:"需要二次确认才能执行此操作。",
api_err_confirmation_required:"需要二次确认才能执行此操作。",
api_err_missing_enabled:"缺少 enabled 开关参数。",
api_err_invalid_http_url:"无效的 HTTP 下载地址。",
api_err_url_too_long:"下载地址过长。",
api_err_invalid_preset:"无效的音频增强预设。",
api_err_invalid_profile:"无效的音频输入配置。",
api_err_invalid_size:"OTA 固件大小无效。",
api_err_invalid_static_ip:"静态 IP 配置格式无效。",
api_err_invalid_xtal:"无效的 TEF6686 晶振配置。",
api_err_storage_unavailable:"设备 LittleFS 存储分区不可用。",
api_err_logbook_write_failed:"写入收听日志失败。",
api_err_logbook_clear_failed:"清空收听日志失败。",
api_err_logbook_quota_full:"收听日志存储空间已满。",
api_err_wifi_required_or_busy:"需要先连接 Wi-Fi 或已有下载任务进行中。",
api_err_no_update_partition:"未找到可用的 OTA 更新分区。",
api_err_ota_begin_failed:"启动 OTA 升级失败。",
api_err_ota_recv_failed:"接收 OTA 固件数据失败。",
api_err_ota_write_failed:"写入 OTA 固件到闪存失败。",
api_err_ota_end_failed:"OTA 固件校验失败。",
api_err_set_boot_partition_failed:"切换 OTA 启动分区失败。",
api_err_reboot_task_failed:"调度设备重启失败。",
settings_tcp_status_listening:"正在监听 TCP 端口 {port}",
settings_tcp_status_connected:"正在监听 TCP 端口 {port} · 客户端已连接",
settings_tcp_status_disabled:"未监听 · 未启用",
settings_tcp_status_password_not_set:"未监听 · 尚未设置 TCP 密码",
settings_tcp_status_wifi_not_ready:"未监听 · Wi-Fi 未就绪",
settings_tcp_status_reboot_required:"未监听 · 配置已保存，重启后生效",
tune_down:"降低频率",
tune_up:"升高频率",
seek_down:"向下搜台",
seek_up:"向上搜台",
seek_stop:"停止搜台",
tune_hint:"点击或按 F 直输频率 · 滚轮/←→ 调台 (Shift ×5) · ↑↓ 切步进 · Space 播放 · M 静音",
tune_login_required:"调台需要先登录。",
tune_raw_blocked:"请先退出 DISC / IQ 再调频。",
tune_bad_input:"{band} 波段频率无效。",
tune_error:"调频失败：{error}",
audio_mute:"静音",
audio_unmute:"取消静音",
audio_reconnect:"重新连接",
audio_wave:"实时波形",
ctx_title_fm:"FM 选项",
ctx_title_nfm:"NFM 选项",
ctx_title_am:"AM 选项",
ctx_title_ssb:"SSB 选项",
ctx_title_decoder:"电文解码",
ctx_title_disc:"鉴频输出",
ctx_title_iq:"I/Q 输出",
v3_am_filter:"AM 滤波",
v3_am_auto:"默认",
v3_fm_bw:"FM 带宽",
v3_fm_auto:"自动",
v3_no_mute:"调台不静音",
v3_ssb_agc:"AGC 速度",
v3_agc_slow:"AGC 慢",
v3_agc_fast:"AGC 快",
v3_side_both:"双边",
v3_polar_off:"极化关",
v3_polar_stereo:"极化立体声",
v3_polar_mono:"极化单声道",
v3_polar_state:"极化：{active} · 锁定：{locked}",
v3_fmsi_on:"FMSI 开",
v3_fmsi_off:"FMSI 关",
v3_decoder_switch:"解码",
v3_dec_running:"运行中",
v3_dec_stopped:"已停止",
rtty_0:"45/170",
rtty_1:"50/450",
rtty_2:"75/170",
v3_reverse:"反相",
v3_copy:"复制",
v3_clear:"清空",
v3_autoscroll:"自动滚屏",
v3_copied:"已复制。",
v3_copy_failed:"复制失败。",
v3_exit_raw:"退出并恢复收听",
v3_exit_disc:"退出鉴频",
v3_exit_iq:"退出 I/Q",
v3_saved:"已应用。",
v3_raw_exit_ok:"已退出，恢复普通收听。",
v3_draft_tag:"实验，待真机校准",
v3_disc_analog_note:"外部 ADC 输入：隔直电容可能削弱低频 4FSK，数字模式建议使用 TEF 数字 I2S。",
v3_iq_v102_hint:"当前芯片仅支持 12 kHz 低中频，立体声与零中频不可用。",
v3_iq_analog_hint:"外部 ADC 输入：不支持零中频。",
v3_iq_draft_hint:"实验模式，待真机校准；稳定使用请选 12 kHz 低中频。",
iq_off_12:"12 kHz 低中频（推荐）",
iq_off_8:"8 kHz 立体声（实验）",
iq_off_6:"6 kHz 立体声（实验）",
iq_off_0:"0 Hz 零中频（实验）",
disc_prof_auto:"auto · 按波段自动",
disc_prof_nfm12:"nfm12 · DMR / P25 / NXDN",
disc_prof_nfm17:"nfm17 · DMR / P25 / NXDN",
disc_prof_fm28:"fm28 · APRS / AIS / 9600",
disc_prof_fm32:"fm32 · 宽带 FM",
disc_prof_fm36:"fm36 · 宽带 FM",
disc_prof_fm42:"fm42 · 宽带 FM",
disc_prof_fm48:"fm48 · 最宽 FM",
guide_disc_onair:"声卡选 TEF668X Audio · Real (mono) · IF Centre 0 Hz",
guide_disc_dsd:"TEF668X Audio 48k/16-bit/立体声 · 关闭主机 AGC",
guide_disc_direwolf:"AUDIO 48000 1 · MODEM 9600（用 fm28）",
guide_disc_multimon:"arecord -f S16_LE -r 48000 -c 1 | multimon-ng -t raw -",
guide_iq_onair:"声卡选 TEF668X Audio · Real (mono) · IF Centre 12000 Hz",
guide_iq_dream:"IF/real · 本振 12 kHz",
guide_iq_sdr:"实数 IF（不要复数 I/Q）",
guide_iq_exp_onair:"选 I/Q Stereo（L=I, R=Q）· IF Centre 8000 / 0 Hz",
guide_iq_exp_sdr:"复数 I/Q · 本振 0 / 6 / 8 kHz · 关闭软件 AGC/DC 修正",
raw_banner:"直出中：{detail} · 后处理已旁路 · 浏览器监听限幅 25%。",
settings_advanced_tuner:"进阶调谐参数",
settings_fm_bw_hint:"0 = 自动；手动 56..311 kHz。",
settings_am_bw_hint:"常规 3/4/6/8 kHz；14 档扩展滤波在首页模式面板调整。",
settings_agc_0:"0 · 最高灵敏度",
settings_agc_1:"1 · 标准",
settings_agc_2:"2 · 中衰减",
settings_agc_3:"3 · 强台衰减",
settings_squelch_hint:"-1 或 0 = 关闭静噪。",
settings_wifi_power_off_warn:"关闭射频会立即断开此页面，需通过 USB 串口命令或重新配网恢复，继续？",
settings_net_audio_diag:"RTP 状态",
settings_net_audio_diag_line:"发包 {packets} · 错误 {errors} · 丢包 {drops} · 对端 {peer} · 最后错误 {err}",
settings_refresh_diag:"刷新",
settings_ble_tcp_section:"控制端口（BLE / TCP）",
settings_ble_tcp_note:"蓝牙与 TCP 设置重启后生效。",
settings_rtp_section:"网络音频与控制端口",
settings_goto_reboot:"前往系统页重启 →",
settings_default_pw_warn:"当前正在使用默认 Web 管理密码，建议尽快在系统页「安全」中修改。",
settings_go_change_pw:"去修改密码 →",
settings_tcp_password_placeholder:"输入 TCP 密码",
settings_tcp_password_set_placeholder:"已设置，输入新密码可更改",
settings_net_audio_host_placeholder:"例如 192.168.1.50",
settings_net_audio_section:"网络音频（RTP / RTSP）",
settings_audio_device_section:"音频处理与设备参数",
settings_dirty_badge:"未保存",
settings_dirty_summary:"有 {count} 处未保存改动，点击定位",
settings_pw_show:"显示",
settings_pw_hide:"隐藏",
settings_wifi_pw_hint:"仅开放网络可留空；点击「保存 Wi-Fi」后生效。",
settings_tcp_pw_hint_set:"已设置密码；留空保持不变，输入新密码可修改。",
settings_tcp_pw_hint_unset:"未设置密码时，不会启动 TCP 端口监听（默认 7373）。",
settings_tcp_badge_listening:"监听中 :{port}",
settings_tcp_badge_connected:"已连接 :{port}",
settings_tcp_badge_disabled:"未启用",
settings_tcp_badge_password_not_set:"未设密码",
settings_tcp_badge_wifi_not_ready:"等待 Wi-Fi",
settings_tcp_badge_reboot_required:"需重启生效",
settings_rtp_running:"推送中",
settings_rtp_idle:"待机",
settings_rtsp_idle:"未启动",
system_default_pw_banner:"当前正在使用默认 Web 管理密码，建议尽快在下方「安全」中修改。",
system_go_security:"去修改密码 →",
system_nvs_hint:"去重与 2–3 秒合并写入可减少 Flash 磨损；待写入会在数秒内或重启/OTA 前自动完成。",
system_fanout_total:"累计服务路数",
system_wifi_rssi:"信号强度 (RSSI)",
system_wifi_channel:"主信道",
system_wifi_disconnects:"断线次数",
system_audio_sample_rate:"采样率",
system_audio_i2s_role:"I2S 主从",
system_audio_enhancer_preset:"DSP 预设",
system_audio_digital_gain:"数字增益",
system_diag_title:"性能诊断（I2S / HTTP）",
system_diag_http_clients:"HTTP 活跃连接",
system_diag_audio_running:"音频任务运行",
system_diag_loop:"音频任务耗时 平均 / 最大 (us)",
system_diag_i2s_timeout:"I2S 读超时",
system_diag_i2s_error:"I2S 读错误",
system_diag_ota_recv_fail:"OTA 接收失败",
system_diag_http_asset:"HTTP 静态资源 平均 / 最大耗时 (us)",
system_actions_title:"安全、OTA 与重启",
system_ota_warning:"切勿上传 *_flash.bin；升级前会自动保存设置，写入期间勿断电。",
system_ota_file_selected:"已选择：{name} · {size}",
system_ota_file_none:"未选择文件。",
system_copy_diag:"复制诊断摘要",
system_copy_diag_ok:"诊断摘要已复制。",
system_copy_diag_fail:"复制失败。"
}
};
const I18N={
lang:'en',
t(key,vars){
const msg=(I18N_MESSAGES[this.lang]&&I18N_MESSAGES[this.lang][key])||I18N_MESSAGES.en[key]||key;
return msg.replace(/\{([a-zA-Z0-9_]+)\}/g,(_,name)=>vars&&vars[name]!==undefined?String(vars[name]):'');
},
apply(){
document.querySelectorAll('[data-i18n]').forEach(el=>{el.textContent=this.t(el.getAttribute('data-i18n'))});
document.querySelectorAll('[data-i18n-title]').forEach(el=>{el.title=this.t(el.getAttribute('data-i18n-title'))});
document.querySelectorAll('[data-i18n-placeholder]').forEach(el=>{el.placeholder=this.t(el.getAttribute('data-i18n-placeholder'))});
document.querySelectorAll('[data-lang-toggle]').forEach(el=>{el.textContent=this.t('lang_label')});
document.documentElement.lang=this.lang==='zh'?'zh-CN':'en';
},
set(code){
this.lang=I18N_MESSAGES[code]?code:'en';
localStorage.setItem('lang',this.lang);
this.apply();
document.dispatchEvent(new CustomEvent('i18nchange',{detail:{lang:this.lang}}));
},
toggle(){this.set(this.lang==='en'?'zh':'en')},
init(titleKey){
const saved=localStorage.getItem('lang');
const auto=navigator.language&&navigator.language.startsWith('zh')?'zh':'en';
this.lang=I18N_MESSAGES[saved]?saved:auto;
this.apply();
if(titleKey)document.title=this.t(titleKey);
document.querySelectorAll('[data-lang-toggle]').forEach(el=>el.addEventListener('click',()=>this.toggle()));
document.addEventListener('i18nchange',()=>{if(titleKey)document.title=this.t(titleKey)});
}
};
window.I18N=I18N;
function formatApiError(code){
const raw=code===undefined||code===null?'':String(code).trim();
if(!raw)return'unknown';
const key='api_err_'+raw;
let msg=I18N.t(key);
if(msg!==key)return msg;
const norm='api_err_'+raw.toLowerCase().replace(/[^a-z0-9]+/g,'_').replace(/^_|_$/g,'');
msg=I18N.t(norm);
return msg===norm?raw:msg;
}
window.formatApiError=formatApiError;
// Shared Web Admin session UI. Protected nav clicks open a common login dialog.
(function(){
const TOKEN_KEY='adminToken';
let memoryToken='';
function storageGet(storageName,key){
try{return window[storageName].getItem(key)||''}
catch(e){return''}
}
function storageSet(storageName,key,value){
try{window[storageName].setItem(key,value)}
catch(e){}
}
function storageRemove(storageName,key){
try{window[storageName].removeItem(key)}
catch(e){}
}
function readStoredToken(){
const local=storageGet('localStorage',TOKEN_KEY);
if(local)return local;
const session=storageGet('sessionStorage',TOKEN_KEY);
if(session){
storageSet('localStorage',TOKEN_KEY,session);
storageRemove('sessionStorage',TOKEN_KEY);
}
return session||memoryToken;
}
function writeStoredToken(token){
memoryToken=token||'';
storageSet('localStorage',TOKEN_KEY,memoryToken);
storageRemove('sessionStorage',TOKEN_KEY);
}
function clearStoredToken(){
memoryToken='';
storageRemove('localStorage',TOKEN_KEY);
storageRemove('sessionStorage',TOKEN_KEY);
}
let authToken=readStoredToken();
let busy=false;
let requiresAuth=false;
let pendingHref='';
let logoutBtn=null,loginBtn=null,stateText=null;
let modal=null,modalTitle=null,modalPrompt=null,modalPasswordLabel=null,modalPassword=null,modalLoginBtn=null,modalCancelBtn=null,modalMsg=null;
let navLinks=[];
let onLoginCallback=null,onLogoutCallback=null,onCancelCallback=null;
let loginFailHandler=null;
function tr(key,vars){return window.I18N?I18N.t(key,vars):key}
function el(id){return document.getElementById(id)}
function isLoggedIn(){return !!authToken}
function getToken(){return authToken}
function isCurrentTarget(href){
if(!href)return true;
const target=new URL(href,window.location.href);
return target.pathname===window.location.pathname&&target.search===window.location.search;
}
function updateModalText(){
if(!modal)return;
if(modalTitle)modalTitle.textContent=tr('auth_title');
if(modalPrompt)modalPrompt.textContent=tr('auth_prompt');
if(modalPasswordLabel)modalPasswordLabel.textContent=tr('auth_password_short');
if(modalPassword)modalPassword.placeholder=tr('auth_password_short');
if(modalLoginBtn&&!busy)modalLoginBtn.textContent=tr('auth_login');
if(modalCancelBtn)modalCancelBtn.textContent=tr('auth_cancel');
}
function ensureModal(){
if(modal)return;
modal=document.createElement('div');
modal.className='auth-modal hidden';
modal.setAttribute('role','dialog');
modal.setAttribute('aria-modal','true');
modal.innerHTML=
'<div class="auth-dialog">'
+'<div class="auth-dialog-head">'
+'<div><h2 id="authModalTitle"></h2><p id="authModalPrompt" class="note"></p></div>'
+'</div>'
+'<label class="field"><span id="authModalPasswordLabel"></span><input id="authModalPassword" type="password" autocomplete="current-password"></label>'
+'<div id="authModalMsg" class="msg" aria-live="polite"></div>'
+'<div class="actions auth-dialog-actions"><button id="authModalLoginBtn"></button><button id="authModalCancelBtn" class="secondary" type="button"></button></div>'
+'</div>';
document.body.appendChild(modal);
modalTitle=el('authModalTitle');
modalPrompt=el('authModalPrompt');
modalPasswordLabel=el('authModalPasswordLabel');
modalPassword=el('authModalPassword');
modalLoginBtn=el('authModalLoginBtn');
modalCancelBtn=el('authModalCancelBtn');
modalMsg=el('authModalMsg');
modalLoginBtn.addEventListener('click',login);
modalCancelBtn.addEventListener('click',()=>hideLogin(true));
modalPassword.addEventListener('keydown',e=>{
if(e.key==='Enter')login();
if(e.key==='Escape')hideLogin(true);
});
modal.addEventListener('click',e=>{if(e.target===modal)hideLogin(true)});
updateModalText();
}
function setBusy(on){
busy=on;
ensureModal();
modalLoginBtn.disabled=on;
modalLoginBtn.textContent=tr(on?'auth_logging_in':'auth_login');
modalPassword.disabled=on;
}
function showLogin(targetHref,message){
if(isLoggedIn())return;
pendingHref=targetHref||pendingHref||window.location.href;
ensureModal();
updateModalText();
if(modalMsg){
modalMsg.textContent=message||'';
modalMsg.className='msg'+(message?' warn':'');
}
modal.classList.remove('hidden');
setTimeout(()=>modalPassword.focus(),0);
}
function hideLogin(cancelled){
if(busy)return;
if(modal)modal.classList.add('hidden');
if(modalMsg){
modalMsg.textContent='';
modalMsg.className='msg';
}
if(cancelled===true&&onCancelCallback)onCancelCallback();
}
function applyState(){
const logged=isLoggedIn();
document.querySelectorAll('.auth-bar').forEach(node=>{
node.classList.remove('hidden');
});
if(stateText){
stateText.textContent=logged?tr('auth_logged_in'):'';
stateText.className='auth-state'+(logged?' logged-in':'');
}
if(loginBtn)loginBtn.classList.toggle('hidden',logged);
if(logoutBtn)logoutBtn.classList.toggle('hidden',!logged);
document.querySelectorAll('[data-auth-gate]').forEach(node=>{
const required=node.getAttribute('data-auth-gate')==='required';
node.classList.toggle('hidden',required&&!logged);
});
}
async function login(){
ensureModal();
const password=modalPassword.value;
if(!password){
reportLoginFail(tr('auth_password_required'));
return;
}
setBusy(true);
try{
const r=await fetch('/api/auth/login',{
method:'POST',
headers:{'Content-Type':'application/json'},
body:JSON.stringify({password})
});
const body=await r.json().catch(()=>({}));
if(!r.ok)throw new Error(body.error||r.statusText);
authToken=body.token||'';
writeStoredToken(authToken);
modalPassword.value='';
setBusy(false);
hideLogin();
applyState();
if(onLoginCallback)onLoginCallback(authToken);
if(pendingHref&&!isCurrentTarget(pendingHref)){
const target=pendingHref;
pendingHref='';
window.location.href=target;
return;
}
pendingHref='';
}catch(e){
setBusy(false);
reportLoginFail(e.message);
}
}
function logout(message){
authToken='';
clearStoredToken();
applyState();
if(onLogoutCallback)onLogoutCallback(message);
if(requiresAuth)showLogin(window.location.href,message||tr('auth_login_again'));
}
function clearSession(message){
logout(message);
}
async function apiPost(path,data,useAuth){
const headers={'Content-Type':'application/json'};
if(useAuth)headers.Authorization='Bearer '+authToken;
const r=await fetch(path,{method:'POST',headers,body:JSON.stringify(data)});
const json=await r.json().catch(()=>({}));
if(!r.ok)throw new Error(json.error||r.statusText);
return json;
}
async function apiGet(path,useAuth){
const headers={};
if(useAuth)headers.Authorization='Bearer '+authToken;
const r=await fetch(path,{method:'GET',headers});
const json=await r.json().catch(()=>({}));
if(!r.ok)throw new Error(json.error||('http_'+r.status));
return json;
}
async function apiDelete(path,useAuth){
const headers={};
if(useAuth)headers.Authorization='Bearer '+authToken;
const r=await fetch(path,{method:'DELETE',headers});
const json=await r.json().catch(()=>({}));
if(!r.ok)throw new Error(json.error||('http_'+r.status));
return json;
}
function handleAuthError(e){
if(e&&(e.message==='auth_required'||e.message==='auth_invalid')){
clearSession(tr('auth_login_again'));
return true;
}
return false;
}
function bind(){
logoutBtn=el('authLogoutBtn');
loginBtn=el('authLoginBtn');
stateText=el('authState');
navLinks=Array.from(document.querySelectorAll('a[data-auth]'));
navLinks.forEach(a=>{
a.addEventListener('click',e=>{
if(a.getAttribute('data-auth')!=='required'||isLoggedIn())return;
e.preventDefault();
showLogin(a.href);
});
});
document.querySelectorAll('[data-auth-open]').forEach(node=>{
node.addEventListener('click',()=>showLogin(window.location.href));
});
if(logoutBtn)logoutBtn.addEventListener('click',()=>logout(tr('auth_logged_out')));
if(window.I18N){
document.addEventListener('i18nchange',()=>{
updateModalText();
applyState();
});
}
}
function reportLoginFail(message){
ensureModal();
if(modalMsg){
modalMsg.textContent=message;
modalMsg.className='msg err';
}
if(loginFailHandler)loginFailHandler(message);
else if(window.console)console.warn('login failed:',message);
}
function init(options){
options=options||{};
requiresAuth=!!options.requiresAuth;
onLoginCallback=options.onLogin||null;
onLogoutCallback=options.onLogout||null;
onCancelCallback=options.onCancel||null;
loginFailHandler=options.onLoginFail||null;
bind();
applyState();
window.addEventListener('storage',e=>{
if(e.key!==TOKEN_KEY)return;
authToken=e.newValue||'';
applyState();
if(authToken&&onLoginCallback)onLoginCallback(authToken);
if(!authToken&&onLogoutCallback)onLogoutCallback(tr('auth_logged_out'));
});
setTimeout(()=>{
updateModalText();
applyState();
if(requiresAuth&&!isLoggedIn())showLogin(window.location.href);
},0);
}
window.AuthBar={
init,
isLoggedIn,
getToken,
apiPost,
apiGet,
apiDelete,
handleAuthError,
clearSession,
logout,
showLogin,
_refresh:applyState
};
})();
