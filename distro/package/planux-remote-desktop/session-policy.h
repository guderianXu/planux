#ifndef PLANUX_REMOTE_DESKTOP_SESSION_POLICY_H
#define PLANUX_REMOTE_DESKTOP_SESSION_POLICY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

enum remote_mode {
    REMOTE_SHARE = 1,
    REMOTE_INDEPENDENT
};

enum desktop_state {
    DESKTOP_LOCAL = 1,
    DESKTOP_LOCKED,
    DESKTOP_REMOTE_ACTIVE,
    DESKTOP_REMOTE_DETACHED,
    DESKTOP_TRANSITION
};

struct desktop_session {
    uint64_t id;
    uid_t uid;
    enum desktop_state state;
};

/* Constructed by the broker after authentication and per-mode authorization.
 * The peer must never supply a UID, a session ID or a local sharing grant. */
struct remote_request {
    uid_t uid;
    enum remote_mode mode;
    bool authorized;
    uint64_t share_grant_id; /* Session covered by a current sharing grant. */
};

enum remote_action {
    REMOTE_DENY,
    REMOTE_SHARE_LOCAL,
    REMOTE_LOCK_THEN_REDIRECT,
    REMOTE_CREATE_VIRTUAL,
    REMOTE_RESUME_VIRTUAL
};

struct remote_plan {
    enum remote_action action;
    uint64_t session_id; /* Zero for deny and create. Never means "foreground". */
};

/* Pure decision on a complete, trusted snapshot. Revalidate the session and
 * its state under the broker lock before committing a transition. */
struct remote_plan plan_remote_session(struct remote_request request,
                                       const struct desktop_session *sessions,
                                       size_t count);

#endif
