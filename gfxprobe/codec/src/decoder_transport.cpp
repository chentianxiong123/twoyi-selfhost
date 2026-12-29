#include "decoder_transport.h"
#include "direct_decoder.h"
#include "host_unix_stream.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <vector>

namespace containercodec {
namespace {
enum class Receive { Complete, CleanEof, Error };
Receive receive(int fd, void* buffer, size_t size) {
    auto* out = static_cast<uint8_t*>(buffer);
    size_t done = 0;
    while (done < size) {
        ssize_t count = recv(fd, out + done, size - done, 0);
        if (count < 0 && errno == EINTR) continue;
        if (!count) return done ? Receive::Error : Receive::CleanEof;
        if (count < 0) return Receive::Error;
        done += static_cast<size_t>(count);
    }
    return Receive::Complete;
}
}

bool serveDecoder(int fd, DirectGles2Decoder& decoder, DecodeStats* stats,
                  char* error, size_t error_size) {
    HostUnixStream stream(fd);
    ChecksumCalculator checksum;
    checksum.setVersion(0);
    for (;;) {
        uint32_t header[2];
        Receive status = receive(fd, header, sizeof(header));
        if (status == Receive::CleanEof) return true;
        if (status != Receive::Complete) {
            snprintf(error, error_size, "truncated header or socket error");
            return false;
        }
        const uint32_t opcode = header[0], length = header[1];
        if (length < 8 || length > 64u * 1024u * 1024u) {
            snprintf(error, error_size, "bad packet opcode=%u length=%u", opcode, length);
            return false;
        }
        std::vector<uint8_t> packet(length);
        memcpy(packet.data(), header, sizeof(header));
        if (receive(fd, packet.data() + 8, length - 8) != Receive::Complete) {
            snprintf(error, error_size, "truncated payload opcode=%u length=%u", opcode, length);
            return false;
        }
        if (decoder.decodePacket(packet.data(), packet.size(), &stream, &checksum) != length) {
            snprintf(error, error_size, "decode rejected opcode=%u length=%u: %s", opcode, length,
                     decoder.protocolFault() ? decoder.protocolFault() : "consumed length mismatch");
            return false;
        }
        if (stream.failed()) {
            snprintf(error, error_size, "decoder reply write failed");
            return false;
        }
        if (stats) {
            ++stats->packets;
            if (length > stats->max_packet) stats->max_packet = length;
        }
    }
}
}
