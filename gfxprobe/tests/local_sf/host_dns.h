// Host resolver with a narrow adapter for the current guest libc ABI.
#pragma once
#include <stdbool.h>
#include <netdb.h>
#include "identities.h"

#include "dns_protocol.h"

// Kept separate from the transport so malformed packets cannot reach libc.
typedef int (*HostDnsResolve)(const char *, const char *, const struct addrinfo *, struct addrinfo **);
bool host_dns_resolve(const GuestDnsRequest *, GuestDnsResponse *, HostDnsResolve);

typedef struct HostDns HostDns;
HostDns *host_dns_open(int journal, const GuestIdentities *identities);
HostDns *host_dns_open_native(int journal, const GuestIdentities *identities);
int host_dns_listener(const HostDns *dns);
bool host_dns_accept(HostDns *dns);
void host_dns_after_fork(const HostDns *dns);
void host_dns_close(HostDns *dns);
