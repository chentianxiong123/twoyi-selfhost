#define _GNU_SOURCE
#include "host_dns.h"
#include <arpa/inet.h>
#include <endian.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stddef.h>
#include <stdlib.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

_Static_assert(sizeof(GuestDnsRequest) == 360, "guest DNS request ABI");
_Static_assert(sizeof(GuestDnsResponse) == 988, "guest DNS response ABI");
_Static_assert(sizeof(GuestDnsEntry) == 44, "guest DNS address ABI");
_Static_assert(offsetof(GuestDnsRequest, node) == 40, "guest DNS node offset");
_Static_assert(offsetof(GuestDnsResponse, entries) == 284, "guest DNS addresses offset");

// These are guest bionic values, not the build machine's netdb.h values.
enum { DNS_BADFLAGS=3, DNS_FAIL=4, DNS_FAMILY=5, DNS_MEMORY=6, DNS_NONAME=8,
       DNS_SERVICE=9, DNS_SOCKTYPE=10, DNS_SYSTEM=11, DNS_BADHINTS=12, DNS_OVERFLOW=14 };
enum { DNS_CLIENTS=4, DNS_IO_MS=CONTAINER_DNS_IO_MS };
typedef struct {
    pthread_t thread;
    int fd;
    pid_t pid;
    uint64_t start;
    bool started, finished;
    struct HostDns *owner;
} DnsClient;
struct HostDns {
    int listener, journal, stop[2];
    bool native;
    uint32_t unsupported;
    const GuestIdentities *identities;
    DnsClient clients[DNS_CLIENTS];
};

static int guest_error(int error) {
    if (!error) return 0;
#ifdef EAI_ADDRFAMILY
    if (error == EAI_ADDRFAMILY) return 1;
#endif
    if (error == EAI_AGAIN) return 2;
    if (error == EAI_BADFLAGS) return DNS_BADFLAGS;
    if (error == EAI_FAIL) return DNS_FAIL;
    if (error == EAI_FAMILY) return DNS_FAMILY;
    if (error == EAI_MEMORY) return DNS_MEMORY;
#ifdef EAI_NODATA
    if (error == EAI_NODATA) return 7;
#endif
    if (error == EAI_NONAME) return DNS_NONAME;
    if (error == EAI_SERVICE) return DNS_SERVICE;
    if (error == EAI_SOCKTYPE) return DNS_SOCKTYPE;
    if (error == EAI_SYSTEM) return DNS_SYSTEM;
#ifdef EAI_BADHINTS
    if (error == EAI_BADHINTS) return DNS_BADHINTS;
#endif
#ifdef EAI_PROTOCOL
    if (error == EAI_PROTOCOL) return 13;
#endif
    if (error == EAI_OVERFLOW) return DNS_OVERFLOW;
    return DNS_FAIL;
}

static bool string_valid(const char *text, uint32_t length, size_t capacity, bool required) {
    if (length > capacity || (required && !length)) return false;
    if (length && (text[length-1] || memchr(text, 0, length-1))) return false;
    for (size_t i=length; i<capacity; ++i) if (text[i]) return false;
    return true;
}

static bool socket_valid(int type, int protocol) {
    if (protocol < 0) return false;
    if (type == 0) return true;
    if (type == 1) return protocol == 0 || protocol == 6;
    if (type == 2) return protocol == 0 || protocol == 17;
    return type == 3;
}

static void response_error(GuestDnsResponse *response, int error, int system_error) {
    memset(response, 0, sizeof(*response));
    response->magic = htole32(GUEST_DNS_MAGIC);
    response->version = htole16(1);
    response->size = htole16(sizeof(*response));
    response->error = htole32(error);
    response->system_error = htole32(error == DNS_SYSTEM ?
            (system_error > 0 && system_error < 4096 ? system_error : EIO) : 0);
}

static bool resolve_request(const GuestDnsRequest *request, GuestDnsResponse *response, HostDnsResolve resolve) {
    response_error(response, DNS_BADHINTS, 0);
    uint32_t magic=le32toh(request->magic);
    uint32_t node_len=le32toh(request->node_len), service_len=le32toh(request->service_len);
    int family=le32toh(request->family), type=le32toh(request->socktype);
    int protocol=le32toh(request->protocol), flags=le32toh(request->flags);
    if ((magic != GUEST_DNS_MAGIC && magic != CONTAINER_DNS_MAGIC) || le16toh(request->version) != 1 ||
        le16toh(request->size) != sizeof(*request) || request->reserved[0] || request->reserved[1] ||
        !string_valid(request->node,node_len,sizeof(request->node),magic == GUEST_DNS_MAGIC) ||
        !string_valid(request->service,service_len,sizeof(request->service),false) ||
        (!node_len && !service_len) || !socket_valid(type,protocol)) return false;
    if (flags & ~0x40f) { response_error(response,DNS_BADFLAGS,0); return false; }
    if (family != 0 && family != 2 && family != 10) { response_error(response,DNS_FAMILY,0); return false; }
    // RFC 6761 section 6.4: never forward .invalid to a resolver that may
    // synthesize an address. Match a complete final label, with optional root dot.
    size_t end = node_len ? node_len - 1 : 0;
    if (end && request->node[end-1] == '.') --end;
    if (end >= 7 && (end == 7 || request->node[end-8] == '.') &&
            !strncasecmp(request->node + end - 7, "invalid", 7)) {
        response_error(response, DNS_NONAME, 0);
        return true;
    }
    struct addrinfo hints = {.ai_family=family == 10 ? AF_INET6 : family == 2 ? AF_INET : AF_UNSPEC,
        .ai_socktype=type == 1 ? SOCK_STREAM : type == 2 ? SOCK_DGRAM : type == 3 ? SOCK_RAW : 0,
        .ai_protocol=protocol == 6 ? IPPROTO_TCP : protocol == 17 ? IPPROTO_UDP : protocol};
    if (flags & 1) hints.ai_flags |= AI_PASSIVE;
    if (flags & 2) hints.ai_flags |= AI_CANONNAME;
    if (flags & 4) hints.ai_flags |= AI_NUMERICHOST;
    if (flags & 8) hints.ai_flags |= AI_NUMERICSERV;
    if (flags & 0x400) hints.ai_flags |= AI_ADDRCONFIG;
    struct addrinfo *addresses=NULL;
    int error=resolve(node_len ? request->node : NULL,service_len ? request->service : NULL,&hints,&addresses);
    int saved=errno;
    response_error(response,guest_error(error),saved);
    if (error) { if (addresses) freeaddrinfo(addresses); return true; }
    unsigned count=0;
    for (const struct addrinfo *a=addresses; a && count<GUEST_DNS_ENTRIES; a=a->ai_next) {
        if (!a->ai_addr || (a->ai_family != AF_INET && a->ai_family != AF_INET6)) continue;
        int t=a->ai_socktype == SOCK_STREAM ? 1 : a->ai_socktype == SOCK_DGRAM ? 2 : a->ai_socktype == SOCK_RAW ? 3 : 0;
        int p=a->ai_protocol == IPPROTO_TCP ? 6 : a->ai_protocol == IPPROTO_UDP ? 17 : a->ai_protocol;
        if (!socket_valid(t,p) || (!t && a->ai_socktype)) continue;
        GuestDnsEntry entry={.flags=htole32(flags), .family=htole32(a->ai_family == AF_INET ? 2 : 10),
                             .socktype=htole32(t), .protocol=htole32(p)};
        if (a->ai_family == AF_INET) {
            if (a->ai_addrlen < sizeof(struct sockaddr_in)) continue;
            const struct sockaddr_in *v=(const void *)a->ai_addr;
            memcpy(entry.port,&v->sin_port,2);
            memcpy(entry.address,&v->sin_addr,4);
        } else {
            if (a->ai_addrlen < sizeof(struct sockaddr_in6)) continue;
            const struct sockaddr_in6 *v=(const void *)a->ai_addr;
            memcpy(entry.port,&v->sin6_port,2);
            entry.flowinfo=htole32(v->sin6_flowinfo);
            entry.scope_id=htole32(v->sin6_scope_id);
            memcpy(entry.address,&v->sin6_addr,16);
        }
        response->entries[count++]=entry;
        if (!response->canon_len && (flags & 2) && a->ai_canonname) {
            size_t n=strnlen(a->ai_canonname,sizeof(response->canon));
            if (n == sizeof(response->canon)) { error=DNS_OVERFLOW; break; }
            memcpy(response->canon,a->ai_canonname,n+1);
            response->canon_len=htole32(n+1);
        }
    }
    freeaddrinfo(addresses);
    if (error || !count) response_error(response,error ? error : DNS_NONAME,0);
    else response->count=htole32(count);
    return true;
}

bool host_dns_resolve(const GuestDnsRequest *request, GuestDnsResponse *response, HostDnsResolve resolve) {
    bool valid=resolve_request(request,response,resolve);
    if (le32toh(request->magic) == CONTAINER_DNS_MAGIC) response->magic=htole32(CONTAINER_DNS_MAGIC);
    return valid;
}

static int64_t milliseconds(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC,&now);
    return (int64_t)now.tv_sec*1000+now.tv_nsec/1000000;
}

// One absolute deadline covers all fragments; trickling bytes cannot renew it.
static bool transfer(DnsClient *client, void *buffer, size_t size, bool write_data) {
    int64_t deadline=milliseconds()+DNS_IO_MS;
    unsigned char *bytes=buffer;
    while (size) {
        int64_t remaining=deadline-milliseconds();
        if (remaining <= 0) { errno=ETIMEDOUT; return false; }
        struct pollfd p[]={{client->fd,write_data ? POLLOUT : POLLIN,0},
                           {client->owner->stop[0],POLLIN,0}};
        int result=poll(p,2,(int)remaining);
        if (result < 0 && errno == EINTR) continue;
        if (result < 0) return false;
        if (!result) { errno=ETIMEDOUT; return false; }
        if (p[1].revents) { errno=ECANCELED; return false; }
        if (!(p[0].revents & (write_data ? POLLOUT : POLLIN))) { errno=ECONNRESET; return false; }
        ssize_t n=write_data ? send(client->fd,bytes,size,MSG_NOSIGNAL) : recv(client->fd,bytes,size,0);
        if (n < 0 && (errno == EINTR || errno == EAGAIN)) continue;
        if (n <= 0) { if (!n) errno=ECONNRESET; return false; }
        bytes+=n; size-=n;
    }
    return true;
}

static bool authenticated(const DnsClient *client) {
    return client->start && guest_process_start(client->pid) == client->start &&
           guest_identity_uid(client->owner->identities,client->pid,-1) >= 0;
}

static void *serve(void *opaque) {
    DnsClient *client=opaque;
    if (client->owner->native) {
        GuestDnsRequest request;
        GuestDnsResponse response;
        if (transfer(client,&request,sizeof(request),false) && authenticated(client) &&
                le32toh(request.magic) == CONTAINER_DNS_MAGIC) {
            int64_t started=milliseconds();
            bool valid=host_dns_resolve(&request,&response,getaddrinfo);
            int64_t elapsed=milliseconds()-started;
            bool authorized=authenticated(client);
            bool sent=authorized && transfer(client,&response,sizeof(response),true);
            int send_error=sent ? 0 : authorized ? errno : EACCES;
            dprintf(client->owner->journal,"dns pid=%d transport=container-v1 valid=%d error=%u errno=%u entries=%u sent=%d resolve_ms=%lld authorized=%d send_errno=%d\n",
                    client->pid,valid,le32toh(response.error),le32toh(response.system_error),
                    le32toh(response.count),sent,(long long)elapsed,authorized,send_error);
        }
        shutdown(client->fd,SHUT_RDWR);
        __atomic_store_n(&client->finished,true,__ATOMIC_RELEASE);
        return NULL;
    }
    uint32_t channel=0;
    if (transfer(client,&channel,sizeof(channel),false) && authenticated(client)) {
        if (le32toh(channel) == 2) {
            GuestDnsRequest request;
            GuestDnsResponse response;
            if (transfer(client,&channel,sizeof(channel),true) &&
                    transfer(client,&request,sizeof(request),false) && authenticated(client)) {
                int64_t started=milliseconds();
                bool valid=host_dns_resolve(&request,&response,getaddrinfo);
                int64_t elapsed=milliseconds()-started;
                bool authorized=authenticated(client);
                bool sent=authorized && transfer(client,&response,sizeof(response),true);
                int send_error=sent ? 0 : authorized ? errno : EACCES;
                dprintf(client->owner->journal,"dns pid=%d channel=2 valid=%d error=%u errno=%u entries=%u sent=%d resolve_ms=%lld authorized=%d send_errno=%d\n",
                        client->pid,valid,le32toh(response.error),le32toh(response.system_error),
                        le32toh(response.count),sent,(long long)elapsed,authorized,send_error);
            }
        } else {
            // Unknown HAL channels fail closed; do not impersonate device support.
            unsigned id=le32toh(channel);
            uint32_t bit=1u << (id < 31 ? id : 31);
            if (!(__atomic_fetch_or(&client->owner->unsupported,bit,__ATOMIC_RELAXED) & bit))
                dprintf(client->owner->journal,"dns unsupported channel=%u pid=%d\n",id,client->pid);
        }
    }
    shutdown(client->fd,SHUT_RDWR);
    __atomic_store_n(&client->finished,true,__ATOMIC_RELEASE);
    return NULL;
}

static HostDns *open_bridge(int journal, const GuestIdentities *identities, bool native) {
    HostDns *dns=calloc(1,sizeof(*dns));
    if (!dns) return NULL;
    dns->listener=dns->stop[0]=dns->stop[1]=-1;
    dns->journal=journal; dns->identities=identities; dns->native=native;
    // The compatibility ABI fixes this abstract name. Refuse collisions; never
    // attach to, replace or kill an existing endpoint belonging to another app.
    struct sockaddr_un address={.sun_family=AF_UNIX};
    const char *name=native ? CONTAINER_DNS_SOCKET : "twoyi_hal";
    size_t length=strlen(name)+1;
    memcpy(address.sun_path+1,name,length);
    dns->listener=socket(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC|SOCK_NONBLOCK,0);
    if (dns->listener < 0 || pipe2(dns->stop,O_CLOEXEC|O_NONBLOCK) ||
            bind(dns->listener,(struct sockaddr *)&address,offsetof(struct sockaddr_un,sun_path)+length) ||
            listen(dns->listener,DNS_CLIENTS)) {
        int error=errno;
        host_dns_close(dns);
        errno=error;
        return NULL;
    }
    return dns;
}

HostDns *host_dns_open(int journal, const GuestIdentities *identities) {
    return open_bridge(journal,identities,false);
}

HostDns *host_dns_open_native(int journal, const GuestIdentities *identities) {
    return open_bridge(journal,identities,true);
}

int host_dns_listener(const HostDns *dns) { return dns ? dns->listener : -1; }

void host_dns_after_fork(const HostDns *dns) {
    if (!dns) return;
    close(dns->listener);
    close(dns->stop[0]);
    close(dns->stop[1]);
}

bool host_dns_accept(HostDns *dns) {
    int fd=accept4(dns->listener,NULL,NULL,SOCK_CLOEXEC|SOCK_NONBLOCK);
    if (fd < 0) return errno == EINTR || errno == EAGAIN;
    struct ucred peer;
    socklen_t size=sizeof(peer);
    uint64_t start=0;
    if (getsockopt(fd,SOL_SOCKET,SO_PEERCRED,&peer,&size) || size != sizeof(peer) ||
            peer.uid != getuid() || !(start=guest_process_start(peer.pid)) ||
            guest_identity_uid(dns->identities,peer.pid,-1) < 0 || start != guest_process_start(peer.pid)) {
        dprintf(dns->journal,"dns unauthenticated peer\n");
        close(fd); return true;
    }
    for (unsigned i=0; i<DNS_CLIENTS; ++i) {
        DnsClient *client=&dns->clients[i];
        if (client->started && __atomic_load_n(&client->finished,__ATOMIC_ACQUIRE)) {
            pthread_join(client->thread,NULL);
            close(client->fd);
            client->started=false;
        }
        if (client->started) continue;
        *client=(DnsClient){.fd=fd,.pid=peer.pid,.start=start,.owner=dns};
        if (pthread_create(&client->thread,NULL,serve,client)) { close(fd); return false; }
        client->started=true;
        return true;
    }
    dprintf(dns->journal,"dns capacity reached\n");
    close(fd); return true;
}

void host_dns_close(HostDns *dns) {
    if (!dns) return;
    if (dns->listener >= 0) close(dns->listener);
    if (dns->stop[1] >= 0) { char stop=1; (void)write(dns->stop[1],&stop,1); }
    for (unsigned i=0; i<DNS_CLIENTS; ++i) if (dns->clients[i].started) shutdown(dns->clients[i].fd,SHUT_RDWR);
    // libc resolution follows the host resolver's own deadline. Never detach a
    // worker that still owns this session's identity table or journal.
    for (unsigned i=0; i<DNS_CLIENTS; ++i) if (dns->clients[i].started) {
        pthread_join(dns->clients[i].thread,NULL);
        close(dns->clients[i].fd);
    }
    if (dns->stop[0] >= 0) close(dns->stop[0]);
    if (dns->stop[1] >= 0) close(dns->stop[1]);
    free(dns);
}
