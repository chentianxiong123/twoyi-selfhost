// Private guest identities; Linux credentials are never changed.
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

enum { GUEST_IDENTITIES = 64, GUEST_IDENTITY_MAGIC = 0x41434944 };
typedef struct {
    uint64_t start;
    int32_t uid, gid, pid; // pid is published last with release ordering.
} GuestIdentity;
typedef struct {
    uint32_t magic;
    GuestIdentity entries[GUEST_IDENTITIES];
} GuestIdentities;

// Bind a PID to its kernel start time, so PID reuse cannot inherit an identity.
static inline uint64_t guest_process_start(pid_t pid) {
    char path[64], line[4096];
    snprintf(path, sizeof(path), "/proc/%d/stat", pid);
    FILE *file = fopen(path, "re");
    if (!file) return 0;
    char *read = fgets(line, sizeof(line), file);
    fclose(file);
    char *end = read ? strrchr(line, ')') : NULL;
    if (!end || end[1] != ' ') return 0;
    char *value = end + 2;
    for (int field = 3; field < 22; ++field) {
        value = strchr(value, ' ');
        if (!value) return 0;
        ++value;
    }
    return strtoull(value, NULL, 10);
}

static inline int guest_identity_add(GuestIdentities *table, pid_t pid, int uid, int gid) {
    uint64_t start = guest_process_start(pid);
    if (!start) return -1;
    for (int i = 0; i < GUEST_IDENTITIES; ++i) {
        GuestIdentity *entry = &table->entries[i];
        // Primary and WebView zygotes can publish children concurrently.
        // Reserve a slot before writing its fields; readers ignore pid <= 0.
        int32_t empty = 0;
        if (!__atomic_compare_exchange_n(&entry->pid, &empty, -1, false,
                                         __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) continue;
        entry->start = start;
        entry->uid = uid;
        entry->gid = gid;
        __atomic_store_n(&entry->pid, pid, __ATOMIC_RELEASE);
        return i;
    }
    return -1;
}

static inline int guest_identity_uid(const GuestIdentities *table, pid_t pid, int fallback) {
    if (!table || table->magic != GUEST_IDENTITY_MAGIC || pid <= 0) return fallback;
    for (int i = 0; i < GUEST_IDENTITIES; ++i) {
        const GuestIdentity *entry = &table->entries[i];
        if (__atomic_load_n(&entry->pid, __ATOMIC_ACQUIRE) == pid &&
                entry->start && entry->start == guest_process_start(pid)) return entry->uid;
    }
    return fallback;
}
