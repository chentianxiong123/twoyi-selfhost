// Hosted client side of Binder's FDA ownership contract. Included after the
// pinned client's table/lock definitions. Ordinary BINDER_TYPE_FD is caller-owned;
// FDA descriptors belong to the delivered transaction until BC_FREE_BUFFER.
#pragma once

struct ac_fda_fd {
    struct ac_fda_fd *next;
    uint64_t buffer, end;
    int fd;
};

static void ac_fda_clear_locked(struct binder_slot *s) {
    while (s->fda) {
        struct ac_fda_fd *f = s->fda;
        s->fda = f->next;
        if (s->owner == tawc_getpid()) tawc_close(f->fd);
        free(f);
    }
}

// Detach before sending frees: another receiving thread may get the very same
// buffer offset as soon as the broker consumes BC_FREE_BUFFER. Closing by offset
// after the roundtrip would then also close that new transaction's descriptors.
// Keep descriptors open until sendmsg has transferred any outgoing references.
static struct ac_fda_fd *ac_fda_take(struct binder_slot *s, const uint8_t *bc, uint64_t size) {
    struct ac_fda_fd *taken = NULL;
    lock();
    for (uint64_t at = 0; size - at >= 4;) {
        uint32_t cmd;
        memcpy(&cmd, bc + at, 4);
        uint64_t len = _IOC_SIZE(cmd);
        if (len > size - at - 4) break;
        if (cmd == BC_FREE_BUFFER) {
            uint64_t addr;
            memcpy(&addr, bc + at + 4, sizeof(addr));
            struct ac_fda_fd **p = &s->fda;
            while (*p) {
                struct ac_fda_fd *f = *p;
                if (f->buffer != addr) { p = &f->next; continue; }
                *p = f->next;
                f->end = at + 4 + len;
                f->next = taken;
                taken = f;
            }
        }
        at += 4 + len;
    }
    unlock();
    return taken;
}

static void ac_fda_finish(struct binder_slot *s, struct ac_fda_fd *taken, uint64_t consumed) {
    lock();
    while (taken) {
        struct ac_fda_fd *f = taken;
        taken = f->next;
        if (f->end <= consumed) { tawc_close(f->fd); free(f); }
        else { f->next = s->fda; s->fda = f; }
    }
    unlock();
}

// The broker tags FDA fixups with buffer-offset+1 in the formerly reserved pad.
// Record the actual installed FD, never a number re-read from mutable Parcel data.
static long ac_fda_install(struct binder_slot *s, const struct bw_fixup *fx,
                          uint32_t count, const int *fds, int nfds) {
    struct ac_fda_fd *pending = NULL;
    long status = -EPROTO;
    uint64_t seen = 0;
    if (nfds < 0 || nfds > BW_MAX_FDS || count != (uint32_t)nfds) goto fail;
    for (uint32_t i = 0; i < count; ++i) {
        if (fx[i].fd_index >= (uint32_t)nfds || fx[i].offset > BW_BUFFER_SIZE - 4 ||
                (seen & (UINT64_C(1) << fx[i].fd_index))) goto fail;
        seen |= UINT64_C(1) << fx[i].fd_index;
        if (!fx[i].pad) continue;
        uint64_t off = fx[i].pad - 1;
        if (off >= BW_BUFFER_SIZE || fx[i].offset < off || off >= s->map_size) goto fail;
        struct ac_fda_fd *f = malloc(sizeof(*f));
        if (!f) { status = -ENOMEM; goto fail; }
        *f = (struct ac_fda_fd){.next=pending, .buffer=s->map_base+off, .fd=fds[fx[i].fd_index]};
        pending = f;
    }
    lock();
    while (pending) {
        struct ac_fda_fd *f = pending;
        pending = f->next;
        f->next = s->fda;
        s->fda = f;
    }
    unlock();
    return 0;
fail:
    while (pending) { struct ac_fda_fd *f = pending; pending = f->next; free(f); }
    for (int i = 0; i < nfds; ++i) tawc_close(fds[i]);
    return status;
}
