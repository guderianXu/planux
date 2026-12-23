#pragma once

enum NtfsHealth { Healthy, Dirty, Hibernated, JournalPending, NeedsWindows, Unreadable };
#ifdef __cplusplus
extern "C"
#endif
enum NtfsHealth inspectNtfs(const char *device);
