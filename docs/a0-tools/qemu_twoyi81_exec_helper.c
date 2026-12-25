/* Native x86_64 diagnostic helper selected by the old guest's TYLOADER.
 * Re-enters QEMU for a guest exec; not an Android product runtime.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

int main(int argc, char **argv) {
    const char *qemu = getenv("T81_QEMU");
    const char *root = getenv("T81_ROOT");
    if (!qemu || !root || argc < 1 || !argv[0] || argv[0][0] != '/') {
        fprintf(stderr, "t81-helper: require T81_QEMU, T81_ROOT, absolute argv[0]\n");
        return 125;
    }
    size_t root_len = strlen(root);
    const char *guest = argv[0];
    int already_rooted = strncmp(guest, root, root_len) == 0 && guest[root_len] == '/';
    char *path = NULL;
    if (asprintf(&path, "%s%s", already_rooted ? "" : root, guest) < 0) {
        perror("t81-helper: asprintf");
        return 125;
    }
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) {
        fprintf(stderr, "t81-helper: missing target %s\n", path);
        free(path);
        return 126;
    }
    char **next = calloc((size_t)argc + 9, sizeof(*next));
    if (!next) { perror("t81-helper: calloc"); free(path); return 125; }
    size_t index = 0;
    next[index++] = (char *)qemu;
    next[index++] = "-strace";
    next[index++] = "-L";
    next[index++] = (char *)root;
    next[index++] = "-0";
    next[index++] = argv[0];
    next[index++] = path;
    for (int i = 1; i < argc; ++i) next[index++] = argv[i];
    next[index] = NULL;
    fprintf(stderr, "t81-helper: pid=%ld ppid=%ld target=%s argc=%d\n",
            (long)getpid(), (long)getppid(), path, argc);
    execv(qemu, next);
    int saved_errno = errno;
    fprintf(stderr, "t81-helper: execv QEMU: %s\n", strerror(saved_errno));
    free(next);
    free(path);
    return 126;
}
