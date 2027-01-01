#!/usr/bin/env python3
"""Build the pinned public Binder backend and our standalone ABI adapter.

Only Binder sources are used; no upstream loader, image or graphics stack.
Verified upstream inputs and transformed copies stay in the local cache/out.
"""
import argparse
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import urllib.request

HERE = Path(__file__).resolve().parent
COMMIT = '99f64b19a62500f03ee3b82175fe06ebcf54299c'
DEFAULT = Path('/mnt/shared/ref-project/virtualization/twoyi/source-evidence/wayondroid-99f64b19/tawcroot')
HASHES = {
    'src/binder.c': 'dd022b3a357a88bb862a135e7fe915d2b0c002d47a58827830cd63c9b86e0079',
    'binderd/binderd.c': 'f7174d6bbd6aad0b0f44395d003a39d724aaf9eea0ecc8baace39211cd2677d1',
    'include/binder_wire.h': '29b474cf24402eee3a3f3352d3e349432a467823ec25da491d244401ae58fb47',
    'include/errno_neg.h': 'b1ded269e6ceb3d3c5ac7ed3fcf9c730ae9e17a3bbc0bd9ddb3885954bbcfb4f',
    'LICENSE.MIT': '9d3d5eaf56a806858bc38364d32aae696b6a94d5746f4b24d050ef4cfcbe02ad',
}

def replace(text, before, after):
    if text.count(before) != 1:
        raise RuntimeError('Pinned Binder patch is ambiguous: ' + repr(before[:100]))
    return text.replace(before, after)

def prepare(source, out):
    cache = Path.home() / '.cache/android-container/binder' / COMMIT
    for name, digest in HASHES.items():
        target = cache / name
        if not target.exists():
            target.parent.mkdir(parents=True, exist_ok=True)
            if (source / name).is_file():
                data = (source / name).read_bytes()
            else:
                url = f'https://raw.githubusercontent.com/yoro1836/wayondroid/{COMMIT}/tawcroot/{name}'
                with urllib.request.urlopen(url, timeout=30) as response:
                    data = response.read()
            if hashlib.sha256(data).hexdigest() != digest:
                raise RuntimeError('Upstream SHA mismatch: ' + name)
            target.write_bytes(data)
        if hashlib.sha256(target.read_bytes()).hexdigest() != digest:
            raise RuntimeError('Cached upstream SHA mismatch: ' + name)
    out.mkdir(parents=True, exist_ok=True)
    for name in ('binder_wire.h', 'errno_neg.h'):
        shutil.copyfile(cache / 'include' / name, out / name)
    shutil.copyfile(cache / 'LICENSE.MIT', out / 'LICENSE.wayondroid')
    client = (cache / 'src/binder.c').read_text()
    start = client.index('#include "binder.h"')
    end = client.index('#define AF_UNIX_')
    client = client[:start] + '#include "binder_wire.h"\n' + client[end:]
    client = replace(client, 'return pid == tawcroot_namespace.init_pid ? 1 : (int32_t)pid;',
                     'return (int32_t)pid;')
    start = client.index('static const struct tawcroot_bind *binderfs_bind')
    end = client.index('\n\tlong mem = new_memfd', start)
    client = client[:start] + '''long tawcroot_binder_open(int dirfd, const char *path, int flags)
{
    (void)dirfd;
    if (path && !strcmp(path, "/dev/vbinder")) path = "/dev/binder";
    const char *name = path ? device_name(path) : NULL;
    if (!name) return -EINVAL;
    const char *dir = broker_dir();
    struct k_sockaddr_un sa = { .family = AF_UNIX_ };
    int length = snprintf(sa.path, sizeof(sa.path), "%s/%s", dir, name);
    if (length < 0 || (size_t)length >= sizeof(sa.path)) return -ENAMETOOLONG;
    long sock = TAWC_RAW(SYS_socket, AF_UNIX_, SOCK_SEQPACKET_ | SOCK_CLOEXEC_, 0, 0, 0, 0);
    if (sock < 0) return sock;
    long rv;
    for (unsigned attempt = 0;; ++attempt) {
        rv = TAWC_RAW(SYS_connect, sock, (long)&sa, sizeof(sa), 0, 0, 0);
        if ((rv != -ENOENT && rv != -ECONNREFUSED) || attempt == 199) break;
        struct timespec delay = {.tv_nsec = 10000000};
        nanosleep(&delay, NULL);
    }
    if (rv < 0) { tawc_close((int)sock); return rv; }
''' + client[end:]
    client = client[:client.index('\nvoid tawcroot_binder_register(void)')] + '\n'
    # The hosted ABI calls from ordinary native code, with no trapped guest
    # signal context. recvmsg itself can wait for BW_DONE; a preceding ppoll
    # adds a syscall to every transaction, reply and buffer release. Keep the
    # original signalfd/BW_CANCEL wait when a handler context is supplied.
    client = replace(client, '\tint cancelled = 0;\n\tfor (;;) {',
                     '\tint cancelled = 0;\n\twhile (uc) {')
    client = replace(client, '\tlong n = recv_msg(t->sock, &m, fds, nfds, BW_MAX_FDS, 0);',
                     '\tlong n;\n\tdo { n = recv_msg(t->sock, &m, fds, nfds, BW_MAX_FDS, 0); }\n'
                     '\twhile (n == TAWC_EINTR);')
    client = replace(client, '\tuint8_t *alias;       /* our RW view of the buffer */',
                     '\tuint8_t *alias;       /* our RW view of the buffer */\n'
                     '\tstruct ac_fda_fd *fda; /* transaction-owned FDA descriptors */')
    client = replace(client, '/* ---- open --------------------------------------------------------------- */',
                     '#include "fda_lifetime.h"\n\n'
                     '/* ---- open --------------------------------------------------------------- */')
    client = replace(client, '\tif (s->alias) tawc_munmap(s->alias, BW_BUFFER_SIZE);',
                     '\tac_fda_clear_locked(s);\n\tif (s->alias) tawc_munmap(s->alias, BW_BUFFER_SIZE);')
    client = replace(client, '\tlong rv = round_trip(t, nsend, &nfds, uc);\n\tif (rv) return rv;',
                     '\tstruct ac_fda_fd *taken = ac_fda_take(s, bc, rq->write_size);\n'
                     '\tlong rv = round_trip(t, nsend, &nfds, uc);\n'
                     '\tconst struct bw_response *done = (const void *)(stage + BW_STAGE_REQ);\n'
                     '\tac_fda_finish(s, taken, rv ? 0 : done->write_consumed);\n'
                     '\tif (rv) return rv;')
    client = replace(client, '\tfor (uint32_t i = 0; i < r->nfixups && i < BW_MAX_FDS; i++) {',
                     '\tlong ownership = ac_fda_install(s, fx, r->nfixups, fds, nfds);\n'
                     '\tif (ownership) return ownership;\n'
                     '\tfor (uint32_t i = 0; i < r->nfixups && i < BW_MAX_FDS; i++) {')
    (out / 'client.inc').write_text(client)
    broker = (cache / 'binderd/binderd.c').read_text()
    broker = replace(broker, '#include "binder_wire.h"', '#include "binder_wire.h"\n#include "broker_hooks.h"')
    broker = replace(broker, 'int main(int argc, char **argv)', 'int ac_broker_main(int argc, char **argv)')
    start = broker.index('\tsignal(SIGPIPE, SIG_IGN);')
    end = broker.index('\n\tlist_init(&g_procs);', start)
    broker = broker[:start] + broker[end:]
    broker = replace(broker, 'else unlink(sa.sun_path);', '/* A live/stale endpoint is an explicit startup error. */')
    broker = replace(broker, 'nfds != 1) {', 'nfds != 1 || !ac_peer(c->fd, m.host_pid) ||\n'
                     '\t    !ac_memfd(fds[0], BW_BUFFER_SIZE)) {')
    broker = replace(broker, 'p->guest_pid = m.guest_pid;\n\tp->euid = m.euid;',
                     'p->guest_pid = m.host_pid;\n\tp->euid = !strcmp(x->name, "hwbinder") ? '
                     '(int)getuid() : ac_authenticated_uid(m.host_pid, getuid());')
    broker = replace(broker, 'p->guest_pid = rq.guest_pid;\n\tp->euid = rq.euid;',
                     'p->guest_pid = p->host_pid;\n\tp->euid = !strcmp(p->ctx->name, "hwbinder") ? '
                     '(int)getuid() : ac_authenticated_uid(p->host_pid, getuid());')
    broker = replace(broker, 'nfds != 2) {', 'nfds != 2 || !ac_thread(p->host_pid, m.tid) ||\n'
                     '\t    !ac_memfd(fds[1], BW_STAGE_SIZE)) {')
    broker = replace(broker, 'if (rq.total > BW_STAGE_REQ || rq.write_size > rq.total - sizeof rq) {',
                     'if (rq.total < sizeof rq || rq.total > BW_STAGE_REQ || rq.write_size > rq.total - sizeof rq) {')
    broker = replace(broker, '\tif (rf) fclose(rf);', '\tif (rf) fclose(rf);\n\tac_broker_ready();')
    broker = replace(broker, '\tuint64_t fd_off[BW_MAX_FDS];',
                     '\tuint64_t fd_off[BW_MAX_FDS];\n\tuint32_t fd_fda[BW_MAX_FDS];')
    broker = replace(broker, '\tbool delivered;             /* user may BC_FREE_BUFFER it */',
                     '\tbool delivered;             /* user may BC_FREE_BUFFER it */\n'
                     '\tbool fda;                   /* free must return for deferred FD close */')
    broker = replace(broker, '\t\t\t\tt->fds[t->nfds] = fd;\n'
                     '\t\t\t\tt->fd_off[t->nfds++] = slots[fa.parent].off + fa.parent_offset + k * 4;',
                     '\t\t\t\tt->fds[t->nfds] = fd;\n'
                     '\t\t\t\tb->fda = true;\n'
                     '\t\t\t\tt->fd_fda[t->nfds] = (uint32_t)(b->off + 1);\n'
                     '\t\t\t\tt->fd_off[t->nfds++] = slots[fa.parent].off + fa.parent_offset + k * 4;')
    broker = replace(broker, '\t\to->fixups[o->nfds].fd_index = (uint32_t)o->nfds;',
                     '\t\to->fixups[o->nfds].fd_index = (uint32_t)o->nfds;\n'
                     '\t\to->fixups[o->nfds].pad = t->fd_fda[i];')
    broker = replace(broker, '\trelease_buffer(p, b, (size_t)-1);\n\tfree_buffer(p, b);',
                     '\tif (b->fda) th->need_return = true;\n'
                     '\trelease_buffer(p, b, (size_t)-1);\n\tfree_buffer(p, b);')
    (out / 'broker.c').write_text(broker)

def main():
    parser = argparse.ArgumentParser(__doc__)
    parser.add_argument('mode', choices=('host', 'ndk', 'all'), nargs='?', default='all')
    parser.add_argument('--source', type=Path, default=DEFAULT)
    parser.add_argument('--sanitize', action='store_true', help='host ASan/UBSan build')
    args = parser.parse_args()
    base = HERE.parent / 'out/binder'
    prepare(args.source, base / 'generated')
    for mode in (('host', 'ndk') if args.mode == 'all' else (args.mode,)):
        dest = base / (mode + '-asan' if args.sanitize and mode == 'host' else mode)
        dest.mkdir(parents=True, exist_ok=True)
        compiler = 'cc'
        if mode == 'ndk':
            ndk = Path(os.environ.get('ANDROID_NDK_HOME', '/usr/local/android-sdk/ndk/28.2.13676358'))
            compiler = str(ndk / 'toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android33-clang')
        command = [compiler, '-std=gnu11', '-O2', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
                   '-fPIC', '-shared', '-Wl,-z,defs', '-Wl,-z,global', '-Wl,-Bsymbolic-functions',
                   '-Wl,-soname,libcontainer_binder.so', f'-Wl,--version-script={HERE}/exports.map',
                   '-I' + str(HERE), '-I' + str(base / 'generated'), str(HERE / 'guest.c'),
                   str(base / 'generated/broker.c'), '-ldl', '-pthread', '-o', str(dest / 'libcontainer_binder.so')]
        if args.sanitize and mode == 'host':
            command[1:1] = ['-fsanitize=address,undefined', '-fno-sanitize=alignment', '-fno-sanitize-recover=all']
        print('Build', mode, flush=True)
        subprocess.run(command, check=True)

if __name__ == '__main__':
    main()
