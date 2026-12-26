#include "session-policy.h"

struct remote_plan plan_remote_session(struct remote_request request,
                                       const struct desktop_session *sessions,
                                       size_t count)
{
    const struct remote_plan denied = { REMOTE_DENY, 0 };
    if (!request.authorized || !request.uid || request.uid == (uid_t)-1 ||
        (request.mode != REMOTE_SHARE && request.mode != REMOTE_INDEPENDENT) ||
        (!sessions && count))
        return denied;

    const struct desktop_session *target = NULL;
    for (size_t i = 0; i < count; ++i) {
        if (sessions[i].uid != request.uid)
            continue;
        /* Ambiguous ownership must never fall back to the first window. */
        if (target || !sessions[i].id)
            return denied;
        target = &sessions[i];
    }
    if (!target)
        return request.mode == REMOTE_INDEPENDENT
            ? (struct remote_plan){ REMOTE_CREATE_VIRTUAL, 0 } : denied;

    for (size_t i = 0; i < count; ++i)
        if (&sessions[i] != target && sessions[i].id == target->id)
            return denied;

    if (request.mode == REMOTE_SHARE) {
        if (target->state != DESKTOP_LOCAL || request.share_grant_id != target->id)
            return denied;
        return (struct remote_plan){ REMOTE_SHARE_LOCAL, target->id };
    }

    switch (target->state) {
    case DESKTOP_LOCAL:
    case DESKTOP_LOCKED:
        /* Require a physical lock acknowledgement even for an existing lock. */
        return (struct remote_plan){ REMOTE_LOCK_THEN_REDIRECT, target->id };
    case DESKTOP_REMOTE_DETACHED:
        return (struct remote_plan){ REMOTE_RESUME_VIRTUAL, target->id };
    default:
        return denied;
    }
}
