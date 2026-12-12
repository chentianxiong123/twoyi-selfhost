#ifndef TWYI_GUEST_ROOT_H
#define TWYI_GUEST_ROOT_H

#include <sys/types.h>

/* Resolve a guest absolute path below rootfd without allowing root escape.
 * The returned descriptor is opened with flags/mode after all symlinks have
 * been resolved in the guest view. This first slice intentionally excludes
 * O_CREAT and magic-link policy; callers must pass a non-creating open. */
int guest_root_open(int rootfd, const char *guest_path, int flags, mode_t mode);

#endif
