
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <poll.h>
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <unistd.h>

static volatile int listener = -2;
static int go_pipe[2] = {-1,-1};
struct gargs { const char *path; int flags; };
static volatile int child_result = -12345;

static void *guest_main(void *p) {
    struct gargs *a = p;
    int fd = (int)syscall(SYS_openat, AT_FDCWD, a->path, a->flags, 0);
    int e = errno;
    if (fd >= 0) close(fd);
    child_result = fd >= 0 ? 0 : -e;
    return NULL;
}

static void *installer_main(void *p) {
    struct gargs *a = p;
    struct sock_filter code[] = {
        BPF_STMT(BPF_LD|BPF_W|BPF_ABS, offsetof(struct seccomp_data, nr)),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K, SYS_openat, 0, 1),
        BPF_STMT(BPF_RET|BPF_K, SECCOMP_RET_USER_NOTIF),
        BPF_STMT(BPF_RET|BPF_K, SECCOMP_RET_ALLOW),
    };
    struct sock_fprog prog = { .len = (unsigned short)(sizeof(code)/sizeof(code[0])), .filter = code };
    prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0);
    listener = (int)syscall(SYS_seccomp, SECCOMP_SET_MODE_FILTER, SECCOMP_FILTER_FLAG_NEW_LISTENER, &prog);
    if (listener < 0) { return NULL; }
    pthread_t t;
    pthread_create(&t, NULL, guest_main, a);
    pthread_join(t, NULL);
    return NULL;
}

static int copy_path(pid_t pid, uint64_t addr, char *dst, size_t cap) {
    size_t i = 0;
    for (; i < cap; i++) {
        struct iovec l = { dst + i, 1 }, r = { (void *)(uintptr_t)(addr + i), 1 };
        if (process_vm_readv(pid, &l, 1, &r, 1, 0) != 1) return -EFAULT;
        if (dst[i] == 0) return 0;
    }
    return -ENAMETOOLONG;
}

int main(int argc, char **argv) {
    if (argc < 4) { fprintf(stderr, "usage: %s <rootdir> <relpath> <flags-json:name>\n", argv[0]); return 2; }
    const char *root = argv[1], *rel = argv[2];
    int flags = (int)strtol(argv[3], NULL, 0);
    struct gargs a = { .path = NULL, .flags = flags };
    char full[512]; snprintf(full, sizeof full, "/guest/%s", rel);
    a.path = full;

    int rootfd = open(root, O_PATH|O_DIRECTORY|O_CLOEXEC);
    printf("rootfd=%d errno=%d\n", rootfd, errno);

    pthread_t it;
    pthread_create(&it, NULL, installer_main, &a);
    while (listener == -2) usleep(1000);
    if (listener < 0) { printf("seccomp listener failed errno=%d\n", errno); return 1; }
    printf("listener=%d\n", listener);

    struct pollfd pfd = { .fd = listener, .events = POLLIN };
    int pr = poll(&pfd, 1, 3000);
    printf("poll=%d revents=0x%x errno=%d\n", pr, pfd.revents, errno);
    struct seccomp_notif req; memset(&req, 0, sizeof req);
    int rr = ioctl(listener, SECCOMP_IOCTL_NOTIF_RECV, &req);
    printf("recv=%d errno=%d id=%llu nr=%d args=[%llx %llx %llx %llx]\n", rr, errno,
           (unsigned long long)req.id, req.data.nr,
           (unsigned long long)req.data.args[0], (unsigned long long)req.data.args[1],
           (unsigned long long)req.data.args[2], (unsigned long long)req.data.args[3]);

    char gp[256] = {0};
    int cp = copy_path(getpid(), req.data.args[1], gp, sizeof gp);
    printf("guest_path='%s' copy=%d\n", gp, cp);

    int src = openat(rootfd, rel, (int)req.data.args[2] | O_NOFOLLOW | O_CLOEXEC, 0);
    int src_errno = errno;
    printf("srcfd=%d src_errno=%d\n", src, src_errno);
    if (src >= 0) {
        int fdflags = fcntl(src, F_GETFD);
        printf("F_GETFD=%d errno=%d\n", fdflags, errno);
        struct stat st; memset(&st,0,sizeof st);
        int sr = fstat(src, &st);
        printf("fstat=%d errno=%d mode=0%o isdir=%d size=%lld\n", sr, errno, st.st_mode, S_ISDIR(st.st_mode), (long long)st.st_size);
        char lnk[128]; snprintf(lnk, sizeof lnk, "/proc/self/fd/%d", src);
        char tgt[256] = {0}; ssize_t ln = readlink(lnk, tgt, sizeof tgt - 1);
        printf("procfd_readlink=%zd target='%s'\n", ln, tgt);

        uint64_t id = req.id;
        int iv = ioctl(listener, SECCOMP_IOCTL_NOTIF_ID_VALID, &id);
        printf("id_valid=%d errno=%d (id=%llu)\n", iv, errno, (unsigned long long)id);

        struct seccomp_notif_addfd addfd; memset(&addfd, 0, sizeof addfd);
        addfd.id = req.id; addfd.srcfd = (uint32_t)src; addfd.newfd_flags = O_CLOEXEC;
        int tf = ioctl(listener, SECCOMP_IOCTL_NOTIF_ADDFD, &addfd);
        int te = errno;
        printf("ADDFD=%d errno=%d\n", tf, te);
        int after = fcntl(src, F_GETFD);
        printf("after_ADDFD F_GETFD(src)=%d errno=%d\n", after, errno);
        if (tf >= 0) {
            char lt[128]; snprintf(lt, sizeof lt, "/proc/self/fd/%d", tf);
            char t2[256]={0}; ssize_t l2 = readlink(lt, t2, sizeof t2 - 1);
            printf("injected fd=%d target='%s' (readlink %zd)\n", tf, t2, l2);
        }
        close(src);
    }
    struct seccomp_notif_resp resp; memset(&resp, 0, sizeof resp);
    resp.id = req.id; resp.error = -EIO;
    int sr2 = ioctl(listener, SECCOMP_IOCTL_NOTIF_SEND, &resp);
    printf("send=%d errno=%d child_result=%d\n", sr2, errno, child_result);
    pthread_join(it, NULL);
    return 0;
}
