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
auth_requires_login:"Login required",
status_title:"TEF6686 Status",
status_connected:"Connected",
status_disconnected:"Disconnected",
status_tuned:"Tuned",
status_stereo:"Stereo",
status_seeking:"Seeking",
status_bandwidth:"Bandwidth",
status_level:"Level",
status_snr:"SNR",
status_usn:"USN",
status_wam:"WAM",
status_offset:"Offset",
status_firmware:"Firmware",
status_commit:"Commit",
status_build:"Build",
status_uptime:"Uptime",
status_mem_disabled:"disabled",
status_footer:"Settings are available from the dedicated Web Admin page.",
status_device_info:"Device",
yes:"Yes",
no:"No",
enabled:"Enabled",
disabled:"Disabled",
settings_title:"TEF6686 Settings",
settings_admin:"Web Admin",
settings_admin_active:"Web Admin active",
settings_password:"Password",
settings_login:"Log in",
settings_logging_in:"Logging in...",
settings_logged_in:"Logged in",
settings_logged_in_default:"Logged in with default password",
settings_logout:"Log out",
settings_logged_out:"Logged out.",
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
settings_tuner_runtime:"Tuner Runtime",
settings_tuner_note:"These settings change tuner behavior without rebooting the device.",
settings_device:"Device",
settings_device_runtime:"Device Runtime",
settings_device_note:"Application-level device choices that are not TEF chip parameters.",
settings_usb_audio:"USB Audio",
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
settings_net_audio_stop_tone:"Stop test tone",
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
system_ota_note:"Upload an app image, then reboot into the upgraded slot.",
system_security_note:"Change the shared Web Admin password for Settings and System.",
system_maintenance_note:"Restart the ESP32 without changing persistent configuration.",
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
system_back_home:"Back to Tuner",
system_settings:"Settings",
system_admin_password:"Web Admin password",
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
system_logging_in:"Logging in...",
system_changing:"Changing...",
system_login_again:"Log in again.",
system_ota_current:"Current firmware",
system_ota_target:"Target slot",
system_ota_file:"OTA app image",
system_ota_choose:"Choose *_app.bin or a raw app image built for this device. Do not upload *_flash.bin.",
system_ota_upload:"Upload and install",
system_ota_progress:"Progress",
system_ota_result:"Result",
system_ota_login_hint:"OTA upgrade requires Web Admin login in this browser session.",
system_ota_no_file:"Choose a firmware .bin first.",
system_ota_flash_file:"Do not upload *_flash.bin here. Choose *_app.bin for OTA.",
system_ota_uploading:"Uploading...",
system_ota_written:"Upgrade written to {partition}. Reboot to start it.",
system_ota_failed:"OTA failed: {error}",
system_ota_idle:"No upgrade in progress.",
system_ota_reboot:"Reboot to upgraded slot",
system_ota_reboot_confirm:"Reboot device and start the upgraded firmware?",
system_ota_rebooting:"Device is rebooting. Reopen the page after it comes back.",
system_restart:"Restart",
system_soft_reboot:"Soft reboot",
system_reboot_device:"Reboot device",
system_reboot_confirm:"Reboot device now?",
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
v3_title:"V3 Modes & Decoder",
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
system_fanout:"Audio Fanout",
system_fanout_note:"Shared PCM bus consumers and browser stream tasks.",
system_fanout_clients:"Browser streams",
system_fanout_codec:"Codec",
system_fanout_ring:"Ring / written frames",
system_fanout_rejected:"Rejected capacity / auth",
system_fanout_unavailable:"Fanout bus unavailable",
system_fanout_no_clients:"No active audio consumers",
system_fanout_consumer_line:"read {read} · drop {drop} · overrun {overrun} · buf {buf}",
system_fanout_client_line:"slot {slot} {codec} · seq {seq} · sent {frames} fr · err {err}"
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
auth_requires_login:"需要登录",
status_title:"TEF6686 状态",
status_connected:"已连接",
status_disconnected:"未连接",
status_tuned:"已调谐",
status_stereo:"立体声",
status_seeking:"搜索中",
status_bandwidth:"带宽",
status_level:"电平",
status_snr:"信噪比",
status_usn:"USN",
status_wam:"WAM",
status_offset:"频偏",
status_firmware:"固件",
status_commit:"提交",
status_build:"构建",
status_uptime:"运行时长",
status_mem_disabled:"未启用",
status_footer:"设置项在独立的 Web Admin 页面中管理。",
status_device_info:"设备",
yes:"是",
no:"否",
enabled:"已启用",
disabled:"未启用",
settings_title:"TEF6686 设置",
settings_admin:"Web Admin",
settings_admin_active:"Web Admin 已登录",
settings_password:"密码",
settings_login:"登录",
settings_logging_in:"登录中...",
settings_logged_in:"已登录",
settings_logged_in_default:"已使用默认密码登录",
settings_logout:"退出登录",
settings_logged_out:"已退出登录。",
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
settings_tuner_runtime:"调谐器运行时",
settings_tuner_note:"这些设置会立即改变调谐器行为，不需要重启设备。",
settings_device:"设备",
settings_device_runtime:"设备运行时",
settings_device_note:"应用层设备选择，不属于 TEF 芯片参数。",
settings_usb_audio:"USB 音频",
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
settings_net_audio_stop_tone:"停止测试音",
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
system_ota_note:"上传 app 镜像，然后重启到升级槽。",
system_security_note:"修改设置和系统共用的 Web Admin 密码。",
system_maintenance_note:"重启 ESP32，不修改持久化配置。",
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
system_back_home:"返回调谐器",
system_settings:"设置",
system_admin_password:"Web Admin 密码",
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
system_logging_in:"登录中...",
system_changing:"修改中...",
system_login_again:"请重新登录。",
system_ota_current:"当前固件",
system_ota_target:"目标槽",
system_ota_file:"OTA app 镜像",
system_ota_choose:"请选择为本设备构建的 *_app.bin 或原始 app 镜像，不要上传 *_flash.bin。",
system_ota_upload:"上传并安装",
system_ota_progress:"进度",
system_ota_result:"结果",
system_ota_login_hint:"OTA 升级需要在本浏览器会话中先登录 Web Admin。",
system_ota_no_file:"请先选择 firmware .bin。",
system_ota_flash_file:"这里不能上传 *_flash.bin，请选择用于 OTA 的 *_app.bin。",
system_ota_uploading:"上传中...",
system_ota_written:"升级已写入 {partition}，重启后启用。",
system_ota_failed:"OTA 失败：{error}",
system_ota_idle:"当前没有升级任务。",
system_ota_reboot:"重启到升级固件",
system_ota_reboot_confirm:"重启设备并启动升级后的固件？",
system_ota_rebooting:"设备正在重启，恢复后请重新打开页面。",
system_restart:"重启",
system_soft_reboot:"软重启",
system_reboot_device:"重启设备",
system_reboot_confirm:"现在重启设备？",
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
v3_title:"V3 全模式与解码",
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
system_fanout:"音频多扇出",
system_fanout_note:"共享 PCM 总线消费者与浏览器音频任务。",
system_fanout_clients:"浏览器音频路数",
system_fanout_codec:"编码",
system_fanout_ring:"环形缓冲 / 已写帧",
system_fanout_rejected:"限流拒绝 / 鉴权拒绝",
system_fanout_unavailable:"扇出总线未就绪",
system_fanout_no_clients:"当前无活跃音频消费者",
system_fanout_consumer_line:"读 {read} · 丢 {drop} · 溢出 {overrun} · 缓冲 {buf}",
system_fanout_client_line:"槽 {slot} {codec} · 序号 {seq} · 已发 {frames} 帧 · 错误 {err}"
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
let logoutBtn=null,stateText=null;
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
node.classList.toggle('hidden',!logged);
});
if(stateText){
stateText.textContent=logged?tr('auth_logged_in'):'';
stateText.className='auth-state'+(logged?' logged-in':'');
}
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
