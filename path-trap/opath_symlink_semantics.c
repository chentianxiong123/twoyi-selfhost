// Kernel semantics probe: can an O_PATH|O_NOFOLLOW symlink fd be reproduced
// by a non-O_PATH fd? This is the question that decides whether the
// seccomp USER_NOTIF/ADDFD broker can serve the linker's O_PATH walk.
//
// Run on device as root (diagnostic only). No seccomp here: this isolates the
// fd semantics, which are the same for every UID. The ADDFD rejection of
// O_PATH is already proven separately (fget() masks FMODE_PATH).
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void show(const char *tag, int fd, int err) {
    if (fd < 0) {
        printf("%s: fd=-1 errno=%d (%s)\n", tag, err, strerror(err));
        return;
    }
    struct stat st;
    memset(&st, 0, sizeof(st));
    int frc = fstat(fd, &st);
    char buf[256];
    memset(buf, 0, sizeof(buf));
    errno = 0;
    ssize_t n = readlinkat(fd, "", buf, sizeof(buf) - 1);
    int rerr = errno;
    printf("%s: fd=%d fstat=%d mode=%06o islnk=%d readlink=%zd errno=%d target=%s\n",
           tag, fd, frc, frc == 0 ? (unsigned)st.st_mode : 0,
           frc == 0 ? S_ISLNK(st.st_mode) : -1, n, rerr, n > 0 ? buf : "-");
}

int main(int argc, char **argv) {
    const char *dir = argc > 1 ? argv[1] : "/data/local/tmp/opath-symlink-test";
    char target[512], link[512];
    if (mkdir(dir, 0700) < 0 && errno != EEXIST) { perror("mkdir"); return 2; }
    snprintf(target, sizeof(target), "%s/target", dir);
    snprintf(link, sizeof(link), "%s/link", dir);
    int t = open(target, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (t < 0) { perror("open target"); return 2; }
    if (write(t, "x", 1) < 0) { perror("write"); return 2; }
    close(t);
    unlink(link);
    if (symlink("target", link) < 0) { perror("symlink"); return 2; }

    printf("link=%s -> %s\n", link, "target");
    errno = 0; int a = open(link, O_PATH | O_NOFOLLOW | O_CLOEXEC); int ae = errno;
    show("A O_PATH|O_NOFOLLOW      ", a, ae);
    errno = 0; int b = open(link, O_RDONLY | O_NOFOLLOW | O_CLOEXEC); int be = errno;
    show("B O_RDONLY|O_NOFOLLOW    ", b, be);
    errno = 0; int c = open(link, O_RDONLY | O_CLOEXEC); int ce = errno;
    show("C O_RDONLY (follow)      ", c, ce);
    errno = 0; int d = open(link, O_PATH | O_CLOEXEC); int de = errno;
    show("D O_PATH (follow)        ", d, de);

    printf("VERDICT A_can_be_addfd=no(O_PATH rejected by fget) "
           "B_is_ELOOP=%d C_loses_symlink=%d D_loses_symlink=%d\n",
           b < 0 && be == ELOOP, c >= 0, d >= 0);
    return 0;
}
