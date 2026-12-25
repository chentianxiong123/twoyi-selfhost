/* Process-local Android guest identity for the pre-service init diagnostic.
 * Loaded only into the guest. Does not change kernel credentials, implement
 * authorization or provide an identity across exec. Never ship as a service
 * preload: a new image would incorrectly acquire init's initial identity. */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/resource.h>
#include <sys/xattr.h>
#include <stdio.h>
#include <sys/syscall.h>
#include <unistd.h>

struct ids { unsigned real, effective, saved; };
static struct ids user, group;
static gid_t supplementary[64];
static size_t count;

static int invalid(int error) {
    errno = error;
    return -1;
}

static int allowed(const struct ids *ids, unsigned id) {
    return id == UINT32_MAX || id == ids->real || id == ids->effective || id == ids->saved;
}

static int set_ids(struct ids *ids, unsigned r, unsigned e, unsigned s) {
    if (user.effective && (!allowed(ids, r) || !allowed(ids, e) || !allowed(ids, s)))
        return invalid(EPERM);
    if (r != UINT32_MAX) ids->real = r;
    if (e != UINT32_MAX) ids->effective = e;
    if (s != UINT32_MAX) ids->saved = s;
    return 0;
}

static int set_id(struct ids *ids, unsigned value) {
    if (value == UINT32_MAX) return invalid(EINVAL);
    if (!user.effective) return set_ids(ids, value, value, value);
    if (value != ids->real && value != ids->saved) return invalid(EPERM);
    ids->effective = value;
    return 0;
}

uid_t getuid(void) { return user.real; }
uid_t geteuid(void) { return user.effective; }
gid_t getgid(void) { return group.real; }
gid_t getegid(void) { return group.effective; }
int setuid(uid_t id) { return set_id(&user, id); }
int setgid(gid_t id) { return set_id(&group, id); }
int setresuid(uid_t r, uid_t e, uid_t s) { return set_ids(&user, r, e, s); }
int setresgid(gid_t r, gid_t e, gid_t s) { return set_ids(&group, r, e, s); }
int seteuid(uid_t id) { return id == (uid_t)-1 ? invalid(EINVAL) : setresuid(-1, id, -1); }
int setegid(gid_t id) { return id == (gid_t)-1 ? invalid(EINVAL) : setresgid(-1, id, -1); }
int getresuid(uid_t *r, uid_t *e, uid_t *s) {
    *r = user.real; *e = user.effective; *s = user.saved;
    return 0;
}
int getresgid(gid_t *r, gid_t *e, gid_t *s) {
    *r = group.real; *e = group.effective; *s = group.saved;
    return 0;
}
int setgroups(size_t n, const gid_t *list) {
    if (user.effective) return invalid(EPERM);
    if (n > sizeof(supplementary) / sizeof(*list)) return invalid(EINVAL);
    if (n && !list) return invalid(EFAULT);
    for (size_t i = 0; i < n; i++) if (list[i] == (gid_t)-1) return invalid(EINVAL);
    if (n) memcpy(supplementary, list, n * sizeof(*list));
    count = n;
    return 0;
}
int getgroups(int size, gid_t *list) {
    if (size < 0 || (size && (size_t)size < count)) return invalid(EINVAL);
    if (size && count) {
        if (!list) return invalid(EFAULT);
        memcpy(list, supplementary, count * sizeof(*list));
    }
    return (int)count;
}

/* A new exec must explicitly opt into a fresh identity. */
__attribute__((constructor)) static void clear_preload(void) {
    unsetenv("LD_PRELOAD");
}

#ifndef GUEST_IDS_ONLY
/* bwrap maps the runner to uid/gid 0. In the single-ID diagnostic only,
 * retain the two root-owned zygote sockets with the runner's group. */
int lchown(const char *path, uid_t uid, gid_t gid) {
    if (!uid && gid == 1000 && (!strcmp(path, "/dev/socket/zygote") ||
                                !strcmp(path, "/dev/socket/usap_pool_primary"))) {
        struct stat st;
        if (syscall(SYS_newfstatat, AT_FDCWD, path, &st, AT_SYMLINK_NOFOLLOW) < 0) return -1;
        if (!S_ISSOCK(st.st_mode) || st.st_uid || st.st_gid) return invalid(EPERM);
        dprintf(2, "diagnostic: retaining gid 0 for %s\n", path);
        return 0;
    }
    return syscall(SYS_fchownat, AT_FDCWD, path, uid, gid, AT_SYMLINK_NOFOLLOW);
}

/* The unprivileged runner cannot raise the host's hard nice limit. Record
 * this exact guest request and keep the host's stricter limit in effect. */
int setrlimit(int resource, const struct rlimit *limit) {
    int rc = syscall(SYS_prlimit64, 0, resource, limit, NULL);
    if (rc < 0 && errno == EPERM && resource == RLIMIT_NICE &&
        limit->rlim_cur == 20 && limit->rlim_max == 20) {
        int fd = open("/capture/nice-limit", O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
        if (fd < 0) return -1;
        dprintf(fd, "pid=%d RLIMIT_NICE 20/20 EPERM, keeping host limit\n", getpid());
        close(fd);
        return 0;
    }
    return rc;
}

/* Store guest property labels as metadata on the disposable /dev tmpfs.
 * They have no effect on host MAC policy. Do not translate unrelated files. */
static const char *guest_attr(int fd, const char *name) {
    if (strcmp(name, "security.selinux")) return name;
    char proc[64], path[512];
    snprintf(proc, sizeof(proc), "/proc/self/fd/%d", fd);
    ssize_t n = readlink(proc, path, sizeof(path));
    static const char prefix[] = "/dev/__properties__/";
    if (n <= (ssize_t)sizeof(prefix) - 1 || n == sizeof(path) ||
        memcmp(path, prefix, sizeof(prefix) - 1)) return name;
    return "user.twoyi.guest_property_context";
}

int fsetxattr(int fd, const char *name, const void *value, size_t size, int flags) {
    const char *attr = guest_attr(fd, name);
    if (attr == name) return invalid(ENOTSUP);
    /* bionic creates these private tmpfs files with mode 0444. Linux user.*
       needs owner write permission. Restore the exact mode before returning. */
    struct stat st;
    if (syscall(SYS_fstat, fd, &st) < 0) return -1;
    if (!S_ISREG(st.st_mode) || st.st_uid != syscall(SYS_getuid)) return invalid(EPERM);
    mode_t mode = st.st_mode & 07777;
    if (fchmod(fd, mode | S_IWUSR) < 0) return -1;
    int rc = syscall(SYS_fsetxattr, fd, attr, value, size, flags);
    int saved = errno;
    if (fchmod(fd, mode) < 0) return -1;
    errno = saved;
    return rc;
}

ssize_t fgetxattr(int fd, const char *name, void *value, size_t size) {
    return syscall(SYS_fgetxattr, fd, guest_attr(fd, name), value, size);
}

/* Debian qemu-user does not dispatch the next ARM64 ELF on an x86 exec.
 * Re-enter the same static shim with the service's own interpreter. */
int execv(const char *path, char *const argv[]) {
    if (strcmp(path, "/system/bin/surfaceflinger") &&
        strcmp(path, "/vendor/bin/hw/android.hardware.graphics.allocator@2.0-service") &&
        strcmp(path, "/vendor/bin/hw/android.hardware.graphics.composer@2.1-service") &&
        strcmp(path, "/vendor/bin/hw/android.hardware.configstore@1.1-service") &&
        strcmp(path, "/system/bin/servicemanager") && strcmp(path, "/system/bin/logd") &&
        strcmp(path, "/system/bin/hwservicemanager") && strcmp(path, "/system/bin/installd") &&
        strcmp(path, "/system/bin/sh") && strcmp(path, "/system/bin/app_process64") &&
        strcmp(path, "/apex/com.android.sdkext/bin/derive_classpath"))
        return invalid(ENOTSUP);
    if (!argv[0] || strcmp(path, argv[0])) return invalid(EINVAL);
    char *args[64] = {"/qemu", "-strace", "/data/diagnostic-shim", "--root", "/"};
    /* Match the image's dir.vendor before its generic /data system rule. */
    if (!strncmp(path, "/vendor/bin/", 12))
        args[2] = "/data/local/tests/vendor/diagnostic-shim";
    size_t n = 0;
    while (argv[n]) {
        if (n >= sizeof(args) / sizeof(*args) - 6) return invalid(E2BIG);
        args[5 + n] = argv[n];
        n++;
    }
    /* Only the root Zygote entry opts into the QEMU diagnostic. */
    if (!strcmp(path, "/system/bin/app_process64") && getenv("TWOYI_QEMU_ZYGOTE") &&
        setenv("LD_PRELOAD", "/data/qemu-zygote.so", 1) < 0)
        return -1;
    if (!strcmp(path, "/vendor/bin/hw/android.hardware.graphics.composer@2.1-service") &&
        getenv("TWOYI_QEMU_DISPLAY") && setenv("LD_PRELOAD", "/odm/lib64/display-caps.so", 1) < 0)
        return -1;
    /* init sends service stderr to /dev/null or a shared kmsg. Keep each
       diagnostic separate, including repeated launches of the same binary. */
    char log[128];
    snprintf(log, sizeof(log), "/capture/%s.%d.trace", strrchr(path, '/') + 1, getpid());
    int fd = open(log, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0) return -1;
    if (dup2(fd, STDERR_FILENO) < 0) { close(fd); return -1; }
    close(fd);
    return execve(args[0], args, environ);
}
#endif /* GUEST_IDS_ONLY */
