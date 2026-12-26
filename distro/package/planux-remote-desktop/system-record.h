#pragma once
#include <string.h>
#include <winpr/ntlm.h>
#include <winpr/ssl.h>

/* Same WinPR SAM field for explicit registration and password rotation. */
static int system_record_field(const char *password, char field[32])
{
    static const char digits[] = "0123456789abcdef";
    size_t length = strnlen(password, 256);
    BYTE verifier[16] = {0};
    int ok = length && length <= 255 && winpr_InitializeSSL(WINPR_SSL_INIT_DEFAULT)
             && NTOWFv1A(password, length, verifier);
    if (ok) {
        for (size_t i = 0; i < sizeof(verifier); ++i) {
            field[i*2] = digits[verifier[i] >> 4];
            field[i*2+1] = digits[verifier[i] & 15];
        }
    }
    explicit_bzero(verifier, sizeof(verifier));
    return ok;
}
