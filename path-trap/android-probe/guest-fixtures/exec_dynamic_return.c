#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char **argv) {
    if (argc != 2 || strcmp(argv[0], "exec-dynamic-return") ||
        strcmp(argv[1], "m4-arg")) return 91;
    const char *value = getenv("M4_TEST");
    if (!value || strcmp(value, "guest")) return 92;
    int fd = open("/system/bin/exec-dynamic-launcher", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 93;
    char magic[4];
    ssize_t n = read(fd, magic, sizeof(magic));
    close(fd);
    if (n != sizeof(magic) || memcmp(magic, "\177ELF", 4)) return 94;
    return 7;
}
