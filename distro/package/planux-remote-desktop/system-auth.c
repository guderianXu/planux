// Single-use PAM process. Never installed setuid. The supervisor selects
// the account and checks its UID and mode before handing us a private pipe.
#define _GNU_SOURCE
#include <security/pam_appl.h>
#include "system-record.h"
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <unistd.h>

static int converse(int count, const struct pam_message **msg,
                    struct pam_response **out, void *secret)
{
    if (count <= 0 || count > PAM_MAX_NUM_MSG) return PAM_CONV_ERR;
    struct pam_response *replies = calloc(count, sizeof(*replies));
    if (!replies) return PAM_BUF_ERR;
    for (int i=0; i<count; ++i) {
        if (msg[i]->msg_style == PAM_TEXT_INFO || msg[i]->msg_style == PAM_ERROR_MSG)
            continue;
        if (msg[i]->msg_style == PAM_PROMPT_ECHO_OFF &&
            (replies[i].resp = strdup(secret))) continue;
        for (int j=0; j<i; ++j) if (replies[j].resp) {
            explicit_bzero(replies[j].resp, strlen(replies[j].resp));
            free(replies[j].resp);
        }
        free(replies);
        return PAM_CONV_ERR;
    }
    *out = replies;
    return PAM_SUCCESS;
}

static int check(const char *name, char *secret)
{
    const struct pam_conv conv = {converse, secret};
    pam_handle_t *pam = NULL;
    int status = pam_start("planux-rdp", name, &conv, &pam);
    if (status != PAM_SUCCESS) return 0;
    status = pam_authenticate(pam, PAM_DISALLOW_NULL_AUTHTOK);
    if (status == PAM_SUCCESS) status = pam_acct_mgmt(pam, 0);
    const void *resolved = NULL;
    int ok = status == PAM_SUCCESS && pam_get_item(pam, PAM_USER, &resolved) == PAM_SUCCESS
             && resolved && strcmp(name, resolved) == 0;
    return pam_end(pam, status) == PAM_SUCCESS && ok;
}

int main(int argc, char **argv)
{
    const struct rlimit zero = {0, 0};
    if (argc != 3 || setrlimit(RLIMIT_CORE, &zero)) return 1;
#ifndef PLANUX_RDP_SELF_ENROLL
    if (geteuid() != 0) return 1;
#endif
    int enroll = !strcmp(argv[1], "--enroll");
    if (!enroll && strcmp(argv[1], "--check")) return 1;
    const char *name = argv[2];
    if (!*name || strlen(name)>47 || strspn(name, "abcdefghijklmnopqrstuvwxyz0123456789_-")!=strlen(name))
        return 1;
    struct passwd *account = getpwnam(name);
    if (!account || !account->pw_uid || !strcmp(name, "planuxrdp")) return 1;
#ifdef PLANUX_RDP_SELF_ENROLL
    // Local enrollment only. This build cannot check delegated credentials
    // or register a different account, even when invoked through sudo.
    if (!enroll || !isatty(STDIN_FILENO) || getuid() != geteuid() ||
        account->pw_uid != getuid() || strcmp(account->pw_name, name)) return 1;
#endif
    char secret[257] = {0};
    char verifier[32] = {0};
    int result = 1;
    if (enroll) {
        // Never display the NLA record on the terminal.
        if (isatty(STDOUT_FILENO)) goto done;
        if (isatty(STDIN_FILENO)) {
            char *input = getpass("Planux system password: ");
            if (!input) goto done;
            size_t n = strlen(input);
            if (n<=255) memcpy(secret,input,n);
            explicit_bzero(input,n);
        } else {
            if (!fgets(secret, sizeof(secret), stdin)) goto done;
            secret[strcspn(secret,"\r\n")] = 0;
        }
    } else {
        unsigned char n;
        if (recv(STDIN_FILENO, &n, 1, MSG_WAITALL)!=1 || !n ||
            recv(STDIN_FILENO, secret, n, MSG_WAITALL)!=n || memchr(secret,0,n)) goto done;
    }
    if (!*secret || strlen(secret)>255 || !check(name,secret)) goto done;
    if (enroll) {
        if (!system_record_field(secret, verifier) ||
            printf("%s:::%.32s:::\n",name,verifier)<0 || fflush(stdout)) goto done;
    }
    result = 0;
done:
    explicit_bzero(secret,sizeof(secret));
    explicit_bzero(verifier,sizeof(verifier));
    return result;
}
