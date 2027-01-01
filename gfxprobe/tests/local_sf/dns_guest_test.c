// Native guest client and host resolver together, without Android or Internet.
#define _GNU_SOURCE
#include "dns_guest.h"
#include "host_dns.h"
#include <arpa/inet.h>
#include <assert.h>
#include <errno.h>
#include <endian.h>
#include <poll.h>
#include <pthread.h>
#include <stddef.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

static int64_t milliseconds(void) {
    struct timespec now; assert(!clock_gettime(CLOCK_MONOTONIC,&now));
    return (int64_t)now.tv_sec*1000+now.tv_nsec/1000000;
}

static void *delayed_client(void *opaque) {
    bool timeout=*(bool *)opaque;
    struct addrinfo hints={.ai_family=AF_INET,.ai_socktype=SOCK_STREAM}, *out=NULL;
    int64_t start=milliseconds();
    int result=container_getaddrinfo("127.0.0.1","443",&hints,&out);
    int saved=errno;
    int64_t elapsed=milliseconds()-start;
    if (timeout) {
        assert(result == EAI_SYSTEM && saved == ETIMEDOUT && !out);
        assert(elapsed >= CONTAINER_DNS_REPLY_MS-100 && elapsed < CONTAINER_DNS_REPLY_MS+2000);
    } else {
        assert(!result && out && elapsed >= CONTAINER_DNS_IO_MS);
        assert(out->ai_family == AF_INET &&
                ntohl(((struct sockaddr_in *)out->ai_addr)->sin_addr.s_addr) == 0x7f000001);
        container_freeaddrinfo(out);
    }
    printf("DNS delayed-reply timeout=%d status=%d errno=%d elapsed_ms=%lld\n",
            timeout,result,saved,(long long)elapsed);
    return NULL;
}

static void delayed_responses(void) {
    int listener=socket(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0); assert(listener >= 0);
    struct sockaddr_un address={.sun_family=AF_UNIX};
    memcpy(address.sun_path+1,CONTAINER_DNS_SOCKET,sizeof(CONTAINER_DNS_SOCKET));
    assert(!bind(listener,(void *)&address,offsetof(struct sockaddr_un,sun_path)+sizeof(CONTAINER_DNS_SOCKET)));
    assert(!listen(listener,1));
    for (int i=0;i<2;++i) {
        bool timeout=i==1;
        pthread_t thread; assert(!pthread_create(&thread,NULL,delayed_client,&timeout));
        int fd=accept(listener,NULL,NULL); assert(fd >= 0);
        GuestDnsRequest request;
        assert(recv(fd,&request,sizeof(request),MSG_WAITALL) == sizeof(request));
        if (!timeout) {
            GuestDnsResponse response;
            assert(host_dns_resolve(&request,&response,getaddrinfo) && !response.error);
            // The old client closes after 3s, discarding this valid reply.
            struct timespec delay={.tv_sec=3,.tv_nsec=400000000};
            while (nanosleep(&delay,&delay) && errno == EINTR) {}
            assert(send(fd,&response,sizeof(response),MSG_NOSIGNAL) == sizeof(response));
        } else {
            // A partial header must not extend the whole-reply deadline.
            struct pollfd ready={fd,POLLIN,0};
            assert(poll(&ready,1,CONTAINER_DNS_REPLY_MS/2) == 0);
            unsigned char byte=0; assert(send(fd,&byte,1,MSG_NOSIGNAL) == 1);
            ready.revents=0;
            assert(poll(&ready,1,CONTAINER_DNS_REPLY_MS/2+2000) == 1);
            assert(read(fd,&byte,1) == 0);
        }
        close(fd); assert(!pthread_join(thread,NULL));
    }
    close(listener);
}

static void *reject_reply(void *value) {
    struct addrinfo h={.ai_family=AF_INET,.ai_socktype=SOCK_STREAM}, *out=(void *)1;
    int status=container_getaddrinfo("127.0.0.1",NULL,&h,&out);
    assert(status == *(int *)value && !out);
    return NULL;
}

static void malformed_responses(void) {
    int listener=socket(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0); assert(listener >= 0);
    struct sockaddr_un address={.sun_family=AF_UNIX};
    memcpy(address.sun_path+1,CONTAINER_DNS_SOCKET,sizeof(CONTAINER_DNS_SOCKET));
    assert(!bind(listener,(void *)&address,offsetof(struct sockaddr_un,sun_path)+sizeof(CONTAINER_DNS_SOCKET)));
    assert(!listen(listener,1));
    for (int i=0;i<8;++i) {
        int expected=i==7 ? EAI_SYSTEM : EAI_FAIL;
        pthread_t thread; assert(!pthread_create(&thread,NULL,reject_reply,&expected));
        int fd=accept(listener,NULL,NULL); assert(fd >= 0);
        GuestDnsRequest request;
        assert(recv(fd,&request,sizeof(request),MSG_WAITALL) == sizeof(request));
        GuestDnsResponse response={.magic=htole32(CONTAINER_DNS_MAGIC),.version=htole16(1),
            .size=htole16(sizeof(response)),.count=htole32(1)};
        response.entries[0].family=htole32(2); response.entries[0].socktype=htole32(1);
        response.entries[0].protocol=htole32(6);
        if (i==0) response.magic=0;
        if (i==1) response.count=htole32(17);
        if (i==2) response.canon_len=htole32(257);
        if (i==3) { response.canon_len=htole32(2); memcpy(response.canon,"xx",2); }
        if (i==4) response.reserved=1;
        if (i==5) response.entries[0].family=htole32(42);
        if (i==6) response.entries[0].socktype=htole32(9);
        if (i!=7) {
            assert(send(fd,&response,7,MSG_NOSIGNAL) == 7);
            assert(send(fd,(char *)&response+7,sizeof(response)-7,MSG_NOSIGNAL) == sizeof(response)-7);
        }
        close(fd); assert(!pthread_join(thread,NULL));
    }
    close(listener);
}

static void *client(void *unused) {
    (void)unused;
    struct addrinfo h = {.ai_family=AF_INET, .ai_socktype=SOCK_STREAM,
        .ai_flags=AI_NUMERICHOST | AI_NUMERICSERV}, *result=NULL;
    assert(!container_getaddrinfo("127.0.0.1","443",&h,&result));
    assert(result && result->ai_family == AF_INET && result->ai_socktype == SOCK_STREAM);
    assert(ntohs(((struct sockaddr_in *)result->ai_addr)->sin_port) == 443);
    assert(ntohl(((struct sockaddr_in *)result->ai_addr)->sin_addr.s_addr) == 0x7f000001);
    container_freeaddrinfo(result);
    h.ai_family=AF_INET6;
    assert(!container_getaddrinfo("::1","443",&h,&result));
    assert(result && result->ai_family == AF_INET6 &&
        ((struct sockaddr_in6 *)result->ai_addr)->sin6_addr.s6_addr[15] == 1);
    container_freeaddrinfo(result);
    h.ai_family=AF_INET; h.ai_flags=AI_PASSIVE | AI_NUMERICSERV;
    assert(!container_getaddrinfo(NULL,"0",&h,&result));
    assert(result && ((struct sockaddr_in *)result->ai_addr)->sin_addr.s_addr == INADDR_ANY);
    container_freeaddrinfo(result);
    h.ai_flags=AI_CANONNAME;
    assert(!container_getaddrinfo("localhost","80",&h,&result));
    assert(result && result->ai_canonname && result->ai_canonname[0]);
    container_freeaddrinfo(result);
    h.ai_flags=AI_NUMERICHOST;
    assert(container_getaddrinfo("not-a-number",NULL,&h,&result) == EAI_NONAME && !result);
    h.ai_flags=AI_NUMERICSERV;
    assert(container_getaddrinfo("127.0.0.1","invalid-service",&h,&result) && !result);
    h.ai_socktype=SOCK_DGRAM;
    assert(!container_getaddrinfo("127.0.0.1","53",&h,&result));
    assert(result && result->ai_socktype == SOCK_DGRAM && result->ai_protocol == IPPROTO_UDP);
    container_freeaddrinfo(result);
    assert(!container_getaddrinfo("127.0.0.1",NULL,NULL,&result));
    assert(result); container_freeaddrinfo(result);
    h.ai_flags=0x40000000;
    assert(container_getaddrinfo("127.0.0.1",NULL,&h,&result) == EAI_BADFLAGS && !result);
    h.ai_flags=0; h.ai_family=AF_UNIX;
    assert(container_getaddrinfo("127.0.0.1",NULL,&h,&result) == EAI_FAMILY && !result);
    assert(container_getaddrinfo(NULL,NULL,NULL,&result) == EAI_NONAME && !result);
    return NULL;
}

int main(void) {
    GuestIdentities ids={.magic=GUEST_IDENTITY_MAGIC};
    assert(guest_identity_add(&ids,getpid(),10013,10013) >= 0);
    FILE *journal=tmpfile(); assert(journal);
    HostDns *dns=host_dns_open_native(fileno(journal),&ids); assert(dns);
    errno=0;
    assert(!host_dns_open_native(fileno(journal),&ids) && errno == EADDRINUSE);
    pthread_t thread;
    assert(!pthread_create(&thread,NULL,client,NULL));
    for (unsigned i=0;i<8;++i) {
        struct pollfd p={host_dns_listener(dns),POLLIN,0};
        assert(poll(&p,1,4000) == 1);
        assert(host_dns_accept(dns));
    }
    assert(!pthread_join(thread,NULL));
    host_dns_close(dns);
    struct addrinfo *result=(void *)1;
    assert(container_getaddrinfo("127.0.0.1",NULL,NULL,&result) == EAI_SYSTEM && !result);
    malformed_responses();
    delayed_responses();
    fclose(journal);
    puts("PASS native DNS: IPv4/IPv6, null node, canonname, service, UDP, hints, errors, collision, malformed replies/EOF, delayed response, absolute reply timeout, no legacy fallback");
    return 0;
}
