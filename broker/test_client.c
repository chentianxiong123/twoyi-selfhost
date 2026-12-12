#include "client.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char **argv) {
    if (argc != 2) { fprintf(stderr, "usage: %s SOCKET\n", argv[0]); return 2; }
    int fd = gb_connect(argv[1]);
    if (fd < 0) { perror("gb_connect"); return 1; }
    int32_t handle = 0;
    if (gb_lookup(fd, "agent.echo", &handle) < 0) { perror("gb_lookup"); return 1; }
    static const char request[] = "hello-modern-android";
    unsigned char reply[128];
    uint32_t reply_len = 0;
    if (gb_call(fd, handle, request, (uint32_t)(sizeof(request) - 1u), reply,
                sizeof(reply), &reply_len) < 0) { perror("gb_call"); return 1; }
    static const char expected[] = "reply:hello-modern-android";
    if (reply_len != sizeof(expected) - 1u || memcmp(reply, expected, sizeof(expected) - 1u) != 0) {
        fprintf(stderr, "client reply mismatch len=%u\n", reply_len); return 1;
    }
    puts("BROKER_CLIENT_PASS");
    close(fd);
    return 0;
}
