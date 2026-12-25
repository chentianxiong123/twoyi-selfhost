/* Debian qemu-user only. Before app_process starts ART, identify the single
 * extra task already present in the emulator. Keep all future guest threads
 * visible, including any named qemu. Never change the FD list. */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static pid_t owner;
static ino_t helper;
static struct stat tasks;

__attribute__((constructor)) static void snapshot(void) {
    DIR *dir = opendir("/proc/self/task");
    if (!dir) return;
    int fd = dirfd(dir);
    pid_t pid = getpid();
    char main_tid[16];
    snprintf(main_tid, sizeof(main_tid), "%d", pid);
    int candidates = 0;
    struct dirent *entry;
    while ((entry = readdir(dir))) {
        if (entry->d_name[0] == '.' || !strcmp(entry->d_name, main_tid)) continue;
        candidates++;
        char path[64], comm[16];
        if (snprintf(path, sizeof(path), "%s/comm", entry->d_name) >= (int)sizeof(path)) continue;
        int file = openat(fd, path, O_RDONLY | O_CLOEXEC);
        if (file < 0) continue;
        ssize_t n = read(file, comm, sizeof(comm));
        close(file);
        if (n == 5 && !memcmp(comm, "qemu\n", 5)) helper = entry->d_ino;
    }
    if (candidates == 1 && helper && !fstat(fd, &tasks)) {
        owner = pid;
        dprintf(2, "qemu-zygote: pid=%d pre-ART helper inode=%lu\n", pid, (unsigned long)helper);
    }
    closedir(dir);
}

/* libopenjdk calls readdir64. Bionic's readdir has the identical ABI. */
struct dirent64 *readdir64(DIR *dir) {
    struct dirent *entry;
    while ((entry = readdir(dir))) {
        if (!owner || entry->d_ino != helper || getpid() != owner) break;
        int saved = errno;
        struct stat st;
        int match = !fstat(dirfd(dir), &st) && st.st_dev == tasks.st_dev && st.st_ino == tasks.st_ino;
        errno = saved;
        if (!match) break;
    }
    return (struct dirent64 *)entry;
}
