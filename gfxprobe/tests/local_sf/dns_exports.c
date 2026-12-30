// Loaded only by guest ELF entry points. The host APK never links this DSO.
#define _GNU_SOURCE
#include "dns_guest.h"
#include <dlfcn.h>
#include <errno.h>
#include <stdbool.h>
#include <stdlib.h>
#include <unistd.h>

static bool enabled(void) {
    const char *value = getenv("AC_DNS_NATIVE");
    return value && value[0] == '1' && !value[1];
}

int getaddrinfo(const char *node, const char *service, const struct addrinfo *hints, struct addrinfo **out) {
    if (enabled()) return container_getaddrinfo(node, service, hints, out);
    int (*original)(const char *, const char *, const struct addrinfo *, struct addrinfo **) =
        dlsym(RTLD_NEXT, "getaddrinfo");
    return original ? original(node, service, hints, out) : EAI_FAIL;
}

void freeaddrinfo(struct addrinfo *info) {
    if (enabled()) { container_freeaddrinfo(info); return; }
    void (*original)(struct addrinfo *) = dlsym(RTLD_NEXT, "freeaddrinfo");
    if (original) original(info);
}

int android_getaddrinfofornet(const char *node, const char *service, const struct addrinfo *hints,
        unsigned net, unsigned mark, struct addrinfo **out) {
    if (!enabled()) {
        int (*original)(const char *, const char *, const struct addrinfo *, unsigned, unsigned,
                struct addrinfo **) = dlsym(RTLD_NEXT, "android_getaddrinfofornet");
        return original ? original(node, service, hints, net, mark, out) : EAI_FAIL;
    }
    if (net || mark) { if (out) *out = NULL; errno = ENOTSUP; return EAI_SYSTEM; }
    return container_getaddrinfo(node, service, hints, out);
}

// AOSP13 resolv_netid.h layout. Non-default routing has no guest implementation.
struct NetworkContext { unsigned app_netid, app_mark, dns_netid, dns_mark, uid, flags; void *qhook; };
int android_getaddrinfofornetcontext(const char *node, const char *service, const struct addrinfo *hints,
        const struct NetworkContext *context, struct addrinfo **out) {
    if (!enabled()) {
        int (*original)(const char *, const char *, const struct addrinfo *, const struct NetworkContext *,
                struct addrinfo **) = dlsym(RTLD_NEXT, "android_getaddrinfofornetcontext");
        return original ? original(node, service, hints, context, out) : EAI_FAIL;
    }
    if (context && (context->app_netid || context->app_mark || context->dns_netid || context->dns_mark ||
            context->flags || context->qhook || (context->uid != (unsigned)-1 && context->uid != getuid()))) {
        if (out) *out = NULL;
        errno = ENOTSUP; return EAI_SYSTEM;
    }
    return container_getaddrinfo(node, service, hints, out);
}
