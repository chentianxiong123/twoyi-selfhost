// Independent guest app GPU connections. SF keeps its own existing channel.
#define _GNU_SOURCE
#include "app_render.h"
#include "endpoint.h"
#include "frame_protocol.h"
#include <errno.h>
#include <pthread.h>
#include <stddef.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

enum { APP_RENDER_CLIENTS = 8 };
typedef struct {
    pthread_t thread;
    int fd, journal;
    pid_t pid;
    int uid;
    bool started, finished;
} AppRenderClient;
struct AppRenderGroup {
    int journal;
    const GuestIdentities *identities;
    AppRenderClient clients[APP_RENDER_CLIENTS];
};

static void *serve(void *opaque) {
    AppRenderClient *client = opaque;
    const size_t header = offsetof(RenderMessage, data);
    unsigned commands = 0;
    for (;;) {
        RenderMessage m = {0};
        size_t bytes = 0;
        int fds[MAX_FDS];
        int count = receive_message(client->fd, &m, sizeof(m), &bytes, fds, MAX_FDS);
        for (int i = 0; i < count; ++i) close(fds[i]);
        if (count < 0 && errno == ETIMEDOUT) continue;
        if (count < 0 || !bytes) break;
        // The app endpoint cannot post SF's targets or impersonate imported
        // windows. Producer buffer binding will be added with its own FD check.
        bool ok = !count && bytes >= header && m.size <= RENDER_BYTES && bytes == header + m.size &&
                  m.op != BIND_TARGET && m.op != SEAL_TARGET && m.op != POST_TARGET &&
                  local_render(NULL, &m);
        if (!ok) {
            dprintf(client->journal, "app gpu rejected pid=%d uid=%d op=%u bytes=%zu fds=%d args=%u,%u,%u,%u\n",
                    client->pid, client->uid, bytes >= header ? m.op : 0, bytes, count,
                    m.a[0], m.a[1], m.a[2], m.a[3]);
            break;
        }
        ++commands;
        if (commands == 1 || m.op == CONTEXT)
            dprintf(client->journal, "app gpu pid=%d uid=%d op=%u result=%u\n",
                    client->pid, client->uid, m.op, m.a[0]);
        if (send(client->fd, &m, header + m.size, MSG_NOSIGNAL) != (ssize_t)(header + m.size)) break;
    }
    shutdown(client->fd, SHUT_RDWR);
    local_render_close();
    dprintf(client->journal, "app gpu closed pid=%d uid=%d commands=%u\n", client->pid, client->uid, commands);
    __atomic_store_n(&client->finished, true, __ATOMIC_RELEASE);
    return NULL;
}

AppRenderGroup *app_render_open(int journal, const GuestIdentities *identities) {
    AppRenderGroup *group = calloc(1, sizeof(*group));
    if (group) { group->journal = journal; group->identities = identities; }
    return group;
}

bool app_render_accept(AppRenderGroup *group, int listener) {
    int fd = accept4(listener, NULL, NULL, SOCK_CLOEXEC);
    if (fd < 0) return errno == EINTR || errno == EAGAIN;
    struct ucred peer;
    socklen_t size = sizeof(peer);
    int uid = -1;
    if (!getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &size) && size == sizeof(peer) && peer.uid == getuid())
        uid = guest_identity_uid(group->identities, peer.pid, -1);
    if (uid < 10000 && uid != 1000) {
        dprintf(group->journal, "app gpu unauthenticated peer\n");
        close(fd); return true;
    }
    for (unsigned i = 0; i < APP_RENDER_CLIENTS; ++i) {
        AppRenderClient *client = &group->clients[i];
        if (client->started && __atomic_load_n(&client->finished, __ATOMIC_ACQUIRE)) {
            pthread_join(client->thread, NULL);
            close(client->fd);
            client->started = false;
        }
        if (client->started) continue;
        *client = (AppRenderClient){.fd=fd, .journal=group->journal, .pid=peer.pid, .uid=uid};
        struct timeval timeout = {.tv_sec=2};
        if (setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout))) { close(fd); return false; }
        int error = pthread_create(&client->thread, NULL, serve, client);
        if (error) { close(fd); return false; }
        client->started = true;
        dprintf(group->journal, "app gpu accepted pid=%d uid=%d slot=%u\n", peer.pid, uid, i);
        return true;
    }
    dprintf(group->journal, "app gpu capacity reached\n");
    close(fd); return true;
}

void app_render_close(AppRenderGroup *group) {
    if (!group) return;
    for (unsigned i = 0; i < APP_RENDER_CLIENTS; ++i)
        if (group->clients[i].started) shutdown(group->clients[i].fd, SHUT_RDWR);
    for (unsigned i = 0; i < APP_RENDER_CLIENTS; ++i) if (group->clients[i].started) {
        pthread_join(group->clients[i].thread, NULL);
        close(group->clients[i].fd);
    }
    free(group);
}
