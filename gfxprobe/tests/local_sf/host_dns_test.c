// Deterministic wire/stream/credential checks; no Internet or phone required.
#define _GNU_SOURCE
#include "host_dns.h"
#include <arpa/inet.h>
#include <assert.h>
#include <endian.h>
#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <stddef.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

static GuestDnsRequest request(const char *node, int family) {
    GuestDnsRequest r={.magic=htole32(GUEST_DNS_MAGIC),.version=htole16(1),.size=htole16(sizeof(r)),
        .family=htole32(family),.socktype=htole32(1),.protocol=htole32(6),.flags=htole32(4|8),
        .node_len=htole32(strlen(node)+1),.service_len=htole32(4)};
    strcpy(r.node,node); strcpy(r.service,"443");
    return r;
}

static int forbidden(const char *n, const char *s, const struct addrinfo *h, struct addrinfo **r) {
    (void)n; (void)s; (void)h; (void)r;
    assert(!"malformed request reached resolver");
    return EAI_FAIL;
}

static int system_failure(const char *n, const char *s, const struct addrinfo *h, struct addrinfo **r) {
    (void)n; (void)s; (void)h; (void)r;
    errno=ENETUNREACH; return EAI_SYSTEM;
}

static int connect_bridge(void) {
    int fd=socket(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0);
    assert(fd >= 0);
    struct sockaddr_un a={.sun_family=AF_UNIX};
    memcpy(a.sun_path+1,"twoyi_hal",9);
    assert(!connect(fd,(void *)&a,offsetof(struct sockaddr_un,sun_path)+10));
    return fd;
}

static void accept_one(HostDns *dns) {
    struct pollfd p={host_dns_listener(dns),POLLIN,0};
    assert(poll(&p,1,3000) == 1 && (p.revents & POLLIN));
    assert(host_dns_accept(dns));
}

static void exact_read(int fd, void *data, size_t size) {
    unsigned char *p=data;
    while (size) {
        struct pollfd ready={fd,POLLIN,0};
        assert(poll(&ready,1,4000) == 1);
        ssize_t n=read(fd,p,size);
        assert(n > 0); p+=n; size-=n;
    }
}

static void *fragmented_client(void *unused) {
    (void)unused;
    int fd=connect_bridge();
    uint32_t channel=htole32(2), reply=0;
    for (size_t i=0;i<sizeof(channel);++i) assert(write(fd,(char *)&channel+i,1) == 1);
    exact_read(fd,&reply,sizeof(reply));
    assert(reply == channel); // A fixed handshake reply of 1 is incompatible.
    GuestDnsRequest r=request("127.0.0.1",2);
    for (size_t i=0;i<sizeof(r);++i) assert(write(fd,(char *)&r+i,1) == 1);
    GuestDnsResponse result;
    exact_read(fd,&result,sizeof(result));
    assert(!result.error && le32toh(result.count) == 1);
    assert(result.entries[0].port[0] == 1 && result.entries[0].port[1] == 187);
    assert(result.entries[0].address[0] == 127 && result.entries[0].address[3] == 1);
    close(fd); return NULL;
}

int main(void) {
    GuestDnsResponse response;
    GuestDnsRequest r=request("127.0.0.1",2);
    assert(host_dns_resolve(&r,&response,getaddrinfo));
    assert(!response.error && !response.system_error && le32toh(response.count) == 1);
    assert(le16toh(response.size) == 988 && le32toh(response.magic) == GUEST_DNS_MAGIC);
    assert(response.entries[0].port[0] == 1 && response.entries[0].port[1] == 187);
    r.socktype=0; r.protocol=htole32(17);
    assert(host_dns_resolve(&r,&response,getaddrinfo) && !response.error);
    assert(le32toh(response.entries[0].socktype) == 2 && le32toh(response.entries[0].protocol) == 17);
    for (unsigned i=4;i<16;++i) assert(!response.entries[0].address[i]);
    for (unsigned i=1;i<16;++i) {
        GuestDnsEntry zero={0}; assert(!memcmp(&response.entries[i],&zero,sizeof(zero)));
    }
    r=request("::1",10);
    assert(host_dns_resolve(&r,&response,getaddrinfo));
    assert(!response.error && le32toh(response.count) == 1);
    assert(le32toh(response.entries[0].family) == 10 && response.entries[0].address[15] == 1);
    r=request("not-a-numeric-address",0);
    assert(host_dns_resolve(&r,&response,getaddrinfo));
    assert(le32toh(response.error) == 8 && !response.system_error && !response.count);
    const char *reserved[]={"invalid", "INVALID.", "a.b.InVaLiD", "a.invalid."};
    for (unsigned i=0; i<sizeof(reserved)/sizeof(*reserved); ++i) {
        r=request(reserved[i],0); r.flags=0;
        if (i & 1) r.magic=htole32(CONTAINER_DNS_MAGIC);
        assert(host_dns_resolve(&r,&response,forbidden));
        assert(response.magic == r.magic && le32toh(response.error) == 8 && !response.count && !response.system_error);
    }
    r=request("notinvalid.",0); r.flags=0;
    assert(host_dns_resolve(&r,&response,system_failure) && le32toh(response.error) == 11);
    r=request("invalid.example",0); r.flags=0;
    assert(host_dns_resolve(&r,&response,system_failure) && le32toh(response.error) == 11);
    r=request("127.0.0.1",2);
    assert(host_dns_resolve(&r,&response,system_failure));
    assert(le32toh(response.error) == 11 && le32toh(response.system_error) == ENETUNREACH);
    r.reserved[1]=1; assert(!host_dns_resolve(&r,&response,forbidden));
    r=request("127.0.0.1",2); r.node[255]='x';
    assert(!host_dns_resolve(&r,&response,forbidden));
    r=request("127.0.0.1",2); r.node_len=htole32(257);
    assert(!host_dns_resolve(&r,&response,forbidden));
    r=request("127.0.0.1",2); r.flags=htole32(0x800);
    assert(!host_dns_resolve(&r,&response,forbidden) && le32toh(response.error) == 3);

    GuestIdentities ids={.magic=GUEST_IDENTITY_MAGIC};
    FILE *journal=tmpfile(); assert(journal);
    HostDns *dns=host_dns_open(fileno(journal),&ids); assert(dns);
    errno=0; assert(!host_dns_open(fileno(journal),&ids) && errno == EADDRINUSE);
    // A same-Linux-UID peer without a published guest identity is rejected.
    int fd=connect_bridge(); accept_one(dns);
    char byte; assert(read(fd,&byte,1) == 0); close(fd);
    int slot=guest_identity_add(&ids,getpid(),10013,10013); assert(slot >= 0);
    pthread_t thread; assert(!pthread_create(&thread,NULL,fragmented_client,NULL));
    accept_one(dns); assert(!pthread_join(thread,NULL));
    uint64_t start=ids.entries[slot].start; ids.entries[slot].start=1;
    fd=connect_bridge(); accept_one(dns); assert(read(fd,&byte,1) == 0); close(fd);
    ids.entries[slot].start=start;
    // Four partial handshakes exhaust the fixed budget. An extra connection
    // fails closed, and none of the partial clients may delay session close.
    int partial[4];
    for (unsigned i=0;i<4;++i) { partial[i]=connect_bridge(); accept_one(dns); }
    fd=connect_bridge(); accept_one(dns); assert(read(fd,&byte,1) == 0); close(fd);
    host_dns_close(dns);
    for (unsigned i=0;i<4;++i) { assert(read(partial[i],&byte,1) == 0); close(partial[i]); }
    dns=host_dns_open(fileno(journal),&ids); assert(dns); host_dns_close(dns);
    fclose(journal);
    puts("PASS guest DNS IPv4/IPv6, EAI translation, malformed input, fragmented stream, credentials, collision, shutdown");
    return 0;
}
