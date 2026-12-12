#define _GNU_SOURCE
#include "guest_root.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define GROOT_MAX_COMPONENT 255
#define GROOT_MAX_SYMLINKS 40

struct token { char *text; struct token *next; };

static void free_tokens(struct token *head) {
    while (head) { struct token *next = head->next; free(head->text); free(head); head = next; }
}

static int push_tokens(struct token **head, struct token **tail, const char *path) {
    const char *p = path;
    while (*p) {
        while (*p == '/') ++p;
        if (!*p) break;
        const char *end = strchr(p, '/');
        size_t n = end ? (size_t)(end - p) : strlen(p);
        if (n > GROOT_MAX_COMPONENT) { errno = ENAMETOOLONG; return -1; }
        if (n == 1 && p[0] == '.') { p += n; continue; }
        struct token *t = calloc(1, sizeof(*t));
        if (!t) return -1;
        t->text = strndup(p, n);
        if (!t->text) { free(t); return -1; }
        if (*tail) (*tail)->next = t; else *head = t;
        *tail = t;
        p += n;
    }
    return 0;
}

static int prepend_target(struct token **head, const char *target) {
    struct token *new_head = NULL, *new_tail = NULL;
    if (push_tokens(&new_head, &new_tail, target) < 0) { free_tokens(new_head); return -1; }
    if (new_tail) new_tail->next = *head;
    *head = new_head;
    return 0;
}

static int dup_root(int rootfd) {
    int fd = fcntl(rootfd, F_DUPFD_CLOEXEC, 3);
    return fd;
}

int guest_root_open(int rootfd, const char *guest_path, int flags, mode_t mode) {
    if (rootfd < 0 || !guest_path || guest_path[0] != '/') { errno = EINVAL; return -1; }
    if (flags & O_CREAT) { errno = ENOTSUP; return -1; }
    size_t path_len = strlen(guest_path);
    if (!path_len) { errno = EINVAL; return -1; }
    if (path_len > PATH_MAX) { errno = ENAMETOOLONG; return -1; }
    int require_directory = path_len > 1 && guest_path[path_len - 1] == '/';
    struct token *head = NULL, *tail = NULL;
    if (push_tokens(&head, &tail, guest_path) < 0) { free_tokens(head); return -1; }
    int current = dup_root(rootfd);
    if (current < 0) { free_tokens(head); return -1; }
    int *parents = NULL;
    size_t depth = 0, parent_cap = 0, symlinks = 0;
    int result = -1;
    while (head) {
        struct token *t = head;
        head = t->next;
        t->next = NULL;
        if (!strcmp(t->text, "..")) {
            free(t->text); free(t);
            if (!depth) { errno = EACCES; goto done; }
            close(current);
            current = parents[--depth];
            continue;
        }
        int probe = openat(current, t->text, O_PATH | O_NOFOLLOW | O_CLOEXEC);
        if (probe < 0) { free(t->text); free(t); goto done; }
        struct stat st;
        if (fstat(probe, &st) < 0) { int e = errno; close(probe); free(t->text); free(t); errno = e; goto done; }
        if (S_ISLNK(st.st_mode)) {
            if (++symlinks > GROOT_MAX_SYMLINKS) { close(probe); free(t->text); free(t); errno = ELOOP; goto done; }
            char target[PATH_MAX + 1];
            /* Read through the pinned symlink fd, so replacing the directory
             * entry between O_PATH and readlink cannot redirect resolution. */
            ssize_t n = readlinkat(probe, "", target, PATH_MAX);
            close(probe);
            free(t->text); free(t);
            if (n < 0) goto done;
            target[n] = '\0';
            if (target[0] == '/') {
                while (depth) close(parents[--depth]);
                close(current);
                current = dup_root(rootfd);
                if (current < 0) goto done;
            }
            if (prepend_target(&head, target) < 0) goto done;
            continue;
        }
        int is_last = head == NULL;
        if (is_last) {
            close(probe);
            /* We resolved the final symlink ourselves. O_NOFOLLOW closes the
             * race by refusing a replacement symlink instead of escaping. */
            int final_flags = flags | O_NOFOLLOW | O_CLOEXEC;
            if (require_directory) final_flags |= O_DIRECTORY;
            result = openat(current, t->text, final_flags, mode);
            free(t->text); free(t);
            goto done;
        }
        if (!S_ISDIR(st.st_mode)) { close(probe); free(t->text); free(t); errno = ENOTDIR; goto done; }
        if (depth == parent_cap) {
            size_t new_cap = parent_cap ? parent_cap * 2 : 8;
            int *new_parents = realloc(parents, new_cap * sizeof(*parents));
            if (!new_parents) { close(probe); free(t->text); free(t); goto done; }
            parents = new_parents; parent_cap = new_cap;
        }
        parents[depth++] = current;
        current = probe;
        free(t->text); free(t);
    }
    /* '/' itself is a valid guest path. */
    result = openat(current, ".", flags | O_NOFOLLOW | O_CLOEXEC |
                    (require_directory ? O_DIRECTORY : 0), mode);
done:
    while (head) { struct token *next = head->next; free(head->text); free(head); head = next; }
    while (depth) close(parents[--depth]);
    free(parents);
    close(current);
    return result;
}
