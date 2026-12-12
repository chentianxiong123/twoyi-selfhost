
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
static const char *gpath;
static int gflags;
static volatile int guest_rc = -999, guest_fd = -1, guest_errno = 0;
static volatile int injected_mode = -1;
static char injected_link[256];
static char injected_data[16];

static void *guest_main(void *p) {
    (void)p;
    int fd = (int)syscall(SYS_openat, AT_FDCWD, gpath, gflags, 0);
    if (fd < 0) { guest_errno = errno; guest_rc = -1; return NULL; }
    guest_fd = fd;
    struct stat st;
    if (fstat(fd, &st) == 0) injected_mode = st.st_mode;
    char lnk[64]; snprintf(lnk, sizeof lnk, "/proc/self/fd/%d", fd);
    (void)readlink(lnk, injected_link, sizeof injected_link - 1);
    ssize_t n = read(fd, injected_data, sizeof injected_data - 1);
    guest_rc = n < 0 ? -errno : 0;
    close(fd);
    return NULL;
}

static void *installer_main(void *p) {
    (void)p;
    struct sock_filter code[] = {
        BPF_STMT(BPF_LD|BPF_W|BPF_ABS, offsetof(struct seccomp_data, nr)),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K, SYS_openat, 0, 1),
        BPF_STMT(BPF_RET|BPF_K, SECCOMP_RET_USER_NOTIF),
        BPF_STMT(BPF_RET|BPF_K, SECCOMP_RET_ALLOW),
    };
    struct sock_fprog prog = { .len = (unsigned short)(sizeof(code)/sizeof(code[0])), .filter = code };
    prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0);
    listener = (int)syscall(SYS_seccomp, SECCOMP_SET_MODE_FILTER, SECCOMP_FILTER_FLAG_NEW_LISTENER, &prog);
    if (listener < 0) return NULL;
    pthread_t t; pthread_create(&t, NULL, guest_main, NULL); pthread_join(t, NULL);
    return NULL;
}

int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "usage: %s <mode: life|order> <abs path> [flags]\n", argv[0]); return 2; }
    int mode_life = !strcmp(argv[1], "life");
    gpath = argv[2];
    gflags = argc > 3 ? (int)strtol(argv[3], NULL, 0) : 0;
    int rootfd = open("/data/local/tmp/groot", O_PATH|O_DIRECTORY|O_CLOEXEC);
    pthread_t it; pthread_create(&it, NULL, installer_main, NULL);
    while (listener == -2) usleep(1000);
    if (listener < 0) { printf("listener failed errno=%d\n", errno); return 1; }
    struct pollfd pfd = { .fd = listener, .events = POLLIN };
    if (poll(&pfd, 1, 3000) <= 0) { printf("poll failed errno=%d\n", errno); return 1; }
    struct seccomp_notif req; memset(&req, 0, sizeof req);
    if (ioctl(listener, SECCOMP_IOCTL_NOTIF_RECV, &req) < 0) { printf("recv failed errno=%d\n", errno); return 1; }
    printf("req id=%llu path_args=%llx flags=%llx\n", (unsigned long long)req.id,
           (unsigned long long)req.data.args[1], (unsigned long long)req.data.args[2]);

    char relay[64]; snprintf(relay, sizeof relay, "%s", gpath + strlen("/guest/"));
    int src = openat(rootfd, relay, (int)req.data.args[2] | O_NOFOLLOW | O_CLOEXEC, 0);
    printf("src=%d errno=%d\n", src, errno);

    struct seccomp_notif_resp resp; memset(&resp, 0, sizeof resp); resp.id = req.id;
    if (!mode_life) {
        resp.error = -EIO;
        errno = 0;
        int s = ioctl(listener, SECCOMP_IOCTL_NOTIF_SEND, &resp);
        printf("EARLY SEND rc=%d errno=%d\n", s, errno);
        struct seccomp_notif_addfd addfd; memset(&addfd, 0, sizeof addfd);
        addfd.id = req.id; addfd.srcfd = (uint32_t)src; addfd.newfd_flags = O_CLOEXEC;
        errno = 0;
        int tf = ioctl(listener, SECCOMP_IOCTL_NOTIF_ADDFD, &addfd);
        printf("ADDFD AFTER SEND rc=%d errno=%d\n", tf, errno);
        close(src);
        pthread_join(it, NULL);
        return 0;
    }

    struct seccomp_notif_addfd addfd; memset(&addfd, 0, sizeof addfd);
    addfd.id = req.id; addfd.srcfd = (uint32_t)src; addfd.newfd_flags = O_CLOEXEC;
    errno = 0;
    int tf = ioctl(listener, SECCOMP_IOCTL_NOTIF_ADDFD, &addfd);
    int tf_errno = errno;
    printf("ADDFD rc=%d errno=%d; closing src now\n", tf, tf_errno);
    close(src);
    resp.val = tf; resp.error = 0;
    errno = 0;
    int s = ioctl(listener, SECCOMP_IOCTL_NOTIF_SEND, &resp);
    printf("SEND rc=%d errno=%d\n", s, errno);
    pthread_join(it, NULL);
    printf("guest rc=%d errno=%d fd=%d injected_mode=0%o link='%s' data='%s'\n",
           guest_rc, guest_errno, guest_fd, injected_mode, injected_link, injected_data);
    return 0;
}
