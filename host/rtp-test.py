#!/usr/bin/env python3
"""RTP/UDP 接收测试工具 — 分层诊断 ESP32 网络音频。

逐层验证，精确定位问题：
  1. UDP 端口是否收到包(网络层)
  2. 包是否是合法 RTP(协议层)
  3. RTP payload 格式是否正确(L16/48k/stereo)
  4. 解码后能否播放(音频层)

用法:
  python3 rtp-test.py              # 监听+分析(不播放)
  python3 rtp-test.py --play       # 监听+分析+播放
  python3 rtp-test.py --port 5006  # 自定义端口
  python3 rtp-test.py --duration 10  # 跑 10 秒自动退出

按 Ctrl-C 提前退出。
"""
import argparse
import socket
import struct
import sys
import time
import wave
import os

# RTP L16/48000/2 固定参数(和 ESP32 net_audio.c / tef.sdp 一致)
EXPECT_PT = 96
EXPECT_RATE = 48000
EXPECT_CHANNELS = 2
EXPECT_PAYLOAD = 960  # 240 frames * 2ch * 2 bytes
RTP_HEADER = 12


def parse_rtp(data):
    """解析 RTP 头,返回 (version, pt, seq, timestamp, ssrc, payload_len) 或 None。"""
    if len(data) < RTP_HEADER:
        return None
    b0, b1, seq, ts_hi, ts_lo, ssrc = struct.unpack_from(">BBHIIH", data, 0)
    # data[10:12] 是 ssrc 低16, 完整 ssrc 是 data[8:12]
    ssrc = struct.unpack_from(">I", data, 8)[0]
    timestamp = (ts_hi << 16) | ts_lo  # 实际用 struct 已 unpack 完整 32 位
    timestamp = struct.unpack_from(">I", data, 4)[0]
    version = (b0 >> 6) & 0x03
    pt = b1 & 0x7F
    has_ext = (b0 & 0x10) != 0
    cc = b0 & 0x0F
    header_len = RTP_HEADER + cc * 4
    if has_ext and len(data) > header_len:
        ext_len = struct.unpack_from(">H", data, header_len + 2)[0]
        header_len += 4 + ext_len * 4
    payload_len = len(data) - header_len
    return version, pt, seq, timestamp, ssrc, payload_len, header_len


def run(port, play, duration, save_wav):
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    sock.bind(("0.0.0.0", port))
    sock.settimeout(3.0)

    print(f"=== RTP 接收测试 ===")
    print(f"  监听端口: UDP {port}")
    print(f"  期望格式: RTP PT={EXPECT_PT} L16/{EXPECT_RATE}/{EXPECT_CHANNELS}")
    print(f"  期望包大小: {RTP_HEADER}(头) + {EXPECT_PAYLOAD}(payload) = {RTP_HEADER + EXPECT_PAYLOAD} 字节")
    if play:
        print(f"  播放: 开启")
    if save_wav:
        print(f"  录音: {save_wav}")
    print(f"  等待数据...(Ctrl-C 退出)\n")

    # 统计
    udp_packets = 0
    total_bytes = 0
    rtp_valid = 0
    rtp_invalid = 0
    pt_match = 0
    pt_mismatch = 0
    payload_ok = 0
    payload_bad = 0
    seq_errors = 0
    last_seq = None
    last_ts = None
    ssrc_set = set()
    first_pkt_time = None
    be_check_pass = 0
    be_check_fail = 0

    # 播放/录音
    audio_dev = None
    wav_file = None
    pcm_buffer = bytearray()

    if play:
        try:
            import pyaudio
            audio_dev = pyaudio.PyAudio()
            audio_stream = audio_dev.open(
                format=pyaudio.paInt16,
                channels=EXPECT_CHANNELS,
                rate=EXPECT_RATE,
                output=True,
                frames_per_buffer=1024,
            )
            print("  [播放] pyaudio 已开启")
        except Exception as e:
            print(f"  [播放] 无法开启 pyaudio({e}),改为静默分析")
            audio_dev = None

    if save_wav:
        wav_file = wave.open(save_wav, "wb")
        wav_file.setnchannels(EXPECT_CHANNELS)
        wav_file.setsampwidth(2)
        wav_file.setframerate(EXPECT_RATE)

    end_time = time.time() + duration if duration else None

    try:
        while True:
            if end_time and time.time() > end_time:
                break
            try:
                data, addr = sock.recvfrom(2048)
            except socket.timeout:
                if udp_packets == 0:
                    print(f"  [!] 3 秒未收到任何 UDP 包")
                    print(f"      检查: ESP32 是否开启网络音频? host 是否指向本机? 防火墙?")
                continue

            if first_pkt_time is None:
                first_pkt_time = time.time()
                print(f"  [OK] 收到首个包,来源 {addr[0]}:{addr[1]},大小 {len(data)} 字节")

            udp_packets += 1
            total_bytes += len(data)

            # 层 1: UDP 包大小
            if udp_packets == 1:
                if len(data) == RTP_HEADER + EXPECT_PAYLOAD:
                    print(f"  [OK] 包大小 {len(data)} 字节 (符合 L16/48k/2 5ms)")
                else:
                    print(f"  [!] 包大小 {len(data)} 字节 (期望 {RTP_HEADER + EXPECT_PAYLOAD})")

            # 层 2: RTP 协议解析
            parsed = parse_rtp(data)
            if parsed is None:
                rtp_invalid += 1
                continue

            version, pt, seq, ts, ssrc, payload_len, hdr_len = parsed
            rtp_valid += 1
            ssrc_set.add(ssrc)

            # 层 3: PT 校验
            if pt == EXPECT_PT:
                pt_match += 1
            else:
                pt_mismatch += 1
                if udp_packets <= 3:
                    print(f"  [!] PT={pt} (期望 {EXPECT_PT})")

            # 层 4: payload 大小
            if payload_len == EXPECT_PAYLOAD:
                payload_ok += 1
            else:
                payload_bad += 1
                if udp_packets <= 3:
                    print(f"  [!] payload {payload_len} 字节 (期望 {EXPECT_PAYLOAD})")

            # 层 5: sequence 连续性
            if last_seq is not None:
                expected_seq = (last_seq + 1) & 0xFFFF
                if seq != expected_seq:
                    seq_errors += 1
            last_seq = seq

            # 层 6: timestamp 递增(应 +240/包)
            if last_ts is not None:
                ts_delta = (ts - last_ts) & 0xFFFFFFFF
                if udp_packets == 2:
                    if ts_delta == EXPECT_PAYLOAD // (EXPECT_CHANNELS * 2):
                        print(f"  [OK] timestamp 步进 {ts_delta} (符合 240 帧/包)")
                    else:
                        print(f"  [!] timestamp 步进 {ts_delta} (期望 {EXPECT_PAYLOAD // (EXPECT_CHANNELS * 2)})")
            last_ts = ts

            # 层 7: big-endian 校验(RTP L16 是 BE,如果发成 LE 播放会噪声)
            # 用前几个样本检查:非零音频的 BE 解析和 LE 解析差异
            if udp_packets <= 3 and payload_len >= 8:
                payload = data[hdr_len:]
                # 取前 4 个样本
                be_samples = struct.unpack_from(">4h", payload, 0)
                le_samples = struct.unpack_from("<4h", payload, 0)
                print(f"  [i] 前4样本 BE={be_samples} LE={le_samples}")
                # 静音时全 0 无法判断,有信号时 BE 应该在合理范围
                if any(s != 0 for s in be_samples):
                    be_check_pass += 1
                else:
                    print(f"  [i] (样本全零,可能是静音或无信号)")

            # 层 8: 播放 / 录音
            payload = data[hdr_len:hdr_len + payload_len]
            if audio_dev:
                audio_stream.write(payload)
            if wav_file:
                wav_file.writeframes(payload)

            # 每 200 包(约1秒)打印一次实时状态
            if udp_packets % 200 == 0:
                elapsed = time.time() - first_pkt_time
                rate = udp_packets / elapsed if elapsed > 0 else 0
                print(f"  [{elapsed:5.1f}s] {udp_packets} 包, {rate:.0f} 包/秒, "
                      f"seq错={seq_errors}, ssrc={hex(ssrc)}, payload_ok={payload_ok}")

    except KeyboardInterrupt:
        print("\n  用户中断")

    sock.close()
    if audio_dev:
        audio_stream.stop_stream()
        audio_stream.close()
        audio_dev.terminate()
    if wav_file:
        wav_file.close()

    # ---- 最终报告 ----
    print(f"\n{'=' * 50}")
    print(f"测试报告")
    print(f"{'=' * 50}")

    if udp_packets == 0:
        print(f"\n  ✗ 未收到任何 UDP 包")
        print(f"\n  排查清单:")
        print(f"    1. ESP32 网络音频是否已开启?(running=true)")
        print(f"    2. ESP32 的 net_audio_host 是否指向本机 {get_local_ip()}?")
        print(f"    3. 本机防火墙是否允许 UDP {port}?")
        print(f"    4. ESP32 和本机是否在同一网段?")
        print(f"    5. 端口 {port} 是否被其他程序占用?")
        sys.exit(1)

    elapsed = time.time() - first_pkt_time if first_pkt_time else 1
    print(f"\n  [网络层] UDP 收包")
    print(f"    总包数: {udp_packets}")
    print(f"    总字节: {total_bytes:,}")
    print(f"    持续: {elapsed:.1f}s ({udp_packets/elapsed:.0f} 包/秒)")
    print(f"    状态: {'✓ 正常' if udp_packets > 100 else '⚠ 包太少'}")

    print(f"\n  [协议层] RTP 解析")
    print(f"    合法 RTP: {rtp_valid} / {udp_packets}")
    print(f"    非法/损坏: {rtp_invalid}")
    print(f"    版本: {version}")
    print(f"    状态: {'✓ 正常' if rtp_invalid == 0 else '✗ 有损坏包'}")

    print(f"\n  [格式层] PT / Payload")
    print(f"    PT=96 匹配: {pt_match} / {rtp_valid}")
    print(f"    PT 不匹配: {pt_mismatch}")
    print(f"    payload 大小正确: {payload_ok} / {rtp_valid}")
    print(f"    payload 异常: {payload_bad}")
    pt_ok = pt_mismatch == 0
    pl_ok = payload_bad == 0
    print(f"    状态: {'✓ 正确' if pt_ok and pl_ok else '✗ 格式不匹配'}")

    print(f"\n  [流连续性] Sequence / Timestamp")
    print(f"    seq 跳变/丢包: {seq_errors}")
    if seq_errors > 0:
        loss_pct = seq_errors / udp_packets * 100
        print(f"    丢包率: {loss_pct:.1f}%")
    print(f"    SSRC: {hex(ssrc) if ssrc_set else 'N/A'} (标识流来源)")
    print(f"    状态: {'✓ 连续' if seq_errors == 0 else '⚠ 有丢包(Wi-Fi 抖动正常)'}")

    if play:
        print(f"\n  [播放] 音频输出")
        print(f"    状态: {'✓ 已播放' if audio_dev else '✗ pyaudio 不可用'}")
        print(f"    提示: 如果听到噪声而非广播,检查 big-endian 转换")

    if save_wav:
        size = os.path.getsize(save_wav)
        print(f"\n  [录音] WAV 文件")
        print(f"    文件: {save_wav} ({size:,} 字节)")

    # 总结
    print(f"\n{'=' * 50}")
    all_ok = (udp_packets > 100 and rtp_invalid == 0 and pt_ok and pl_ok)
    if all_ok:
        print(f"  结论: ✓ RTP 接收正常,格式正确")
        if seq_errors > 0:
            print(f"         (有 {seq_errors} 个 seq 跳变,属 Wi-Fi 正常丢包)")
    else:
        print(f"  结论: ✗ 存在问题,看上方各层状态定位")
    print(f"{'=' * 50}")


def get_local_ip():
    """获取本机局域网 IP。"""
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.connect(("8.8.8.8", 80))
        ip = s.getsockname()[0]
        s.close()
        return ip
    except Exception:
        return "未知"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="RTP/UDP 接收测试工具")
    parser.add_argument("--port", type=int, default=5004, help="UDP 端口(默认 5004)")
    parser.add_argument("--play", action="store_true", help="同时播放音频(需 pyaudio)")
    parser.add_argument("--duration", type=int, default=0, help="运行秒数(0=手动 Ctrl-C)")
    parser.add_argument("--save", type=str, default=None, help="保存为 WAV 文件")
    args = parser.parse_args()

    run(args.port, args.play, args.duration, args.save)
