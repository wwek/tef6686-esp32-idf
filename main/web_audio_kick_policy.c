#include "web_audio_kick_policy.h"

#include <string.h>

void web_audio_kick_policy_init(web_audio_kick_policy_t *policy)
{
    if (policy == NULL) {
        return;
    }
    memset(policy, 0, sizeof(*policy));
}

uint32_t web_audio_kick_policy_accept(web_audio_kick_policy_t *policy, uint32_t new_id)
{
    if (policy == NULL || new_id == 0U) {
        return 0U;
    }
    uint32_t old_id = policy->active_id;
    if (old_id != 0U && old_id != new_id) {
        policy->kicked_count++;
    }
    policy->active_id = new_id;
    policy->total_accepted++;
    return (old_id != new_id) ? old_id : 0U;
}

void web_audio_kick_policy_release(web_audio_kick_policy_t *policy, uint32_t session_id)
{
    if (policy == NULL || session_id == 0U) {
        return;
    }
    if (policy->active_id == session_id) {
        policy->active_id = 0U;
        policy->released_count++;
    }
}

bool web_audio_kick_policy_is_active(const web_audio_kick_policy_t *policy, uint32_t session_id)
{
    if (policy == NULL || session_id == 0U) {
        return false;
    }
    return policy->active_id == session_id;
}
