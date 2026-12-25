#pragma once
#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>

// Private transport between the test composer and the APK, not an HIDL wire format.
enum { SLOT_COUNT = 2, WIDTH = 480, HEIGHT = 800, FRAME_COUNT = 180, FORMAT_RGBA8888 = 1 };
enum { BUFFER = 1, PRESENT, COMPLETE, FINISHED };
enum { PRESENT_FD = 1, RELEASE_FD = 2 };
typedef struct {
    uint32_t slot, width, height, stride, format;
} BufferInfo;
typedef struct {
    uint32_t type, sequence;
    BufferInfo info;
    uint32_t fences, presents, releases;
} Packet;

// Each packet owns received FDs; order: backing then optional acquire, or
// present and previous-buffer release (omitting absent descriptors).
bool send_packet(int socket, const Packet *p, const int *fds, unsigned count);
int receive_packet(int socket, Packet *p, int fds[2]);
int receive_rights(int socket, void *data, size_t capacity, size_t required, int *fds, unsigned limit);
