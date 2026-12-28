// Android 13 legacy single-file property area + version 2 socket protocol.
// No requests are forwarded to host init. Only this session's writer maps RW.
#define _GNU_SOURCE
#include "properties.h"
#include <fcntl.h>
#include <limits.h>
#include <linux/futex.h>
#include <stdatomic.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

typedef struct {
    uint32_t used;
    _Atomic uint32_t serial;
    uint32_t magic, version, reserved[28];
    char data[GUEST_AREA_SIZE - 128];
} Area;
typedef struct {
    uint32_t length;
    _Atomic uint32_t value, left, right, children;
    char name[];
} Node;
typedef struct {
    _Atomic uint32_t serial;
    char value[92], name[];
} Property;
_Static_assert(sizeof(Area)==GUEST_AREA_SIZE && sizeof(Node)==20 && sizeof(Property)==96, "property ABI");

void *guest_properties_open(int dir) {
    const char *path = "dev/__properties__";
    int fd = openat(dir,path,O_RDONLY|O_NOFOLLOW|O_CLOEXEC);
    struct stat st;
    if (fd < 0) return NULL;
    if (fstat(fd,&st) || !S_ISREG(st.st_mode) || st.st_size!=GUEST_AREA_SIZE ||
        st.st_uid!=getuid() || st.st_nlink!=1 || fchmod(fd,0600)) { close(fd); return NULL; }
    int writer = openat(dir,path,O_RDWR|O_NOFOLLOW|O_CLOEXEC);
    int error = fchmod(fd,0400);
    close(fd);
    if (writer < 0) return NULL;
    Area *a = error ? MAP_FAILED : mmap(NULL,GUEST_AREA_SIZE,PROT_READ|PROT_WRITE,MAP_SHARED,writer,0);
    close(writer);
    if (a == MAP_FAILED) return NULL;
    if (a->magic!=0x504f5250 || a->version!=0xfc6ed0ab || a->used<112 || a->used>sizeof(a->data) ||
        madvise(a,GUEST_AREA_SIZE,MADV_DONTFORK)) { munmap(a,GUEST_AREA_SIZE); return NULL; }
    return a;
}

static uint32_t allocate(Area *a, size_t bytes) {
    uint32_t start = a->used;
    size_t size = (bytes+3)&~(size_t)3;
    if (size > sizeof(a->data)-start) return 0;
    a->used += size;
    return start;
}
static void wake(_Atomic uint32_t *serial) {
    syscall(SYS_futex,serial,FUTEX_WAKE,INT_MAX,NULL,NULL,0);
}
static bool publish(Area *a, const char *key, const char *value) {
    if (!*key || key[0]=='.' || key[strlen(key)-1]=='.' || strstr(key,"..") || !strncmp(key,"ctl.",4)) return false;
    Node *node = (Node *)a->data;
    const char *part = key;
    while (*part) {
        size_t n = strcspn(part,".");
        _Atomic uint32_t *link = &node->children;
        // The trie compares component lengths before comparing their bytes.
        while (*link) {
            uint32_t pos = *link;
            if ((pos&3) || pos<112 || pos>a->used-sizeof(Node)) return false;
            node = (Node *)(a->data+pos);
            if (node->length > a->used-pos-sizeof(Node)) return false;
            int cmp = n==node->length ? memcmp(part,node->name,n) : n<node->length ? -1 : 1;
            if (!cmp) break;
            link = cmp<0 ? &node->left : &node->right;
        }
        if (!*link) {
            uint32_t pos = allocate(a,sizeof(Node)+n+1);
            if (!pos) return false;
            node = (Node *)(a->data+pos);
            node->length = n;
            memcpy(node->name,part,n);
            atomic_store_explicit(link,pos,memory_order_release);
        }
        part += n;
        if (*part) ++part;
    }
    uint32_t pos = node->value, length = strlen(value);
    if (!pos) {
        pos = allocate(a,sizeof(Property)+strlen(key)+1);
        if (!pos) return false;
        Property *p = (Property *)(a->data+pos);
        strcpy(p->name,key);
        strcpy(p->value,value);
        p->serial = length<<24;
        atomic_store_explicit(&node->value,pos,memory_order_release);
    } else {
        if (!strncmp(key,"ro.",3) || (pos&3) || pos<112 || pos>a->used-sizeof(Property)) return false;
        Property *p = (Property *)(a->data+pos);
        uint32_t old = p->serial;
        // Readers that see the dirty bit use the previous value after the root.
        memcpy(a->data+sizeof(Node),p->value,sizeof(p->value));
        atomic_store_explicit(&p->serial,old|1,memory_order_release);
        atomic_thread_fence(memory_order_seq_cst);
        memcpy(p->value,value,length+1);
        atomic_store_explicit(&p->serial,(length<<24)|((old+2)&0xfffffe),memory_order_release);
        wake(&p->serial);
    }
    atomic_fetch_add_explicit(&a->serial,1,memory_order_release);
    wake(&a->serial);
    return true;
}
static bool read_string(int fd, char *out, size_t capacity) {
    uint32_t n;
    if (recv(fd,&n,sizeof(n),MSG_WAITALL)!=sizeof(n) || n>=capacity) return false;
    if (n && (recv(fd,out,n,MSG_WAITALL)!=n || memchr(out,0,n))) return false;
    out[n] = 0;
    return true;
}
bool guest_property_request(void *mapping, int fd, unsigned *ready) {
    uint32_t op, reply = 0x000b; // PROP_ERROR_SET_FAILED
    char name[512], value[92];
    if (recv(fd,&op,sizeof(op),MSG_WAITALL)!=sizeof(op) || op!=0x20001) return false;
    if (read_string(fd,name,sizeof(name)) && read_string(fd,value,sizeof(value)) && publish(mapping,name,value)) {
        if (!strcmp(value,"true")) {
            if (!strcmp(name,"servicemanager.ready")) *ready |= 1;
            if (!strcmp(name,"hwservicemanager.ready")) *ready |= 2;
        }
        reply = 0;
    }
    return send(fd,&reply,sizeof(reply),MSG_NOSIGNAL)==sizeof(reply);
}
