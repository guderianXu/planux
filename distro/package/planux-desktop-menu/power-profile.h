#ifndef PLANUX_DESKTOP_POWER_PROFILE_H
#define PLANUX_DESKTOP_POWER_PROFILE_H

#include <stddef.h>

/* Read or apply an advertised kernel policy. Returns zero on success and writes
 * only observed state to output. The caller serializes profile changes. */
int desktop_power_profile(const char *operation, const char *profile, char *output, size_t size);

#endif
