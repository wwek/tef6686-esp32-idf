#!/usr/bin/env bash
# Launch an ffplay RTP/UDP receiver for the TEF6686 headless tuner.
#
# The ESP32 pushes standard RTP L16/48000/2 to this host's UDP port 5004.
# ffplay binds the port and plays. Stop with Ctrl-C.
#
# Usage:
#   ./rtp-listen.sh             # default port 5004
#   ./rtp-listen.sh 5006        # custom port
#
# Make sure the ESP32's "Network Audio" host is set to this machine's LAN IP.
set -euo pipefail

PORT="${1:-5004}"
SDP_FILE="$(cd "$(dirname "$0")" && pwd)/tef.sdp"

# Show the LAN IP so the user knows what to configure on the ESP32 side.
show_ip() {
    local ip=""
    if command -v ipconfig >/dev/null 2>&1; then
        # macOS
        ip="$(ipconfig getifaddr en0 2>/dev/null || true)"
        [ -z "$ip" ] && ip="$(ipconfig getifaddr en1 2>/dev/null || true)"
    elif command -v ip >/dev/null 2>&1; then
        # Linux
        ip="$(ip -4 -o addr show scope global 2>/dev/null | awk '{print $4}' | cut -d/ -f1 | head -1 || true)"
    fi
    if [ -n "$ip" ]; then
        echo "  本机局域网 IP: $ip"
        echo "  在 ESP32 上配置 Network Audio host = $ip, port = $PORT"
    else
        echo "  (无法自动获取本机 IP,请手动查 ifconfig)"
    fi
}

echo "=== TEF6686 RTP 接收器 ==="
echo "  端口: $PORT"
echo "  格式: RTP L16 / 48000 Hz / stereo"
echo "  SDP:  $SDP_FILE"
show_ip
echo ""

# ffplay must exist.
if ! command -v ffplay >/dev/null 2>&1; then
    echo "错误: 未找到 ffplay。macOS 安装: brew install ffmpeg" >&2
    exit 1
fi

# The SDP hardcodes port 5004. If a custom port is requested, generate a
# temporary SDP so ffplay binds the right one.
if [ "$PORT" != "5004" ]; then
    SDP_FILE="$(mktemp -t tef.XXXXXX).sdp"
    cat > "$SDP_FILE" <<EOF
v=0
o=- 0 0 IN IP4 0.0.0.0
s=TEF RTP Audio
c=IN IP4 0.0.0.0
t=0 0
m=audio ${PORT} RTP/AVP 96
a=rtpmap:96 L16/48000/2
EOF
    echo "  (自定义端口,临时 SDP: $SDP_FILE)"
    echo ""
fi

echo "等待 RTP 流... (Ctrl-C 退出)"
echo ""

# -protocol_whitelist: SDP references udp+rtp, both must be allowed.
# -fflags nobuffer:    minimize latency.
# -flags low_delay:    low-latency decoding.
# -nodisp:             no video window (audio only).
exec ffplay \
    -protocol_whitelist file,udp,rtp \
    -fflags nobuffer \
    -flags low_delay \
    -nodisp \
    "$SDP_FILE"
