#include <fcntl.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/mman.h>
#include <sys/types.h>
#include <unistd.h>
#include <linux/android/binder.h>

extern int virtual_binder_open(const char *path, int flags);
extern int virtual_binder_ioctl(int fd, unsigned long request, ...);
extern void *virtual_binder_mmap(void *address, size_t length, int prot,
                                int flags, int fd, off_t offset);

static void say(const char *s, size_t n) { (void)write(STDOUT_FILENO, s, n); }

int main(int argc, char **argv, char **envp) {
    (void)argc; (void)argv; (void)envp;
    static const char open_fail[] = "VBINDER_OPEN_FAIL\n";
    static const char version_fail[] = "VBINDER_VERSION_FAIL\n";
    static const char mmap_fail[] = "VBINDER_MMAP_FAIL\n";
    static const char ok[] = "VBINDER_OPEN_VERSION_MMAP_OK\n";
    struct binder_version version = {0};
    int fd = virtual_binder_open("/dev/vbinder", O_RDWR | O_CLOEXEC);
    if (fd < 0) { say(open_fail, sizeof(open_fail)-1); return 2; }
    if (virtual_binder_ioctl(fd, BINDER_VERSION, &version) < 0) {
        say(version_fail, sizeof(version_fail)-1); return 3;
    }
    void *map = virtual_binder_mmap(NULL, 1024 * 1024, PROT_READ, MAP_PRIVATE, fd, 0);
    if (map == MAP_FAILED) { say(mmap_fail, sizeof(mmap_fail)-1); return 4; }
    say(ok, sizeof(ok)-1);
    return 0;
}
