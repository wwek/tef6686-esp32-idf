# RTP/UDP 网络音频设计

## 目标

在不影响现有 `USB UAC2` 音频输出的前提下，增加一条可选的局域网音频旁路：

```text
I2S RX
  ├─ USB ring -> USB UAC2 -> Host PC
  └─ Network ring -> RTP/UDP -> LAN receiver
```

核心目标：

- `USB UAC2` 继续作为主音频路径。
- 网络音频默认关闭，只在用户明确开启后发送。
- 网络发送不能阻塞 `audio_task`，不能影响 USB 音频稳定性。
- 第一版只支持一个固定接收端，避免多客户端、发现服务和浏览器播放带来的复杂度。
- 接收端优先兼容 `ffplay`、`VLC`、`GStreamer` 这类标准工具。

非目标：

- 不用 `MQTT` 承载连续音频流。
- 第一版不在 ESP32-S3 上做 `Opus`、`AAC`、`MP2` 或其它压缩编码。
- 第一版不在 ESP32-S3 上实现 `SAT>IP`、`MPEG-TS` mux、PCR/PTS 打包。
- 第一版不直接做浏览器 `WebRTC` 或 `AudioWorklet` 播放。

已实现的会话控制：

- 极简 `RTSP` 服务端（`OPTIONS` / `DESCRIBE` / `SETUP` / `PLAY` / `TEARDOWN`），用于按需把现有 `RTP L16` 推到客户端报出的 `client_port`。
- RTSP 不调台、不做压缩、不封装 MPEG-TS；调台仍走 XDR。

## 主机侧下游

ESP32-S3 只负责把 PCM 通过 `RTP/UDP` 推给一个局域网接收端。压缩编码（`MP2` / `AAC`）、`MPEG-TS` 复用、`SAT>IP` 的 `RTSP` 信令和 `RTP PT=33` 打包，全部由主机侧网关完成。

这条边界已经验证过：

- ESP32-S3 没有 `AAC` / `MP2` 硬件编码器，`esp_audio_codec` 和 `libtwolame` 都是纯软件编码，在现有 160 MHz、Wi-Fi + BLE + TLS + DSP enhancer 同时运行的预算下风险过高。
- `tvheadend` 不解析 `MPEG-TS` 里的 `LPCM`（`stream_type=0x83` 无对应 `SCT_`），ESP32 侧无法用 PCM 直接接 SAT>IP；唯一能在 ESP32 上跑通的是软件 MP2 编码，但需要先做 POC 验证 CPU 余量。
- 把编码、`MPEG-TS`、`SAT>IP` 全部卸载到主机后，ESP32 侧契约只剩 `RTP L16/48000/2`，固件不再承担媒体格式转换。

主机侧 SAT>IP 网关的目标平台是 `Linux` / `macOS`，暂不支持 Windows。具体实现属于 `host/` 下独立子项目，设计文档在该子项目立项时再写。

## 协议选择

音频流使用 `RTP/UDP` 推送；会话可用固定配置推送，或用极简 RTSP 按需启动：

```text
控制面: USB CDC / Web API / 极简 RTSP (会话)
音频面: ESP32-S3 -> RTP/UDP L16 -> receiver_ip:receiver_port
```

两种启动方式：

| 模式 | 触发 | 目的地 |
|------|------|--------|
| NVS 固定推送 | `net_audio_enabled` + host/port | 配置里的固定接收端 |
| RTSP on-demand | 客户端 `SETUP`/`PLAY` | Transport `client_port=` 指向的客户端 |

媒体面始终是推送，不是拉包。RTSP 只负责告诉固件「推到哪里」以及何时开始/停止。

`RTP/UDP` 比 `MQTT` 更适合连续实时音频：

- 没有消息队列和确认机制带来的背压。
- 丢包时只影响网络音频瞬时质量，不拖慢采集和 USB UAC。
- macOS、Windows、Linux 上都有成熟接收工具。
- 后续可以由局域网网关转成 `WebRTC`、录音文件或其它协议。

`MQTT` 仍可用于控制和状态，例如开启网络音频、上报当前流地址、心跳和诊断计数，但不承载 PCM payload。

## RTP 音频格式

第一版固定使用未压缩 PCM：

| 字段 | 值 |
|------|----|
| RTP profile | `RTP/AVP` |
| Payload type | `96` |
| Encoding | `L16` |
| Sample rate | `48000` |
| Channels | `2` |
| Packet duration | `5 ms` |
| Frames per packet | `240` |
| Payload size | `240 * 2ch * 2 bytes = 960 bytes` |
| RTP timestamp step | `240` per packet |
| RTP sequence | 每个 RTP 包递增 `1` |
| RTP SSRC | 每次启动流时生成一个随机值 |

注意：标准 `RTP L16` 使用 network byte order，也就是 big-endian。ESP32 内部和 USB UAC 常用的 `S16_LE` 不能直接作为标准 `L16` payload 发送，发送前需要转换字节序。否则只能算私有裸 PCM/UDP，标准播放器兼容性会变差。

5ms 包大小低于常规 MTU，能避免 IP 分片，同时延迟足够低。10ms 的 48k stereo S16 payload 是 1920 bytes，容易超过常规 MTU，不作为第一版默认值。

## 发送模型

音频采用推送模型：

```text
receiver/control client -> start command(host, port)
ESP32-S3 -> RTP/UDP packets -> host:port
```

不要设计成接收端反复向 ESP32 拉音频包。音频是连续实时流，拉模式会增加请求开销、调度抖动和缓冲复杂度。

**下游消费者（ffplay / VLC）可通过极简 RTSP 触发推送**；`fm-satip-gateway` 仍可被动接收固定 RTP，或后续改为 RTSP 客户端。原因：

- `RTP/UDP` 本身是单向连续流，媒体面不做拉包
- RTSP 是标准会话控制：`PLAY` 后固件调用现有 `net_audio_start(client_ip, client_rtp_port)`
- 单客户端；新会话替换旧会话
- 若要节省 airtime，可关 `rtsp_enabled` / `net_audio_enabled`，或依赖 `TEARDOWN` / 断连自动停推

`fm-satip-gateway` 的 SAT>IP 客户端 `PLAY`/`TEARDOWN` 只影响网关是否往客户端发 `RTP PT=33`。ESP32 侧 RTSP 与主机 SAT>IP 是不同层级：前者推 PCM L16，后者在主机做 MP2/TS。

第一版约束：

- 只支持一个接收端（NVS 固定推送或一个 RTSP 会话）。
- NVS 接收端地址和端口来自配置。
- 开启 NVS 推送后 Wi-Fi 连接可用时自动推送。
- RTSP 默认关闭；开启后监听 `rtsp_port`（默认 `8554`）。
- 接收端不可达时继续丢弃网络发送失败，不影响 USB UAC。
- 停止网络音频后释放 network ring 和发送任务资源。

## 极简 RTSP

| 项 | 值 |
|----|----|
| 方法 | `OPTIONS` / `DESCRIBE` / `SETUP` / `PLAY` / `TEARDOWN` |
| 默认端口 | `8554` |
| SDP | `m=audio` + `RTP/AVP 96` + `a=rtpmap:96 L16/48000/2` |
| Transport | 仅 `RTP/AVP;unicast;client_port=` |
| 单客户端 | 是；新连接替换活动会话 |
| 调台 | 不在 RTSP 内；继续用 XDR |
| 非目标 | MPEG-TS、MP2、SAT>IP query、鉴权、多会话、`PAUSE` |

验证示例：

```bash
ffplay -rtsp_transport udp rtsp://<esp-ip>:8554/stream
```

后续如需多接收端，再评估：

- `UDP multicast`，适合局域网多人监听，但调试和网络兼容性更复杂。
- 小型网关，由 ESP32 推一路 RTP，网关再分发给多个客户端。

## 任务与缓冲

网络音频必须作为 `audio_task` 的非阻塞消费者：

```text
audio_task
  read I2S once
  feed USB ring
  try_write network ring, timeout=0

rtp_tx_task
  read network ring
  build RTP header
  convert S16_LE to L16 big-endian
  send UDP packet
```

设计要求：

- `audio_task` 不调用阻塞式 socket send。
- `audio_task` 写 network ring 必须 `timeout=0`。
- network ring 满时丢弃旧数据或当前数据，不能等待。
- `rtp_tx_task` 的失败只增加诊断计数，不向上阻塞采集路径。
- 网络音频使用独立 ring，不复用 USB ring 的读写水位。

这样 Wi-Fi 抖动、接收端未启动、防火墙拦截或路由失败时，只影响网络音频，不影响 USB 声卡路径。

## 资源预算

一条 48kHz stereo 16-bit PCM 音频流的 payload 码率是：

```text
48000 * 2ch * 16bit = 1.536 Mbps = 192 KB/s
```

`RTP/UDP/IP/Wi-Fi` 加上包头和 MAC 层开销后，按 `2-3 Mbps` 估算更稳妥。USB UAC 和 RTP/UDP 双路同时输出时，系统处理的是同一份 I2S 输入的两次分发，不是两次 I2S 采集。

第一版资源边界：

- RTP 发送每秒约 `200` 包。
- 不做压缩编码，避免额外 CPU 和内存压力。
- 不做多接收端复制，避免发送任务和 Wi-Fi airtime 放大。
- 不把 HTTP/WebSocket 放进音频实时路径。
- 网络 ring 使用固定大小，优先可预测内存占用。

## 配置模型

网络音频适合做成持久配置，但默认关闭：

| 配置 | 默认值 | 说明 |
|------|--------|------|
| `net_audio_enabled` | `false` | 是否开机后自动推送网络音频 |
| `net_audio_host` | 空 | 接收端 IP 或主机名；空值不发送 |
| `net_audio_port` | `5004` | RTP/UDP 目标端口 |
| `net_audio_format` | `rtp-l16-48k-stereo` | 第一版固定格式，预留状态展示 |
| `rtsp_enabled` | `false` | 是否开启极简 RTSP 监听 |
| `rtsp_port` | `8554` | RTSP 监听端口 |

配置原则：

- 只有用户明确保存时才写 NVS。
- 缺少 host 是合法状态：保持关闭或显示不可发送，不视为损坏配置。
- 修改 host/port 后可以重启网络音频流，不要求整机重启。
- 修改音频输入 profile、采样率或 I2S 主从角色时，仍遵循现有音频 profile 的重启约束。
- Web 和 USB CDC 应暴露同一个配置模型，避免两套控制面漂移。

## Wi-Fi 约束

网络音频开启时必须使用低延迟 Wi-Fi 设置：

```text
WIFI_PS_NONE
```

`WIFI_PS_MIN_MODEM` 会周期性休眠，容易造成 RTP 包突发、延迟尖峰和播放器抖动。网络音频开启时不应允许 modem sleep 作为稳定播放模式。

网络音频不改变现有 Wi-Fi 连接策略：

- AP 模式可以用于本地直连测试。
- STA/APSTA 模式可以把音频推给局域网电脑。
- Wi-Fi 断开时停止发送或计入发送失败，不能反复写 NVS。

## 接收端

接收端不是服务端业务系统，而是一台正在监听 UDP 端口的播放客户端。推荐调试顺序是：

1. 在 macOS/Windows 上准备 `tef.sdp`。
2. 先启动 `ffplay`、VLC 或 GStreamer，让客户端绑定 UDP `5004`。
3. 查询电脑当前局域网 IP。
4. 在 ESP32-S3 上配置 `net_audio_host=<电脑局域网 IP>`、`net_audio_port=5004` 并开启网络音频。
5. 如果没有声音，先确认 UDP 包是否到达电脑，再排查 RTP payload 格式。

这条顺序能避免一个常见误判：接收端未启动或 host 配错时，ESP32 仍然可以正常 `sendto()`，但电脑端不会播放。

### SDP 文件

标准 RTP L16 接收通常需要 SDP 描述。保存为 `tef.sdp`：

```sdp
v=0
o=- 0 0 IN IP4 0.0.0.0
s=TEF RTP Audio
c=IN IP4 0.0.0.0
t=0 0
m=audio 5004 RTP/AVP 96
a=rtpmap:96 L16/48000/2
```

`m=audio 5004 RTP/AVP 96` 中的 `5004` 必须和 ESP32 配置的目标端口一致。`a=rtpmap:96 L16/48000/2` 必须和 ESP32 实际发送格式一致。

### ffplay

macOS 和 Windows 都可以用 `ffplay` 验证：

```bash
ffplay -protocol_whitelist file,udp,rtp -fflags nobuffer -flags low_delay -nodisp tef.sdp
```

UDP 没有 TCP 那种 `LISTEN` 状态。macOS 上可用下面命令确认端口已绑定：

```bash
lsof -nP -iUDP:5004
```

Windows PowerShell 可用下面命令确认端口占用：

```powershell
Get-NetUDPEndpoint -LocalPort 5004
```

如果 Windows 防火墙拦截，需要允许 `ffplay.exe` 接收专用网络 UDP 流量。

### VLC

VLC 可直接打开 `tef.sdp`：

```text
Media -> Open File -> tef.sdp
```

VLC 更适合普通用户手工验证；`ffplay` 更适合开发时看日志和低延迟调参。

### GStreamer

GStreamer 适合做后续网关、录音、转码或 WebRTC 转发。直接播放可用类似命令：

```bash
gst-launch-1.0 -v udpsrc port=5004 caps="application/x-rtp,media=audio,clock-rate=48000,encoding-name=L16,channels=2,payload=96" ! rtpL16depay ! audioconvert ! audioresample ! autoaudiosink
```

后续如果要把局域网 RTP 转成公网或浏览器可播放形态，优先在 Mac、Windows 或 Linux 网关上做协议转换，不让 ESP32-S3 直接承担复杂媒体协商。

### 本机 IP

ESP32-S3 的 `net_audio_host` 应配置为接收电脑在同一个局域网内的地址。

macOS:

```bash
ipconfig getifaddr en0
```

如果电脑使用有线网，接口可能是 `en1` 或其它名称，可用下面命令查看：

```bash
ifconfig | grep "inet "
```

Windows PowerShell:

```powershell
Get-NetIPAddress -AddressFamily IPv4 | Where-Object {$_.IPAddress -notlike "127.*"}
```

### 抓包与排错

如果播放器没声音，优先确认 UDP 包是否到达接收端。

macOS:

```bash
sudo tcpdump -n -i any udp port 5004
```

Windows 可用 Wireshark，过滤条件：

```text
udp.port == 5004
```

判断顺序：

- 没有 UDP 包：检查 ESP32 的 `net_audio_host`、`net_audio_port`、Wi-Fi 网络、电脑防火墙。
- 有 UDP 包但播放器没声音：检查 SDP、RTP payload type、`L16` big-endian、sequence、timestamp。
- 播放断续但 USB UAC 正常：检查 Wi-Fi 信号、`WIFI_PS_NONE`、network ring drop 计数。
- USB UAC 也开始异常：说明网络发送可能阻塞了音频主路径，需要回到任务和 ring 设计排查。

优先确认：

- 电脑防火墙是否允许 UDP 5004。
- ESP32 配置的 host 是否是接收电脑的实际局域网 IP。
- payload 是否按 `L16` big-endian 发送。
- RTP sequence 和 timestamp 是否连续递增。

## 诊断指标

实现时应暴露最少但可定位的诊断计数：

| 指标 | 说明 |
|------|------|
| `net_audio_running` | 网络音频发送任务是否运行 |
| `net_audio_packets_sent` | 已发送 RTP 包数 |
| `net_audio_send_errors` | UDP 发送失败次数 |
| `net_audio_ring_drops` | network ring 丢包次数 |
| `net_audio_ring_high_watermark` | network ring 最高水位 |
| `net_audio_last_peer` | 当前目标 host:port |
| `net_audio_last_error` | 最近一次发送或配置错误 |

验证重点不是平均吞吐，而是网络异常时 USB UAC 是否仍然稳定：

- USB UAC 不出现新增 underflow/overflow。
- Wi-Fi 抖动时只增加 `net_audio_ring_drops` 或 `net_audio_send_errors`。
- 关闭网络音频后计数停止增长，资源被释放。

## 实施顺序

建议按以下顺序落地：

1. 增加网络音频配置结构和只读状态输出，默认关闭。
2. 增加 `rtp_tx_task` 和独立 network ring，但先用本地假数据或静音包验证接收端。
3. 挂接现有 audio consumer callback，确保 `audio_task` 只做非阻塞 ring 写入。
4. 发送标准 `RTP L16/48000/2`，用 `ffplay` 和 VLC 验证。
5. 增加 Web/USB CDC 的开关和 host/port 配置。
6. 做长时间双路验证：USB UAC 录音持续稳定，RTP 接收允许少量网络丢包。

第一版完成标准：

- 默认关闭网络音频。
- 开启后 ESP32-S3 同时输出 USB UAC 和 RTP/UDP。
- `ffplay` 通过 SDP 能在 macOS/Windows 上接收播放。
- 接收端未启动或网络不可达时，USB UAC 不受影响。
- Web 和 USB CDC 看到同一套配置和诊断状态。
