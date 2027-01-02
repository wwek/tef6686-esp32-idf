// 主机单元测试：验证单路活跃音频连接策略的新连踢旧状态机。
#include "web_audio_kick_policy.h"

#include <stdio.h>

#define MUST(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        return 1; \
    } \
} while (0)

int main(void)
{
    web_audio_kick_policy_t policy;
    web_audio_kick_policy_init(&policy);
    MUST(policy.active_id == 0U);
    MUST(policy.total_accepted == 0U);
    MUST(policy.kicked_count == 0U);
    MUST(!web_audio_kick_policy_is_active(&policy, 1U));

    // 首个连接直接成为唯一活跃会话，不触发踢旧。
    MUST(web_audio_kick_policy_accept(&policy, 1U) == 0U);
    MUST(policy.active_id == 1U);
    MUST(policy.total_accepted == 1U);
    MUST(policy.kicked_count == 0U);
    MUST(web_audio_kick_policy_is_active(&policy, 1U));

    // 新连接接入：返回旧会话 ID 并累计踢旧次数。
    MUST(web_audio_kick_policy_accept(&policy, 2U) == 1U);
    MUST(policy.active_id == 2U);
    MUST(policy.total_accepted == 2U);
    MUST(policy.kicked_count == 1U);
    MUST(!web_audio_kick_policy_is_active(&policy, 1U));
    MUST(web_audio_kick_policy_is_active(&policy, 2U));

    // 被踢旧会话的延迟释放不能影响当前活跃会话。
    web_audio_kick_policy_release(&policy, 1U);
    MUST(policy.active_id == 2U);
    MUST(policy.released_count == 0U);

    // 连续多次踢旧只保留最新会话。
    MUST(web_audio_kick_policy_accept(&policy, 3U) == 2U);
    MUST(web_audio_kick_policy_accept(&policy, 4U) == 3U);
    MUST(policy.kicked_count == 3U);
    MUST(policy.active_id == 4U);

    // 当前活跃会话正常断开后释放，后续接入不再踢旧。
    web_audio_kick_policy_release(&policy, 4U);
    MUST(policy.active_id == 0U);
    MUST(policy.released_count == 1U);
    MUST(!web_audio_kick_policy_is_active(&policy, 4U));
    MUST(web_audio_kick_policy_accept(&policy, 5U) == 0U);
    MUST(policy.kicked_count == 3U);
    MUST(policy.active_id == 5U);

    // 重复释放保持幂等；非法参数安全返回。
    web_audio_kick_policy_release(&policy, 5U);
    web_audio_kick_policy_release(&policy, 5U);
    MUST(policy.released_count == 2U);
    MUST(web_audio_kick_policy_accept(&policy, 0U) == 0U);
    web_audio_kick_policy_init(NULL);
    web_audio_kick_policy_release(NULL, 1U);
    MUST(!web_audio_kick_policy_is_active(NULL, 1U));

    printf("test_web_audio_kick_policy: all checks passed\n");
    return 0;
}
