// Host resolver with a narrow adapter for the current guest libc ABI.
#pragma once
#include <stdbool.h>
#include <netdb.h>
#include "identities.h"

enum { GUEST_DNS_MAGIC = 0x31524e54, GUEST_DNS_ENTRIES = 16 };
typedef struct {
    uint32_t magic;
    uint16_t version, size;
    int32_t family, socktype, protocol, flags;
    uint32_t node_len, service_len, reserved[2];
    char node[256], service[64];
} GuestDnsRequest;
typedef struct {
    int32_t flags, family, socktype, protocol;
    uint8_t port[2];
    uint16_t reserved;
    uint32_t flowinfo, scope_id;
    uint8_t address[16];
} GuestDnsEntry;
typedef struct {
    uint32_t magic;
    uint16_t version, size;
    int32_t error, system_error;
    uint32_t count, canon_len, reserved;
    char canon[256];
    GuestDnsEntry entries[GUEST_DNS_ENTRIES];
} GuestDnsResponse;

// Kept separate from the transport so malformed packets cannot reach libc.
typedef int (*HostDnsResolve)(const char *, const char *, const struct addrinfo *, struct addrinfo **);
bool host_dns_resolve(const GuestDnsRequest *, GuestDnsResponse *, HostDnsResolve);

typedef struct HostDns HostDns;
HostDns *host_dns_open(int journal, const GuestIdentities *identities);
int host_dns_listener(const HostDns *dns);
bool host_dns_accept(HostDns *dns);
void host_dns_after_fork(const HostDns *dns);
void host_dns_close(HostDns *dns);
