// Real kernel user-copy faults, including Chromium-style process_vm denial.
#include "compat.h"
#include "copy_filter_test.h"
#include <stdio.h>
#include <sys/wait.h>

static int next_fd(void) {
    int fd = open("/dev/null", O_RDONLY | O_CLOEXEC);
    assert(fd >= 0 && !close(fd));
    return fd;
}

static void exercise(void) {
    unsigned char source[65536], target[sizeof(source)];
    for (size_t i = 0; i < sizeof(source); ++i) source[i] = (unsigned char)(i * 37 + 17);
    assert(!tawc_copy_from_guest(target, sizeof(source), source));
    assert(!memcmp(source, target, sizeof(source)));
    memset(target, 0, sizeof(target));
    assert(!tawc_copy_to_guest(target, source, sizeof(source)));
    assert(!memcmp(source, target, sizeof(source)));
    assert(!tawc_copy_to_guest((void *)1, (void *)1, 0));
    assert(!tawc_copy_from_guest((void *)1, 0, (void *)1));
    int first = next_fd();
    long page = sysconf(_SC_PAGESIZE);
    unsigned char *guard = mmap(NULL, 2 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    assert(guard != MAP_FAILED);
    memset(guard, 0x5a, page);
    assert(!mprotect(guard + page, page, PROT_NONE));
    for (unsigned i = 0; i < 96; ++i) {
        assert(tawc_copy_from_guest(target, 1, (void *)1) == -EFAULT);
        assert(tawc_copy_to_guest((void *)1, source, 1) == -EFAULT);
        assert(tawc_copy_from_guest(target, 32, guard + page - 16) == -EFAULT);
        assert(tawc_copy_to_guest(guard + page - 16, source, 32) == -EFAULT);
        assert(!tawc_copy_from_guest(target, sizeof(source), source));
        assert(!memcmp(source, target, sizeof(source)));
    }
    assert(!mprotect(guard, page, PROT_READ));
    assert(tawc_copy_to_guest(guard, source, 32) == -EFAULT);
    assert(!tawc_copy_from_guest(target, 32, guard));
    assert(!munmap(guard, 2 * page));
    assert(next_fd() == first);
}

int main(void) {
    alarm(15);
    exercise();
    for (unsigned i = 0; i < 3; ++i) {
        pid_t child = fork();
        assert(child >= 0);
        if (!child) {
            restrict_copy(i == 1 ? EPERM : ENOSYS, i == 2 ? EMFILE : 0);
            if (i == 2) {
                char source = 1, target = 0;
                int first = next_fd();
                assert(tawc_copy_to_guest(&target, &source, 1) == -EFAULT);
                assert(target == 0 && next_fd() == first);
            } else exercise();
            _exit(0);
        }
        int status;
        assert(waitpid(child, &status, 0) == child && WIFEXITED(status) && !WEXITSTATUS(status));
    }
    puts("PASS self-copy / ENOSYS+EPERM filters / 64KiB bytes / bad+guard+readonly pointers / pipe failure / no FD leak");
    return 0;
}
