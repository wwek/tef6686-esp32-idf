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
auth_prompt:"Log in to manage settings and system actions.",
auth_cancel:"Cancel",
auth_password_required:"Password required.",
auth_password_short:"Password",
status_title:"TEF6686 Status",
status_connected:"Connected",
status_disconnected:"Disconnected",
status_stereo:"Stereo",
status_seeking:"Seeking",
status_level:"Level",
status_snr:"SNR",
status_usn:"USN",
status_wam:"WAM",
status_offset:"Offset",
status_firmware:"Firmware",
status_uptime:"Uptime",
yes:"Yes",
no:"No",
enabled:"Enabled",
disabled:"Disabled",
settings_title:"TEF6686 Settings",
settings_admin:"Web Admin",
settings_admin_active:"Web Admin active",
settings_login:"Log in",
settings_logged_in:"Logged in",
settings_logged_in_default:"Logged in with default password",
settings_logout:"Log out",
settings_login_again:"Log in again.",
settings_audio_input:"Audio Input",
settings_reboot_required:"Reboot required",
settings_input_profile:"Input profile",
settings_default:"Default",
settings_tef_digital_i2s:"TEF digital I2S",
settings_external_adc:"External ADC",
settings_save_profile:"Save profile",
settings_profile_saved:"Profile saved. Reboot required.",
settings_tef_module:"TEF Module",
settings_tef_xtal:"Crystal",
settings_save_tef_config:"Save TEF config",
settings_tef_config_saved:"TEF config saved. Reboot required.",
settings_tef_config_saved_active:"TEF config saved. Current boot already uses this crystal.",
settings_audio_processing:"Audio Processing",
settings_audio_enhancer:"DSP enhancement",
settings_audio_enhancer_toggle:"Enable DSP enhancement",
settings_audio_enhancer_preset:"DSP preset",
settings_dsp_preset_external_adc:"External ADC dedicated DSP",
settings_dsp_preset_tef_digital_clean:"TEF digital I2S clean",
settings_dsp_preset_voice_clarity:"Voice clarity",
settings_dsp_preset_weak_signal_soft:"Weak signal soft",
settings_audio_enhancer_saving:"Saving...",
settings_audio_enhancer_saved:"DSP enhancement updated.",
settings_wifi:"Wi-Fi",
settings_current:"Current",
settings_wifi_power_state:"Wi-Fi power",
settings_wifi_power_off:"Radio off",
settings_wifi_power_normal:"Normal",
settings_wifi_power_sleep:"Modem sleep",
settings_apply_wifi_power:"Apply power",
settings_wifi_connected:"connected",
settings_wifi_not_connected:"not connected",
settings_ssid:"SSID",
settings_wifi_password:"Password",
settings_save_wifi:"Save Wi-Fi",
settings_clear_wifi:"Clear Wi-Fi",
settings_wifi_ssid_required:"Wi-Fi SSID required",
settings_validating_wifi:"Validating Wi-Fi...",
settings_wifi_saved:"Wi-Fi saved.",
settings_wifi_saved_reopen:"Wi-Fi saved. Reopen {ip} if this page disconnects.",
settings_wifi_cleared:"Wi-Fi STA config cleared.",
settings_network_access:"Network Access",
settings_network_note:"Wi-Fi controls how this Web UI is reached. Save only when you can reopen the new address.",
settings_tuner:"Tuner",
settings_tuner_runtime:"Tuner & Audio Runtime",
settings_tuner_note:"Real-time tuner and audio processing; takes effect immediately without reboot.",
settings_device:"Device",
settings_device_runtime:"Device & USB Audio",
settings_device_note:"Application-level device choices; save within this sub-block.",
settings_uac_digital_gain:"UAC digital gain dB",
settings_hardware_profile:"Hardware Profile",
settings_hardware_note:"Boot-time hardware choices are stored in NVS and only take effect after restart.",
settings_runtime_runtime:"Runtime",
settings_volume:"Volume %",
settings_deemphasis:"Deemphasis",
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
settings_fm_softmute:"FM softmute",
settings_am_softmute:"AM softmute",
settings_ims:"IMS",
settings_eq:"EQ",
settings_auto_squelch:"Auto squelch",
settings_save_tuner:"Save tuner settings",
settings_tuner_saved:"Tuner settings saved.",
settings_ble_toggle:"Enable BLE control port",
settings_ble_saving:"Saving...",
settings_ble_saved_reboot:"BLE setting saved. Reboot required.",
settings_tcp_toggle:"Enable TCP control port (xdrd)",
settings_tcp_password:"TCP password",
settings_tcp_saving:"Saving...",
settings_tcp_saved_reboot:"TCP setting saved. Reboot required.",
settings_tcp_password_empty:"Password cannot be empty.",
settings_tcp_port:"TCP port",
settings_tcp_port_invalid:"Port must be 1..65535.",
settings_net_audio:"Network Audio (RTP)",
settings_net_audio_note:"Fixed RTP/UDP push destination. Saved here and kept even when RTSP temporarily redirects the same single stream. Not a second parallel stream.",
settings_net_audio_toggle:"Enable fixed RTP/UDP push",
settings_net_audio_host:"Receiver host",
settings_net_audio_port:"RTP port",
settings_net_audio_saving:"Saving...",
settings_net_audio_applied:"Network audio setting applied.",
settings_net_audio_test_tone:"Send test tone",
settings_net_audio_playing:"Playing...",
settings_rtsp:"RTSP (session control)",
settings_rtsp_note:"TCP control only (default :8554). PLAY redirects the same RTP sender to the client; TEARDOWN stops push. Does not rewrite the fixed host/port above. Prefer one mode at a time.",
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
system_title:"TEF6686 System",
system_admin_section:"System, Security and OTA",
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
system_firmware_note:"Current image and OTA slot state.",
system_wifi_note:"Network mode and address currently used by the device.",
system_runtime_note:"Memory and uptime diagnostics for HTTP and audio troubleshooting.",
system_audio_note:"Active input profile and DSP enhancement state.",
system_ota_note:"Upload *_app.bin, then reboot into the upgraded slot. Pending NVS flushes before upload.",
system_security_note:"Change the shared Web Admin password for Settings and System.",
system_maintenance_note:"Restart ESP32 without changing config; pending NVS flushes and audio briefly interrupts.",
system_hardware_note:"Board capabilities and TEF crystal currently in use.",
system_audio_profile:"Input profile",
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
system_free_heap:"Free Heap",
system_minimum_free_heap:"Minimum Free Heap",
system_largest_free_block:"Largest Free Block",
system_internal_free:"Internal RAM Free",
system_psram_free:"PSRAM Free",
system_not_available:"N/A",
system_uptime:"Uptime",
system_wifi_mode:"Mode",
system_wifi_connected:"Connected",
system_wifi_ip:"IP",
system_wifi_ap_ssid:"AP SSID",
system_note:"This page shows system status and handles local firmware upgrades.",
system_password_state:"Password",
system_default_password_active:"default password active",
system_user_password_active:"user password active",
system_new_password:"New password",
system_confirm_password:"Confirm password",
system_change_password:"Change password",
system_password_length:"Password must be 4..63 characters",
system_password_mismatch:"Passwords do not match",
system_password_changed:"Password changed. Log in again.",
system_usb_reset:"USB CDC can reset the Web Admin password.",
system_login:"Log in",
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
system_reboot_confirm:"Reboot now? Pending NVS flushes and active audio streams briefly drop.",
system_reboot_login_hint:"Reboot requires Web Admin login.",
system_rebooting:"Rebooting...",
system_rebooting_msg:"Device is rebooting. Reopen the page after it comes back.",
system_reboot_failed:"Reboot failed: {error}",
audio_title:"Web Audio Stream",
audio_note:"Browser playback receives the shared PCM fanout. Volume is applied locally only and never writes NVS.",
audio_play:"Play",
audio_stop:"Stop",
audio_format:"Format",
audio_fmt_pcm:"PCM lossless (48k)",
audio_fmt_adpcm:"ADPCM low-bitrate (397k)",
audio_volume:"Volume (local)",
audio_status_stopped:"Stopped",
audio_status_connecting:"Connecting...",
audio_status_playing:"Playing",
audio_status_error:"Stream error",
audio_connected:"Connected, buffering...",
audio_no_auth:"Login required for Web audio.",
audio_worklet_fallback:"AudioWorklet unavailable; using ScriptProcessor fallback.",
audio_raw_warning:"RAW IQ/DISC stream: monitoring volume reduced to 25% to protect your ears.",
audio_closed_auth:"Audio rejected: login required.",
audio_closed_capacity:"Audio rejected: 2 stream limit reached.",
audio_closed_generic:"Audio stream closed.",
audio_rate:"Bitrate",
audio_buffer:"Buffer",
audio_drops:"Drops",
audio_raw_badge:"RAW IQ/DISC",
audio_error:"Audio error: {error}",
v3_note:"Session-only DISC/IQ raw modes; normal demod modes restore ordinary tuning.",
v3_disc_profile:"DISC profile",
v3_iq_bw:"IQ bandwidth",
v3_iq_offset:"IQ offset",
v3_decoder_text:"Decoder text",
v3_login_required:"Login required to change modes.",
v3_mode_set:"Mode applied.",
v3_disc_set:"DISC applied.",
v3_iq_set:"IQ applied.",
v3_error:"Mode error: {error}",
system_nvs_health:"NVS Storage Health",
system_nvs_health_note:"Flash entries, wear counters, and pending debounced writes since boot.",
system_nvs_used:"Used / total entries",
system_nvs_free:"Free space",
system_nvs_commits:"Commits this boot",
system_nvs_skipped:"Dedup skipped writes",
system_nvs_dirty:"Pending debounced write",
system_nvs_last_error:"Last error",
system_nvs_ok:"Healthy",
system_nvs_warn:"Low free space",
system_nvs_none:"None",
system_nvs_stats_error:"Stats error: {error}",
system_nvs_stats_label:"Stats error",
system_fanout:"Audio Fanout",
system_fanout_note:"Shared PCM bus consumers and browser stream tasks.",
system_fanout_clients:"Browser streams",
system_fanout_codec:"Codec",
system_fanout_ring:"Ring / written frames",
system_fanout_rejected:"Rejected capacity / auth",
system_fanout_unavailable:"Fanout bus unavailable",
system_fanout_no_clients:"No active audio consumers",
system_fanout_consumer_line:"read {read} · drop {drop} · overrun {overrun} · buf {buf}",
system_fanout_client_line:"slot {slot} {codec} · seq {seq} · sent {frames} fr · err {err}",
status_running:"Running",
status_mono:"Mono",
badge_online:"Online · {mode}",
badge_seeking:"Seeking...",
badge_disc:"DISC · {profile}",
badge_iq:"IQ · {off} Hz",
badge_iq_draft:"IQ · {off} Hz DRAFT",
badge_offline:"Offline · reconnecting",
api_err_iq_am_band_only:"IQ only supports LW/MW/SW bands.",
api_err_unsupported:"This device or firmware does not support that option.",
api_err_busy:"Device is busy (scanning/seeking). Try again shortly.",
api_err_invalid_arg:"Invalid parameter.",
api_err_invalid_port:"Port must be 1..65535.",
api_err_invalid_ota_app_image:"Not a valid OTA app image.",
api_err_rate_limited:"Too many attempts. Try again later.",
api_err_auth_required:"Login required.",
api_err_nvs_flush_failed:"Saving pending settings failed; action cancelled.",
tune_step:"Step",
tune_down:"Lower frequency",
tune_up:"Raise frequency",
tune_hint:"Click frequency to type; wheel or ←/→ adjusts (Shift x5).",
tune_login_required:"Login required to tune.",
tune_raw_blocked:"Exit RAW mode before tuning.",
tune_web_band_only:"Web tuning supports FM/LW/MW/SW only; use USB CDC @TUNE for OIRT/AIR.",
tune_bad_input:"Invalid frequency for {band}.",
tune_error:"Tune failed: {error}",
audio_mute:"Mute",
audio_unmute:"Unmute",
audio_reconnect:"Reconnect",
audio_wave:"Waveform",
drawer_v3:"Demod, Filters & V3 Tuning",
drawer_decoder:"Headless Decoder (CW / RTTY / PSK31)",
drawer_raw:"RAW Baseband (DISC / IQ) & Receiver Guides",
v3_am_filter:"AM filter (14 steps)",
v3_am_auto:"Default / stock",
v3_fm_bw:"FM custom narrow BW",
v3_fm_auto:"Auto / stock",
v3_no_mute:"No-mute tuning",
v3_ssb_agc:"SSB AGC",
v3_agc_slow:"Slow",
v3_agc_fast:"Fast",
v3_sam_side:"SAM sideband",
v3_side_both:"Both",
v3_polar:"OIRT polar stereo",
v3_polar_off:"Off",
v3_polar_stereo:"Stereo",
v3_polar_mono:"Mono",
v3_polar_state:"Active: {active} · Locked: {locked}",
v3_step_hz:"Tuner step preference (step_hz)",
v3_step_auto:"Auto (0)",
v3_decoder_mode:"Decoder mode",
v3_dec_running:"Running",
v3_dec_stopped:"Stopped",
v3_pitch:"CW pitch (Hz)",
v3_rtty_mode:"RTTY mode",
v3_reverse:"Reverse",
v3_copy:"Copy",
v3_clear:"Clear view",
v3_autoscroll:"Auto-scroll",
v3_copied:"Copied.",
v3_copy_failed:"Copy failed.",
v3_dec_hint:"Mode switches no longer force the decoder; control it independently here.",
v3_disc_enter:"Enter DISC",
v3_iq_enter:"Enter IQ",
v3_exit_raw:"Exit RAW · Restore normal",
v3_draft_tag:"DRAFT / unverified on silicon",
v3_saved:"Applied.",
v3_raw_exit_ok:"RAW exited; normal listening restored.",
v3_disc_analog_note:"External ADC: AC-coupling may attenuate low 4FSK; TEF digital I2S preferred for digital modes.",
v3_iq_band_hint:"IQ only supports LW/MW/SW. Switch band above first.",
v3_iq_v102_hint:"V102 supports only 12 kHz low-IF; stereo and zero-IF disabled.",
v3_iq_analog_hint:"External ADC profile: zero-IF disabled.",
v3_raw_note:"DISC/IQ are session-only and never written to NVS; reboot or Exit RAW restores normal listening.",
v3_disc_hint:"nfm12/nfm17: 6.25-12.5k DMR/P25/NXDN; fm28: 25k NFM/9600 APRS/AIS; fm32..48 wider.",
iq_off_12:"12 kHz low-IF (recommended)",
iq_off_8:"8 kHz stereo I/Q [DRAFT · unverified on silicon]",
iq_off_6:"6 kHz stereo I/Q [DRAFT · unverified on silicon]",
iq_off_0:"0 Hz zero-IF [DRAFT · unverified on silicon]",
guide_disc_title:"DISC receiver quick reference",
guide_disc_onair:"OnAir (on-air.dev): Sound card TEF668X Audio, map Real (mono), IF Centre = 0 Hz. DMR voice needs your own mbelib.",
guide_disc_tools:"DSD-FME/DSD+: TEF668X Audio 48k/16-bit/stereo, DMR/P25/NXDN, host AGC off, invert if needed. Direwolf: AUDIO 48000 1, MODEM 9600/1200 (9600 bps -> fm28). Multimon-NG: arecord -f S16_LE -r 48000 -c 1 | multimon-ng -t raw -. Dream/SDR++/HDSDR: see IQ guide.",
guide_iq_low_title:"IQ lowif12 quick reference (verified baseline)",
guide_iq_low_onair:"OnAir (on-air.dev): Sound card TEF668X Audio, map Real (mono), IF Centre = 12000 Hz (or click Find centre).",
guide_iq_low_tools:"TEF668X Audio 48k/16-bit/stereo, L=R real 12 kHz IF. Dream (DRM30): IF/real, LO 12 kHz. SDR++/HDSDR: real IF (not complex I/Q) to avoid images. DSD-FME/Direwolf/Multimon-NG: see DISC guide.",
guide_iq_draft_title:"V205 IQ stereo_offset / zero_if quick reference (DRAFT)",
guide_iq_draft_warn:"V205 DRAFT: Q-channel phase prelude unverified on silicon; use 12 kHz low-IF for stable baseline.",
guide_iq_draft_onair:"OnAir (on-air.dev): Sound card TEF668X Audio, I/Q Stereo (L=I, R=Q), IF Centre = 8000 Hz (stereo_offset) / 0 Hz (zero_if).",
guide_iq_draft_tools:"Dream/SDR++/HDSDR: complex I/Q (L=I, R=Q), LO = 0/6/8 kHz, software AGC/DC removal off (never DC notch at zero-IF), Swap I/Q if mirrored.",
raw_banner:"RAW mode active: {detail} · post-processing bypassed · browser monitoring limited to 25%.",
settings_advanced_tuner:"Advanced tuner parameters",
settings_fm_bw_hint:"0 = auto; manual 56..311 kHz.",
settings_am_bw_hint:"Typical 3/4/6/8 kHz; 14 custom filters are in the home drawer.",
settings_agc_0:"0 · Max sensitivity",
settings_agc_1:"1 · Standard",
settings_agc_2:"2 · Medium attenuation",
settings_agc_3:"3 · Strong attenuation",
settings_squelch_hint:"-1 or 0 = squelch off.",
settings_wifi_power_off_warn:"Radio off immediately stops the Web UI; recover via USB CDC WE,1 or re-provisioning. Continue?",
settings_net_audio_diag:"RTP diagnostics",
settings_net_audio_diag_line:"Packets {packets} · errors {errors} · ring drops {drops} · peer {peer} · last error {err}",
settings_refresh_diag:"Refresh diagnostics",
settings_ble_tcp_section:"Control Ports (BLE / TCP)",
settings_ble_tcp_note:"BLE and TCP (xdrd) settings take effect only after reboot.",
settings_rtp_section:"Network Audio Streaming & Control Ports",
settings_goto_reboot:"Go to System to reboot →",
settings_default_pw_warn:"Default Web Admin password is active. Change it in System > Security.",
settings_go_change_pw:"Change password →",
settings_tcp_password_placeholder:"xdrd-style SHA1 challenge",
settings_tcp_password_set_placeholder:"(password set — enter new to change)",
settings_net_audio_host_placeholder:"e.g. 192.168.1.10",
system_default_pw_banner:"Default Web Admin password is active. Change it below in Security.",
system_go_security:"Go to Security →",
system_nvs_hint:"Dedup and 2-3 s debounce reduce Flash wear; pending writes flush in a few seconds or before reboot/OTA.",
system_fanout_total:"Total clients served",
system_wifi_rssi:"RSSI",
system_wifi_channel:"Primary channel",
system_wifi_disconnects:"Disconnects",
system_audio_sample_rate:"Sample rate",
system_audio_i2s_role:"I2S role",
system_audio_enhancer_preset:"DSP preset",
system_audio_digital_gain:"Digital gain",
system_diag_title:"Low-level diagnostics (I2S / HTTP)",
system_diag_http_clients:"HTTP active clients",
system_diag_audio_running:"Audio task running",
system_diag_loop:"Audio loop avg / max (us)",
system_diag_i2s_timeout:"I2S read timeouts",
system_diag_i2s_error:"I2S read errors",
system_diag_ota_recv_fail:"OTA recv failures",
system_diag_http_asset:"HTTP asset avg / max (us)",
system_actions_title:"Security, OTA & Reboot Actions",
system_ota_warning:"Never upload *_flash.bin; pending NVS flushes automatically; keep power on during flashing.",
system_ota_file_selected:"Selected: {name} · {size}",
system_ota_file_none:"No file selected.",
system_copy_diag:"Copy diagnostic summary",
system_copy_diag_ok:"Copied diagnostic summary.",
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
auth_prompt:"登录后可管理设置和系统操作。",
auth_cancel:"取消",
auth_password_required:"请输入密码。",
auth_password_short:"密码",
status_title:"TEF6686 状态",
status_connected:"已连接",
status_disconnected:"未连接",
status_stereo:"立体声",
status_seeking:"搜索中",
status_level:"电平",
status_snr:"信噪比",
status_usn:"USN",
status_wam:"WAM",
status_offset:"频偏",
status_firmware:"固件",
status_uptime:"运行时长",
yes:"是",
no:"否",
enabled:"已启用",
disabled:"未启用",
settings_title:"TEF6686 设置",
settings_admin:"Web Admin",
settings_admin_active:"Web Admin 已登录",
settings_login:"登录",
settings_logged_in:"已登录",
settings_logged_in_default:"已使用默认密码登录",
settings_logout:"退出登录",
settings_login_again:"请重新登录。",
settings_audio_input:"音频输入",
settings_reboot_required:"需要重启",
settings_input_profile:"输入 profile",
settings_default:"默认",
settings_tef_digital_i2s:"TEF 数字 I2S",
settings_external_adc:"外部 ADC",
settings_save_profile:"保存 profile",
settings_profile_saved:"Profile 已保存，重启后生效。",
settings_tef_module:"TEF 模块",
settings_tef_xtal:"晶振",
settings_save_tef_config:"保存 TEF 配置",
settings_tef_config_saved:"TEF 配置已保存，重启后生效。",
settings_tef_config_saved_active:"TEF 配置已保存，当前启动已在使用这个晶振。",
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
settings_wifi:"Wi-Fi",
settings_current:"当前状态",
settings_wifi_power_state:"Wi-Fi 电源",
settings_wifi_power_off:"关闭射频",
settings_wifi_power_normal:"正常",
settings_wifi_power_sleep:"Modem sleep",
settings_apply_wifi_power:"应用电源状态",
settings_wifi_connected:"已连接",
settings_wifi_not_connected:"未连接",
settings_ssid:"SSID",
settings_wifi_password:"密码",
settings_save_wifi:"保存 Wi-Fi",
settings_clear_wifi:"清除 Wi-Fi",
settings_wifi_ssid_required:"需要填写 Wi-Fi SSID",
settings_validating_wifi:"正在验证 Wi-Fi...",
settings_wifi_saved:"Wi-Fi 已保存。",
settings_wifi_saved_reopen:"Wi-Fi 已保存。如页面断开，请重新打开 {ip}。",
settings_wifi_cleared:"Wi-Fi STA 配置已清除。",
settings_network_access:"网络访问",
settings_network_note:"Wi-Fi 决定这个 Web UI 的访问地址。保存前确认之后能重新打开新地址。",
settings_tuner:"调谐器",
settings_tuner_runtime:"调谐器与实时音频处理",
settings_tuner_note:"实时生效 · 无需重启：音频、DSP 增强与调谐参数。",
settings_device:"设备",
settings_device_runtime:"设备与 USB 音频",
settings_device_note:"应用层设备选择，仅在本子块内保存。",
settings_uac_digital_gain:"UAC 数字增益 dB",
settings_hardware_profile:"硬件 profile",
settings_hardware_note:"启动期硬件选择会保存到 NVS，重启后才生效。",
settings_runtime_runtime:"运行时",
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
settings_save_tuner:"保存调谐器设置",
settings_tuner_saved:"调谐器设置已保存。",
settings_ble_toggle:"启用蓝牙控制端口",
settings_ble_saving:"保存中...",
settings_ble_saved_reboot:"蓝牙设置已保存,需重启生效。",
settings_tcp_toggle:"启用 TCP 控制端口 (xdrd)",
settings_tcp_password:"TCP 密码",
settings_tcp_saving:"保存中...",
settings_tcp_saved_reboot:"TCP 设置已保存,需重启生效。",
settings_tcp_password_empty:"密码不能为空。",
settings_tcp_port:"TCP 端口",
settings_tcp_port_invalid:"端口须为 1..65535。",
settings_net_audio:"网络音频 (RTP)",
settings_net_audio_note:"固定 RTP/UDP 推送目的地。保存在此；RTSP 会话只会临时改用同一条流的目的地，不会改写这里，也不会变成两路并行推流。",
settings_net_audio_toggle:"启用固定 RTP/UDP 推送",
settings_net_audio_host:"接收端地址",
settings_net_audio_port:"RTP 端口",
settings_net_audio_saving:"保存中...",
settings_net_audio_applied:"网络音频设置已应用。",
settings_net_audio_test_tone:"发送测试音",
settings_net_audio_playing:"播放中...",
settings_rtsp:"RTSP（会话控制）",
settings_rtsp_note:"仅 TCP 控制（默认 :8554）。PLAY 把同一条 RTP 改推到客户端；TEARDOWN 停推。不会改写上方固定地址。建议同一时间只用一种模式。",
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
settings_required:"需要填写 {label}",
settings_must_number:"{label} 必须是数字",
settings_gain_range:"增益必须在 0..10 dB 之间。",
system_title:"TEF6686 系统",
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
system_firmware_note:"当前镜像和 OTA 槽状态。",
system_wifi_note:"设备当前使用的网络模式和地址。",
system_runtime_note:"用于 HTTP 和音频诊断的内存与运行时长。",
system_audio_note:"当前输入 profile 和 DSP 增强状态。",
system_ota_note:"上传 *_app.bin，再重启进入升级槽；上传前自动落盘待写入 NVS。",
system_security_note:"修改设置和系统共用的 Web Admin 密码。",
system_maintenance_note:"重启 ESP32，不改持久化配置；自动落盘挂起 NVS 并短暂中断音频。",
system_hardware_note:"板级能力和当前使用的 TEF 晶振。",
system_audio_profile:"输入 profile",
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
system_note:"此页面用于查看系统状态并执行本地固件升级。",
system_password_state:"密码状态",
system_default_password_active:"正在使用默认密码",
system_user_password_active:"正在使用用户密码",
system_new_password:"新密码",
system_confirm_password:"确认密码",
system_change_password:"修改密码",
system_password_length:"密码长度必须为 4 到 63 个字符",
system_password_mismatch:"两次输入的密码不一致",
system_password_changed:"密码已修改，请重新登录。",
system_usb_reset:"可通过 USB CDC 将 Web Admin 密码重置为默认值。",
system_login:"登录",
system_changing:"修改中...",
system_login_again:"请重新登录。",
system_ota_current:"当前固件",
system_ota_target:"目标槽",
system_ota_file:"OTA app 镜像",
system_ota_choose:"请选择为本设备构建的 *_app.bin，切勿上传 *_flash.bin。",
system_ota_upload:"上传并安装",
system_ota_progress:"进度",
system_ota_login_hint:"OTA 升级需要在本浏览器会话中先登录 Web Admin。",
system_ota_no_file:"请先选择 firmware .bin。",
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
system_reboot_confirm:"现在重启？将自动落盘挂起 NVS，并短暂中断音频流。",
system_reboot_login_hint:"重启需要先登录 Web Admin。",
system_rebooting:"重启中...",
system_rebooting_msg:"设备正在重启，恢复后请重新打开页面。",
system_reboot_failed:"重启失败：{error}",
audio_title:"Web 实时音频",
audio_note:"浏览器播放从共享 PCM 扇出总线取流；音量仅在本地调整，绝不写入 NVS。",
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
audio_no_auth:"Web 音频需要先登录。",
audio_worklet_fallback:"浏览器不支持 AudioWorklet，已回退 ScriptProcessor。",
audio_raw_warning:"RAW IQ/DISC 流：监听音量已自动降到 25% 保护耳朵。",
audio_closed_auth:"音频被拒绝：需要登录。",
audio_closed_capacity:"音频被拒绝：已达到 2 路并发上限。",
audio_closed_generic:"音频流已关闭。",
audio_rate:"码率",
audio_buffer:"缓冲",
audio_drops:"丢帧",
audio_raw_badge:"RAW IQ/DISC",
audio_error:"音频错误：{error}",
v3_note:"DISC/IQ 为会话级 raw 模式；切回普通解调会自动恢复原调谐设置。",
v3_disc_profile:"DISC 档位",
v3_iq_bw:"IQ 带宽",
v3_iq_offset:"IQ 偏置",
v3_decoder_text:"解码文本",
v3_login_required:"切换模式需要先登录。",
v3_mode_set:"模式已切换。",
v3_disc_set:"DISC 已应用。",
v3_iq_set:"IQ 已应用。",
v3_error:"模式切换失败：{error}",
system_nvs_health:"NVS 存储健康",
system_nvs_health_note:"启动以来的闪存条目、磨损计数与防抖待写入状态。",
system_nvs_used:"已用 / 总条目",
system_nvs_free:"空闲率",
system_nvs_commits:"本次开机实际写入",
system_nvs_skipped:"去重省下写入",
system_nvs_dirty:"防抖待写入",
system_nvs_last_error:"最近错误",
system_nvs_ok:"健康",
system_nvs_warn:"空闲不足",
system_nvs_none:"无",
system_nvs_stats_error:"统计错误：{error}",
system_nvs_stats_label:"统计错误",
system_fanout:"音频多扇出",
system_fanout_note:"共享 PCM 总线消费者与浏览器音频任务。",
system_fanout_clients:"浏览器音频路数",
system_fanout_codec:"编码",
system_fanout_ring:"环形缓冲 / 已写帧",
system_fanout_rejected:"限流拒绝 / 鉴权拒绝",
system_fanout_unavailable:"扇出总线未就绪",
system_fanout_no_clients:"当前无活跃音频消费者",
system_fanout_consumer_line:"读 {read} · 丢 {drop} · 溢出 {overrun} · 缓冲 {buf}",
system_fanout_client_line:"槽 {slot} {codec} · 序号 {seq} · 已发 {frames} 帧 · 错误 {err}",
status_running:"运行中",
status_mono:"单声道",
badge_online:"在线 · {mode}",
badge_seeking:"搜台中...",
badge_disc:"DISC · {profile}",
badge_iq:"IQ · {off} Hz",
badge_iq_draft:"IQ · {off} Hz DRAFT",
badge_offline:"已断开 · 重连中",
api_err_iq_am_band_only:"IQ 仅支持 LW/MW/SW 波段。",
api_err_unsupported:"当前设备或固件不支持该选项。",
api_err_busy:"设备正忙（扫台/搜索中），请稍后再试。",
api_err_invalid_arg:"参数不合法。",
api_err_invalid_port:"端口须为 1..65535。",
api_err_invalid_ota_app_image:"不是有效的 OTA app 镜像。",
api_err_rate_limited:"尝试过多，请稍后再试。",
api_err_auth_required:"需要登录。",
api_err_nvs_flush_failed:"挂起配置落盘失败，已取消操作。",
tune_step:"步进",
tune_down:"降低频率",
tune_up:"升高频率",
tune_hint:"点击频率可直输；滚轮或 ←/→ 微调（Shift ×5）。",
tune_login_required:"调台需要先登录。",
tune_raw_blocked:"RAW 模式下请先退出 RAW 再调频。",
tune_web_band_only:"Web 调频仅支持 FM/LW/MW/SW；OIRT/AIR 请用 USB CDC @TUNE。",
tune_bad_input:"{band} 波段频率无效。",
tune_error:"调频失败：{error}",
audio_mute:"静音",
audio_unmute:"取消静音",
audio_reconnect:"重新连接",
audio_wave:"实时波形",
drawer_v3:"解调、滤波与 V3 精调",
drawer_decoder:"无头电文解码器（CW / RTTY / PSK31）",
drawer_raw:"RAW 基带直出（DISC / IQ）与接收软件速查",
v3_am_filter:"AM 自定义滤波（14 档）",
v3_am_auto:"默认 / 标准",
v3_fm_bw:"FM 自定义窄带滤波",
v3_fm_auto:"自动 / 常规",
v3_no_mute:"无静音调谐",
v3_ssb_agc:"SSB AGC",
v3_agc_slow:"慢",
v3_agc_fast:"快",
v3_sam_side:"SAM 边带",
v3_side_both:"双边",
v3_polar:"OIRT 极化立体声",
v3_polar_off:"关闭",
v3_polar_stereo:"立体声",
v3_polar_mono:"单声道",
v3_polar_state:"极化：{active} · 锁定：{locked}",
v3_step_hz:"细步进偏好（step_hz）",
v3_step_auto:"自动 (0)",
v3_decoder_mode:"解码器模式",
v3_dec_running:"运行中",
v3_dec_stopped:"已停止",
v3_pitch:"CW 音调（Hz）",
v3_rtty_mode:"RTTY 制式",
v3_reverse:"反相",
v3_copy:"复制",
v3_clear:"清空视图",
v3_autoscroll:"自动滚屏",
v3_copied:"已复制。",
v3_copy_failed:"复制失败。",
v3_dec_hint:"切换解调模式不再强制改动解码器，这里可独立启停与调参。",
v3_disc_enter:"进入 DISC",
v3_iq_enter:"进入 IQ",
v3_exit_raw:"退出 RAW 恢复普通听台",
v3_draft_tag:"DRAFT / 未硅片验证",
v3_saved:"已应用。",
v3_raw_exit_ok:"已退出 RAW，恢复普通听台。",
v3_disc_analog_note:"外部 ADC 模拟口：隔直电容会衰减低频 4FSK，数字解调优先 TEF 数字 I2S。",
v3_iq_band_hint:"IQ 仅支持 LW/MW/SW，请先在上方切换波段。",
v3_iq_v102_hint:"V102 仅支持 12 kHz low-IF，已禁用立体声与零中频。",
v3_iq_analog_hint:"外部 ADC 模拟口已禁用零中频（zero-IF）。",
v3_raw_note:"DISC/IQ 仅会话级有效，绝不写入 NVS；重启或退出 RAW 即恢复普通听台。",
v3_disc_hint:"nfm12/nfm17：6.25–12.5k DMR/P25/NXDN；fm28：25k NFM/9600 APRS/AIS；fm32..48 更宽。",
iq_off_12:"12 kHz 低中频（推荐基线）",
iq_off_8:"8 kHz 立体声 I/Q [V205 DRAFT · 未硅片验证]",
iq_off_6:"6 kHz 立体声 I/Q [V205 DRAFT · 未硅片验证]",
iq_off_0:"0 Hz 零中频 I/Q [V205 DRAFT · 未硅片验证]",
guide_disc_title:"DISC 接收软件速查",
guide_disc_onair:"OnAir (on-air.dev)：Sound card 选 TEF668X Audio，映射 Real (mono)，IF Centre = 0 Hz（DMR 语音需额外自备 mbelib）。",
guide_disc_tools:"DSD-FME/DSD+：TEF668X Audio 48k/16-bit/stereo，DMR/P25/NXDN，关闭主机 AGC，极性反则 Invert。Direwolf：AUDIO 48000 1，MODEM 9600/1200（9600 bps 用 fm28）。Multimon-NG：arecord -f S16_LE -r 48000 -c 1 | multimon-ng -t raw -。Dream/SDR++/HDSDR：见 IQ 速查。",
guide_iq_low_title:"IQ lowif12 接收软件速查（推荐基线）",
guide_iq_low_onair:"OnAir (on-air.dev)：Sound card 选 TEF668X Audio，映射 Real (mono)，IF Centre = 12000 Hz（或点 Find centre）。",
guide_iq_low_tools:"TEF668X Audio 48k/16-bit/stereo，L=R 实数 12 kHz IF。Dream (DRM30)：IF/real，LO 12 kHz。SDR++/HDSDR：实数 IF（非复数 I/Q）避免镜像。DSD-FME/Direwolf/Multimon-NG：见 DISC 速查。",
guide_iq_draft_title:"V205 IQ stereo_offset / zero_if 接收软件速查（DRAFT）",
guide_iq_draft_warn:"V205 DRAFT：Q 路相位 prelude 未硅片验证；稳定基线选 12 kHz low-IF。",
guide_iq_draft_onair:"OnAir (on-air.dev)：Sound card 选 TEF668X Audio，选 I/Q Stereo（L=I, R=Q），IF Centre = 8000 / 0 Hz。",
guide_iq_draft_tools:"Dream/SDR++/HDSDR：Complex I/Q（L=I, R=Q），LO = 0/6/8 kHz，关闭软件 AGC/DC removal（zero-IF 不开 DC notch），镜像勾 Swap I/Q。",
raw_banner:"当前处于 RAW 模式：{detail} · 后处理已旁路 · 浏览器监听已限幅 25%。",
settings_advanced_tuner:"进阶调谐参数",
settings_fm_bw_hint:"0 = 自动；手动范围 56..311 kHz。",
settings_am_bw_hint:"常规 3/4/6/8 kHz；14 档扩展滤波请在首页抽屉调整。",
settings_agc_0:"0 · 最高灵敏度",
settings_agc_1:"1 · 标准",
settings_agc_2:"2 · 中衰减",
settings_agc_3:"3 · 强台衰减",
settings_squelch_hint:"-1 或 0 = 关闭静噪。",
settings_wifi_power_off_warn:"关闭射频会立即停止 Web 控制台，需 USB CDC WE,1 或重新配网恢复，继续？",
settings_net_audio_diag:"RTP 诊断",
settings_net_audio_diag_line:"发包 {packets} · 错误 {errors} · 丢包 {drops} · 对端 {peer} · 最后错误 {err}",
settings_refresh_diag:"刷新诊断",
settings_ble_tcp_section:"控制端口（BLE / TCP）",
settings_ble_tcp_note:"BLE 与 TCP (xdrd) 设置在重启后生效。",
settings_rtp_section:"网络音频推流与外部控制端口",
settings_goto_reboot:"前往系统页重启 →",
settings_default_pw_warn:"当前正在使用默认 Web 管理密码，建议尽快在系统页「安全设置」中修改。",
settings_go_change_pw:"去修改密码 →",
settings_tcp_password_placeholder:"xdrd 风格 SHA1 challenge",
settings_tcp_password_set_placeholder:"（已设置密码 — 输入新密码以更改）",
settings_net_audio_host_placeholder:"例如 192.168.1.10",
system_default_pw_banner:"当前正在使用默认 Web 管理密码，建议尽快在下方「安全设置」中修改。",
system_go_security:"去修改密码 →",
system_nvs_hint:"去重与 2–3 秒防抖减少 Flash 擦写；待写入项几秒内或重启/OTA 前自动落盘。",
system_fanout_total:"累计服务人次",
system_wifi_rssi:"信号强度 (RSSI)",
system_wifi_channel:"主信道",
system_wifi_disconnects:"断线次数",
system_audio_sample_rate:"采样率",
system_audio_i2s_role:"I2S 主从",
system_audio_enhancer_preset:"DSP 预设",
system_audio_digital_gain:"数字增益",
system_diag_title:"底层性能诊断（I2S / HTTP）",
system_diag_http_clients:"HTTP 活跃连接",
system_diag_audio_running:"音频任务运行",
system_diag_loop:"音频循环平均 / 最大耗时 (us)",
system_diag_i2s_timeout:"I2S 读超时",
system_diag_i2s_error:"I2S 读错误",
system_diag_ota_recv_fail:"OTA 接收失败",
system_diag_http_asset:"HTTP 静态资源平均 / 最大耗时 (us)",
system_actions_title:"安全、OTA 与重启操作区",
system_ota_warning:"切勿上传 *_flash.bin；升级前自动落盘 NVS，写入期间勿断电或刷新。",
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
const raw=code===undefined||code===null?'':String(code);
if(!raw)return'unknown';
const key='api_err_'+raw;
const msg=I18N.t(key);
return msg===key?raw:msg;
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
let onLoginCallback=null,onLogoutCallback=null;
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
modalCancelBtn.addEventListener('click',hideLogin);
modalPassword.addEventListener('keydown',e=>{
if(e.key==='Enter')login();
if(e.key==='Escape')hideLogin();
});
modal.addEventListener('click',e=>{if(e.target===modal)hideLogin()});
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

function hideLogin(){
if(busy)return;
if(modal)modal.classList.add('hidden');
if(modalMsg){
modalMsg.textContent='';
modalMsg.className='msg';
}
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
handleAuthError,
clearSession,
logout,
showLogin,
_refresh:applyState
};
})();
