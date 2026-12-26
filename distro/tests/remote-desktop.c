#include "session-policy.h"
#include <assert.h>
#include <stdio.h>

static void expect(struct remote_request request, const struct desktop_session *sessions,
                   size_t count, enum remote_action action, uint64_t id)
{
    struct remote_plan plan = plan_remote_session(request, sessions, count);
    assert(plan.action == action && plan.session_id == id);
}

int main(void)
{
    struct desktop_session sessions[] = {
        { 41, 1001, DESKTOP_LOCAL }, { 92, 1002, DESKTOP_REMOTE_DETACHED }
    };
    struct remote_request owner = { 1001, REMOTE_INDEPENDENT, true, 0 };
    struct remote_request other = { 1002, REMOTE_INDEPENDENT, true, 0 };
    struct remote_request share = { 1001, REMOTE_SHARE, true, 41 };
    expect(owner, NULL, 0, REMOTE_CREATE_VIRTUAL, 0);
    expect(share, NULL, 0, REMOTE_DENY, 0);
    expect(owner, sessions, 2, REMOTE_LOCK_THEN_REDIRECT, 41);
    expect(share, sessions, 2, REMOTE_SHARE_LOCAL, 41);
    expect(other, sessions, 1, REMOTE_CREATE_VIRTUAL, 0);
    expect(other, sessions, 2, REMOTE_RESUME_VIRTUAL, 92);
    sessions[0].state = DESKTOP_LOCKED;
    expect(owner, sessions, 2, REMOTE_LOCK_THEN_REDIRECT, 41);
    expect(share, sessions, 2, REMOTE_DENY, 0);
    expect(other, sessions, 2, REMOTE_RESUME_VIRTUAL, 92);
    sessions[0].state = DESKTOP_LOCAL;
    share.share_grant_id = 0;
    expect(share, sessions, 2, REMOTE_DENY, 0);
    share.share_grant_id = 92;
    expect(share, sessions, 2, REMOTE_DENY, 0);
    share.uid = 1002;
    share.share_grant_id = 41;
    expect(share, sessions, 1, REMOTE_DENY, 0);
    expect(share, sessions, 2, REMOTE_DENY, 0);
    sessions[1].state = DESKTOP_REMOTE_ACTIVE;
    expect(other, sessions, 2, REMOTE_DENY, 0);
    sessions[1].state = DESKTOP_TRANSITION;
    expect(other, sessions, 2, REMOTE_DENY, 0);
    sessions[1].state = DESKTOP_REMOTE_DETACHED;
    sessions[1].id = 41;
    expect(other, sessions, 2, REMOTE_DENY, 0);
    sessions[1].id = 92;
    sessions[1].uid = 1001;
    expect(owner, sessions, 2, REMOTE_DENY, 0);
    expect(owner, NULL, 1, REMOTE_DENY, 0);
    owner.authorized = false;
    expect(owner, sessions, 1, REMOTE_DENY, 0);
    owner.authorized = true;
    owner.uid = 0;
    expect(owner, NULL, 0, REMOTE_DENY, 0);
    owner.uid = (uid_t)-1;
    expect(owner, NULL, 0, REMOTE_DENY, 0);
    owner.uid = 1001;
    owner.mode = 0;
    expect(owner, sessions, 1, REMOTE_DENY, 0);
    puts("Remote desktop session routing passed");
}
