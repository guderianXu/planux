// Inspect only. Never replay the journal or change the volume on a check.
#include "NtfsHealth.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <stdarg.h>
#include <errno.h>
#include <ntfs-3g/volume.h>
#include <ntfs-3g/logfile.h>

static enum NtfsHealth inspectVolume(ntfs_volume *vol)
{
    if (ntfs_version_is_supported(vol) || (vol->flags & ~VOLUME_IS_DIRTY))
        return NeedsWindows;
    if (ntfs_volume_check_hiberfile(vol, 0) < 0)
        return errno == EPERM ? Hibernated : Unreadable;
    ntfs_inode *inode = ntfs_inode_open(vol, FILE_LogFile);
    if (!inode) return Unreadable;
    ntfs_attr *log = ntfs_attr_open(inode, AT_DATA, AT_UNNAMED, 0);
    RESTART_PAGE_HEADER *page = NULL;
    enum NtfsHealth result = Unreadable;
    if (log) {
        if (ntfs_check_logfile(log, &page)) {
            if (page && le16_to_cpu(page->major_ver) >= 2)
                result = Hibernated;
            else if (!ntfs_is_logfile_clean(log, page))
                result = JournalPending;
            else
                result = (vol->flags & VOLUME_IS_DIRTY) ? Dirty : Healthy;
        }
        free(page);
        ntfs_attr_close(log);
    }
    if (ntfs_inode_close(inode)) return Unreadable;
    return result;
}

enum NtfsHealth inspectNtfs(const char *device)
{
    ntfs_volume *vol = ntfs_mount(device, NTFS_MNT_RDONLY | NTFS_MNT_FORENSIC);
    if (!vol) return Unreadable;
    enum NtfsHealth result = inspectVolume(vol);
    return ntfs_umount(vol, 0) ? Unreadable : result;
}
