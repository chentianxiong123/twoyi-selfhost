#include <string.h>
#include <unistd.h>

int main(int argc, char **args) {
    char *target = argc == 2 && !strcmp(args[1], "posttrap")
            ? "/system/bin/exec-path-trap" : "/system/bin/exec-exit";
    char *const argv[] = {target, NULL};
    char *const envp[] = {"PATH=/system/bin", NULL};
    execve(target, argv, envp);
    return 99;
}
