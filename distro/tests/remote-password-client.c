// Local NLA test client. The harness supplies a disposable password via stdin.
#define _GNU_SOURCE
#include <freerdp/freerdp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    char password[256] = {0};
    if ((argc != 4 && argc != 5) || !fgets(password, sizeof(password), stdin)) return 2;
    password[strcspn(password, "\n")] = 0;
    freerdp *client = freerdp_new();
    if (!client || !freerdp_context_new(client)) return 2;
    rdpSettings *s = client->context->settings;
    if (!freerdp_settings_set_string(s, FreeRDP_ServerHostname, argc == 5 ? "192.0.2.1" : "127.0.0.1") ||
        !freerdp_settings_set_uint32(s, FreeRDP_ColorDepth, 32) ||
        !freerdp_settings_set_uint32(s, FreeRDP_ServerPort, atoi(argv[1])) ||
        !freerdp_settings_set_string(s, FreeRDP_CertificateAcceptedFingerprints, argv[2]) ||
        !freerdp_settings_set_string(s, FreeRDP_Username, argv[3]) ||
        !freerdp_settings_set_string(s, FreeRDP_Password, password) ||
        !freerdp_settings_set_bool(s, FreeRDP_NlaSecurity, TRUE) ||
        !freerdp_settings_set_bool(s, FreeRDP_AuthenticationOnly, argc == 4)) return 2;
    explicit_bzero(password, sizeof(password));
    BOOL ok = freerdp_connect(client);
    if (ok && argc == 5) sleep(3);
    if (ok) freerdp_disconnect(client);
    freerdp_context_free(client);
    freerdp_free(client);
    return ok ? 0 : 1;
}
