#pragma once
#include <stddef.h>
#include <stdint.h>

namespace containercodec {
class DirectGles2Decoder;
struct DecodeStats {
    uint64_t packets = 0;
    uint32_t max_packet = 0;
};

// Caller owns fd and must make its EGL context current on this thread first.
// Authentication and context/window control precede this stream in production.
// Returns true on a clean EOF between packets, false on any transport/protocol error.
bool serveDecoder(int fd, DirectGles2Decoder& decoder, DecodeStats* stats,
                  char* error, size_t error_size);
}
