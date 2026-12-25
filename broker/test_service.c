#include "client.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int handler(const void *in, uint32_t in_len, void *out, uint32_t cap, uint32_t *out_len) {
    static const char prefix[] = "reply:";
    size_t n = sizeof(prefix) - 1u;
    if (in_len > cap || n > cap - in_len) { errno = EMSGSIZE; return -1; }
    memcpy(out, prefix, n);
    memcpy((char *)out + n, in, in_len);
    *out_len = (uint32_t)(n + in_len);
    return 0;
}

int main(int argc, char **argv) {
    if (argc != 2) { fprintf(stderr, "usage: %s SOCKET\n", argv[0]); return 2; }
    int fd = gb_connect(argv[1]);
    if (fd < 0) { perror("gb_connect"); return 1; }
    if (gb_register(fd, "agent.echo") < 0) { perror("gb_register"); return 1; }
    unsigned char reply[128];
    if (gb_serve_once(fd, handler, reply, sizeof(reply)) < 0) { perror("gb_serve_once"); return 1; }
    static const char expected[] = "reply:hello-modern-android";
    size_t expected_len = sizeof(expected) - 1u;
    if (memcmp(reply, expected, expected_len) != 0) {
        fprintf(stderr, "service reply mismatch\n"); return 1;
    }
    puts("BROKER_SERVICE_PASS");
    close(fd);
    return 0;
}
