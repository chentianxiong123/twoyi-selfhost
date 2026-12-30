#pragma once
#include <stddef.h>
#include <stdint.h>
enum { IME_MAGIC = 0x4143494d, IME_HEADER = 16, IME_TEXT = 4096,
       IME_STATE = 100, IME_COMMIT = 101, IME_COMPOSE = 102, IME_HIDE = 112 };
static inline int ime_valid(const int32_t *p, size_t count, int state) {
    if (count < IME_HEADER || count > IME_HEADER + IME_TEXT || p[0] != IME_MAGIC ||
            p[2] <= 0 || p[3] < 0 || p[12] != (int32_t)(count - IME_HEADER) || p[13] || p[14] || p[15]) return 0;
    if (state ? p[1] != IME_STATE : p[1] < IME_COMMIT || p[1] > IME_HIDE) return 0;
    if (!state && p[1] != IME_COMMIT && p[1] != IME_COMPOSE && p[12]) return 0;
    for (size_t i = IME_HEADER; i < count; ++i) if (p[i] < 0 || p[i] > 65535) return 0;
    return 1;
}
