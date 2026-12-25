/* Static Debian helper inside the disposable bwrap namespace. Keep init's PID. */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    for (int i = 0; i < 2; i++) {
        pid_t pid = fork();
        if (pid < 0) { perror("fork"); return 1; }
        if (pid) continue;
        const char *role = i ? "client" : "server";
        char path[64];
        snprintf(path, sizeof(path), "/capture/vbinder-%s.trace", role);
        int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
        if (fd < 0 || dup2(fd, STDERR_FILENO) < 0) _exit(1);
        close(fd);
        unsetenv("LD_PRELOAD");
        for (int n = 0; n < 500 && access("/dev/vbinder/bcs", F_OK); n++) usleep(10000);
        execl("/qemu", "/qemu", "-strace", "/data/diagnostic-shim", "--root", "/",
              "/data/vbinder-probe", role, (char *)NULL);
        perror("exec qemu");
        _exit(1);
    }
    execv(argv[1], argv + 1);
    perror("exec init");
    return 1;
}
