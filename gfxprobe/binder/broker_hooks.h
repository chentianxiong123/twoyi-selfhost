// Authentication belongs to the launcher/registry, never the client-supplied UID.
#pragma once
#include <sys/socket.h>
#include <sys/stat.h>
int ac_authenticated_uid(int pid, int fallback);
void ac_broker_ready(void);
static int ac_peer(int fd, int pid) {
    struct ucred peer;
    socklen_t size = sizeof(peer);
    return !getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &size) &&
        size == sizeof(peer) && peer.pid == pid && pid > 0 && peer.uid == getuid();
}
static int ac_memfd(int fd, off_t minimum) {
    struct stat st;
    return !fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_size >= minimum;
}
static int ac_thread(int pid, int tid) {
    char path[80];
    if (pid <= 0 || tid <= 0) return 0;
    snprintf(path, sizeof(path), "/proc/%d/task/%d/stat", pid, tid);
    return !access(path, F_OK);
}
