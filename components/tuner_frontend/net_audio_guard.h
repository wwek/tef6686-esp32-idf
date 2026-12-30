// Pure-C single-source IPv4 destination guard for RTP/UDP network audio.
// Shared by components/tuner_frontend/net_audio.c and main/xdr_proto_util.c.
// Host-compilable with zero ESP-IDF dependencies.
#pragma once

#include <stdbool.h>
#include <stdint.h>

// Reject unsafe/non-unicast IPv4 destinations (host byte order):
//   - 0.0.0.0/8       (unspecified / "this network")
//   - 127.0.0.0/8     (loopback -- self-flooding 1.536 Mbps on ESP32)
//   - 224.0.0.0/4     (multicast)
//   - 240.0.0.0/4     (reserved + 255.255.255.255 limited broadcast)
//   - x.x.x.255       (/24 directed broadcast)
static inline bool net_audio_ipv4_dest_is_allowed(uint32_t ipv4_host_order)
{
    uint32_t top_octet = ipv4_host_order & 0xFF000000U;
    if (top_octet == 0x00000000U || top_octet == 0x7F000000U) {
        return false;
    }
    if ((ipv4_host_order & 0xF0000000U) == 0xE0000000U ||
        (ipv4_host_order & 0xF0000000U) == 0xF0000000U) {
        return false;
    }
    if ((ipv4_host_order & 0x000000FFU) == 0x000000FFU) {
        return false;
    }
    return true;
}
