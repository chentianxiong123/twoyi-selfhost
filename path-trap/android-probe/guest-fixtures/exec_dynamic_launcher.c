#include <errno.h>
#include <sys/wait.h>
#include <unistd.h>

int main(void) {
    pid_t child = fork();
    if (child < 0) return 97;
    if (!child) {
        char *const argv[] = {"exec-dynamic-return", "m4-arg", NULL};
        char *const envp[] = {"PATH=/system/bin", "M4_TEST=guest", NULL};
        execve("/system/bin/exec-dynamic-return", argv, envp);
        _exit(98);
    }
    int status;
    pid_t w;
    do { w = waitpid(child, &status, 0); } while (w < 0 && errno == EINTR);
    if (w != child || !WIFEXITED(status)) return 96;
    return WEXITSTATUS(status);
}
