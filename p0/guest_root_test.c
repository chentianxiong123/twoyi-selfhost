#define _GNU_SOURCE
#include "guest_root.h"

#include <errno.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static void fail(const char *what) { perror(what); exit(1); }
static void write_file(int dirfd, const char *name, const char *text) {
    int fd = openat(dirfd, name, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) fail(name);
    size_t n = strlen(text);
    if (write(fd, text, n) != (ssize_t)n) fail("write");
    close(fd);
}
static void expect_text(int root, const char *path, const char *expected) {
    int fd = guest_root_open(root, path, O_RDONLY, 0);
    if (fd < 0) fail(path);
    char buf[64] = {0};
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n != (ssize_t)strlen(expected) || memcmp(buf, expected, (size_t)n) != 0) {
        fprintf(stderr, "mismatch %s: got %.*s\n", path, (int)n, buf); exit(1);
    }
}
static int open_fd_count(void) {
    DIR *dir = opendir("/proc/self/fd");
    if (!dir) fail("opendir /proc/self/fd");
    int count = 0;
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL)
        if (entry->d_name[0] != '.') ++count;
    closedir(dir);
    return count;
}
int main(void) {
    char templ[] = "/tmp/guest-root.XXXXXX";
    char *dir = mkdtemp(templ);
    if (!dir) fail("mkdtemp");
    char sub[256], nested[256];
    snprintf(sub, sizeof(sub), "%s/sub", dir);
    snprintf(nested, sizeof(nested), "%s/sub/nested", dir);
    if (mkdir(sub, 0700) < 0 || mkdir(nested, 0700) < 0) fail("mkdir");
    int root = open(dir, O_PATH | O_DIRECTORY | O_CLOEXEC);
    if (root < 0) fail("open root");
    write_file(root, "plain", "root-ok");
    int subfd = openat(root, "sub", O_PATH | O_DIRECTORY | O_CLOEXEC);
    if (subfd < 0) fail("open sub");
    write_file(subfd, "value", "sub-ok");
    int nestedfd = openat(subfd, "nested", O_PATH | O_DIRECTORY | O_CLOEXEC);
    if (nestedfd < 0) fail("open nested");
    write_file(nestedfd, "deep", "deep-ok");
    close(nestedfd);
    if (symlinkat("plain", root, "relative") < 0 || symlinkat("/plain", root, "absolute") < 0 ||
        symlinkat("../plain", subfd, "up") < 0 || symlinkat("/", root, "rootlink") < 0 ||
        symlinkat("../../etc/passwd", root, "escape") < 0) fail("symlink");
    expect_text(root, "/plain", "root-ok");
    expect_text(root, "/relative", "root-ok");
    expect_text(root, "/absolute", "root-ok");
    expect_text(root, "/sub/../plain", "root-ok");
    expect_text(root, "/sub/up", "root-ok");
    int fd_count_before = open_fd_count();
    for (int i = 0; i < 64; ++i) expect_text(root, "/sub/nested/deep", "deep-ok");
    int fd_count_after = open_fd_count();
    if (fd_count_after != fd_count_before) {
        fprintf(stderr, "fd leak on repeated deep path: before=%d after=%d\n", fd_count_before, fd_count_after);
        return 1;
    }
    int dirfd = guest_root_open(root, "/sub/", O_RDONLY, 0);
    if (dirfd < 0) fail("trailing slash directory");
    close(dirfd);
    errno = 0;
    if (guest_root_open(root, "/plain/", O_RDONLY, 0) >= 0 || errno != ENOTDIR) {
        fprintf(stderr, "trailing slash accepted non-directory errno=%d\n", errno); return 1;
    }
    int fd = guest_root_open(root, "/rootlink/sub/value", O_RDONLY, 0);
    if (fd < 0) fail("rootlink");
    close(fd);
    errno = 0;
    if (guest_root_open(root, "/../../etc/passwd", O_RDONLY, 0) >= 0 || errno != EACCES) {
        fprintf(stderr, "escape was not rejected errno=%d\n", errno); return 1;
    }
    errno = 0;
    if (guest_root_open(root, "/escape", O_RDONLY, 0) >= 0 || errno != EACCES) {
        fprintf(stderr, "escaping symlink was not rejected errno=%d\n", errno); return 1;
    }
    errno = 0;
    if (guest_root_open(root, "/plain", O_CREAT | O_WRONLY, 0600) >= 0 || errno != ENOTSUP) {
        fprintf(stderr, "create policy mismatch errno=%d\n", errno); return 1;
    }
    close(subfd); close(root);
    char path[256]; snprintf(path, sizeof(path), "%s/plain", dir); unlink(path);
    snprintf(path, sizeof(path), "%s/sub/value", dir); unlink(path);
    snprintf(path, sizeof(path), "%s/sub/nested/deep", dir); unlink(path);
    snprintf(path, sizeof(path), "%s/sub/up", dir); unlink(path);
    snprintf(path, sizeof(path), "%s/relative", dir); unlink(path);
    snprintf(path, sizeof(path), "%s/absolute", dir); unlink(path);
    snprintf(path, sizeof(path), "%s/rootlink", dir); unlink(path);
    snprintf(path, sizeof(path), "%s/escape", dir); unlink(path);
    snprintf(path, sizeof(path), "%s/sub/nested", dir); rmdir(path);
    snprintf(path, sizeof(path), "%s/sub", dir); rmdir(path);
    rmdir(dir);
    puts("GUEST_ROOT_PASS");
    return 0;
}
