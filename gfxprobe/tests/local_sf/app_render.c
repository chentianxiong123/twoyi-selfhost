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

// Threaded WebView uses separate upload/render contexts and one image broker.
// Keep connections bounded independently of the unchanged AHB slot/byte caps.
enum { APP_RENDER_CLIENTS = 16 };
typedef struct {
    pthread_t thread;
    int fd, journal;
    pid_t pid;
    uint64_t start;
    int uid;
    bool started, finished;
    AppCodecGroup *codecs;
} AppRenderClient;
struct AppRenderGroup {
    int journal;
    const GuestIdentities *identities;
    AppCodecGroup *codecs;
    AppRenderClient clients[APP_RENDER_CLIENTS];
};

static void *serve(void *opaque) {
    AppRenderClient *client = opaque;
    app_codec_serve(client->codecs,client->fd,client->pid,client->start,client->journal);
    shutdown(client->fd, SHUT_RDWR);
    __atomic_store_n(&client->finished, true, __ATOMIC_RELEASE);
    return NULL;
}

AppRenderGroup *app_render_open(int journal, const GuestIdentities *identities) {
    AppRenderGroup *group = calloc(1, sizeof(*group));
    if (group) {
        group->journal = journal; group->identities = identities;
        group->codecs=app_codec_group_open();
        if (!group->codecs) { free(group); return NULL; }
    }
    return group;
}

bool app_render_accept(AppRenderGroup *group, int listener) {
    int fd = accept4(listener, NULL, NULL, SOCK_CLOEXEC);
    if (fd < 0) return errno == EINTR || errno == EAGAIN;
    struct ucred peer;
    socklen_t size = sizeof(peer);
    int uid = -1;
    uint64_t start = 0;
    if (!getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &size) && size == sizeof(peer) && peer.uid == getuid())
        uid = guest_identity_uid(group->identities, peer.pid, -1);
    if ((uid < 10000 && uid != 1000) || !(start=guest_process_start(peer.pid)) ||
        uid!=guest_identity_uid(group->identities,peer.pid,-1)) {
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
        *client = (AppRenderClient){.fd=fd, .journal=group->journal, .pid=peer.pid, .start=start, .uid=uid, .codecs=group->codecs};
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
    app_codec_group_close(group->codecs);
    free(group);
}
AppCodecGroup *app_render_codecs(AppRenderGroup *group) { return group ? group->codecs : NULL; }
