// Resolver wire values are explicit; never transmit native pointers.
#pragma once
#include <stdint.h>

enum { GUEST_DNS_MAGIC = 0x31524e54, GUEST_DNS_ENTRIES = 16 };
enum { CONTAINER_DNS_MAGIC = 0x31534443 };
// A local peer must submit promptly. Host DNS resolution has a separate,
// finite reply budget; fragments never extend either absolute deadline.
enum { CONTAINER_DNS_IO_MS = 3000, CONTAINER_DNS_REPLY_MS = 15000 };
#define CONTAINER_DNS_SOCKET "androidcontainer_dns_v1"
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

