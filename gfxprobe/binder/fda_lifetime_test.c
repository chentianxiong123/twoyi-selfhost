// Real descriptor checks for partial writes and concurrent buffer-offset reuse.
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/android/binder.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "binder_wire.h"
struct binder_slot { uint64_t map_base, map_size; long owner; struct ac_fda_fd *fda; };
static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static void lock(void) { assert(!pthread_mutex_lock(&mutex)); }
static void unlock(void) { assert(!pthread_mutex_unlock(&mutex)); }
static long tawc_getpid(void) { return getpid(); }
static long tawc_close(int fd) { return close(fd); }
#include "fda_lifetime.h"

int main(void) {
    struct binder_slot s = {.map_base=0x10000000, .map_size=BW_BUFFER_SIZE, .owner=getpid()};
    int p[2]; assert(!pipe2(p, O_CLOEXEC));
    int old = dup(p[1]), normal = dup(p[1]), retained = dup(p[1]);
    assert(old >= 0 && normal >= 0 && retained >= 0);
    struct bw_fixup fx[] = {{.offset=32, .fd_index=0, .pad=1}, {.offset=40, .fd_index=1}};
    int fds[] = {old, normal};
    assert(!ac_fda_install(&s, fx, 2, fds, 2));
    unsigned char bc[12];
    uint32_t cmd = BC_FREE_BUFFER;
    memcpy(bc, &cmd, 4); memcpy(bc+4, &s.map_base, 8);
    struct ac_fda_fd *taken = ac_fda_take(&s, bc, sizeof(bc));
    assert(taken && !s.fda);
    ac_fda_finish(&s, taken, 0); // not consumed: restore, keep both FDs open
    assert(s.fda && fcntl(old, F_GETFD) >= 0);
    taken = ac_fda_take(&s, bc, sizeof(bc));
    assert(taken && !s.fda);
    int newer = dup(p[1]); assert(newer >= 0);
    assert(!ac_fda_install(&s, fx, 1, &newer, 1)); // other thread, same offset
    ac_fda_finish(&s, taken, sizeof(bc));
    assert(fcntl(old, F_GETFD) == -1 && errno == EBADF);
    assert(fcntl(newer, F_GETFD) >= 0 && fcntl(normal, F_GETFD) >= 0 && fcntl(retained, F_GETFD) >= 0);
    taken = ac_fda_take(&s, bc, sizeof(bc));
    ac_fda_finish(&s, taken, sizeof(bc));
    assert(fcntl(newer, F_GETFD) == -1 && errno == EBADF);
    assert(!s.fda);
    int last = dup(p[1]); assert(last >= 0);
    assert(!ac_fda_install(&s, fx, 1, &last, 1));
    lock(); ac_fda_clear_locked(&s); unlock();
    assert(!s.fda && fcntl(last, F_GETFD) == -1 && errno == EBADF);
    close(normal); close(retained); close(p[0]); close(p[1]);
    puts("PASS partial free / concurrent offset reuse / ordinary FD and cloned FDA survive");
}
