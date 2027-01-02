// 纯 C 单路活跃音频连接策略：新连接接入时登记为唯一活跃会话并返回
// 需要被踢旧的旧会话 ID，供 /ws/audio 唯一网络音频入口使用。
// 无 ESP-IDF 依赖，可在主机侧直接编译测试。
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint32_t active_id;      // 当前唯一活跃会话 ID，0 表示无活跃会话
    uint32_t total_accepted; // 累计接入会话数
    uint32_t kicked_count;   // 累计因新连踢旧而被顶替的会话数
    uint32_t released_count; // 累计通过 release 正常释放的活跃会话数
} web_audio_kick_policy_t;

void web_audio_kick_policy_init(web_audio_kick_policy_t *policy);

// 接入新会话（new_id 必须非 0）：返回被顶替的旧活跃会话 ID，无旧会话返回 0。
// 同时把 active_id 切换为 new_id。
uint32_t web_audio_kick_policy_accept(web_audio_kick_policy_t *policy, uint32_t new_id);

// 释放会话：仅当它仍是当前活跃会话时清空 active_id；被踢旧的旧会话调用为空操作。
void web_audio_kick_policy_release(web_audio_kick_policy_t *policy, uint32_t session_id);

bool web_audio_kick_policy_is_active(const web_audio_kick_policy_t *policy, uint32_t session_id);
