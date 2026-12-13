#pragma once

#include <QByteArray>
#include <cstdlib>
#include <cstring>
#include <security/pam_appl.h>

namespace PlanuxPam {

inline int converse(int count, const struct pam_message **messages,
             struct pam_response **response, void *data)
{
    // This PAM service accepts a single, non-echoed password prompt.
    if (count != 1 || messages[0]->msg_style != PAM_PROMPT_ECHO_OFF)
        return PAM_CONV_ERR;
    auto *reply = static_cast<struct pam_response *>(calloc(1, sizeof(struct pam_response)));
    if (!reply)
        return PAM_BUF_ERR;
    reply->resp = strdup(static_cast<const char *>(data));
    if (!reply->resp) {
        free(reply);
        return PAM_BUF_ERR;
    }
    *response = reply;
    return PAM_SUCCESS;
}

inline bool authenticate(const QByteArray &account, char *secret)
{
    if (account.isEmpty() || !secret || !*secret)
        return false;

    pam_handle_t *handle = nullptr;
    const struct pam_conv conversation = {converse, secret};
    int result = pam_start("planux-lock", account.constData(), &conversation, &handle);
    if (result == PAM_SUCCESS) {
        result = pam_authenticate(handle, PAM_DISALLOW_NULL_AUTHTOK);
        if (result == PAM_SUCCESS)
            result = pam_acct_mgmt(handle, PAM_DISALLOW_NULL_AUTHTOK);
        pam_end(handle, result);
    }
    return result == PAM_SUCCESS;
}

} // namespace PlanuxPam
