#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static _Thread_local int thread_value = 17;
static int constructor_ran;

__attribute__((constructor)) static void guest_constructor(void) {
    constructor_ran = (thread_value == 17);
    thread_value = 41;
}

static void *worker(void *arg) {
    int *result = arg;
    if (thread_value != 17 || errno != 0) return NULL;
    thread_value = 99;
    errno = EBUSY;
    char *allocation = malloc(64);
    if (!allocation) return NULL;
    strcpy(allocation, "guest libc and independent thread TLS");
    *result = strcmp(allocation, "guest libc and independent thread TLS") == 0;
    free(allocation);
    return arg;
}

int main(void) {
    if (!constructor_ran || thread_value != 41) return 10;
    pthread_t thread;
    int worker_ok = 0;
    void *joined = NULL;
    errno = ERANGE;
    int rc = pthread_create(&thread, NULL, worker, &worker_ok);
    if (rc) {
        fprintf(stderr, "pthread_create: %s\n", strerror(rc));
        return 11;
    }
    rc = pthread_join(thread, &joined);
    if (rc) {
        fprintf(stderr, "pthread_join: %s\n", strerror(rc));
        return 12;
    }
    if (joined != &worker_ok || !worker_ok || thread_value != 41 || errno != ERANGE)
        return 13;
    puts("PASS real-linker: constructor, malloc/free, pthread, independent TLS and errno");
    return 0;
}
