#include "decoder_transport.h"
#include "direct_decoder.h"
#include "guest_unix_stream.h"
#include "host_unix_stream.h"
#include "gles2_opcodes.h"
#include <stdio.h>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>

using namespace containercodec;

static bool checkStream(const char* name, const void* bytes, size_t size, bool expected) {
    int fd[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, fd)) return false;
    bool result = false;
    char error[256]{};
    std::thread host([&] {
        DirectGles2Decoder decoder;
        DecodeStats stats;
        result = serveDecoder(fd[1], decoder, &stats, error, sizeof(error));
        shutdown(fd[1], SHUT_RDWR);
        close(fd[1]);
    });
    bool sent = writeExact(fd[0], bytes, size);
    shutdown(fd[0], SHUT_WR);
    host.join();
    close(fd[0]);
    if (!sent || result != expected) {
        fprintf(stderr, "FAIL %s result=%d expected=%d error=%s\n", name, result, expected, error);
        return false;
    }
    printf("PROTOCOL_OK %s\n", name);
    return true;
}

int main() {
    bool ok = checkStream("clean EOF", nullptr, 0, true);
    const uint32_t clear[] = {OP_glClear, 12, GL_COLOR_BUFFER_BIT};
    ok &= checkStream("partial header", clear, 3, false);
    ok &= checkStream("partial payload", clear, 9, false);
    const uint32_t shortPacket[] = {OP_glClear, 7};
    ok &= checkStream("length below header", shortPacket, sizeof(shortPacket), false);
    const uint32_t huge[] = {OP_glClear, 64 * 1024 * 1024 + 1};
    ok &= checkStream("oversize before allocation", huge, sizeof(huge), false);
    const uint32_t unknown[] = {0xffffffff, 8};
    ok &= checkStream("unknown opcode", unknown, sizeof(unknown), false);
    const uint32_t raw[] = {OP_glShaderSource, 8};
    ok &= checkStream("raw pointer opcode", raw, sizeof(raw), false);
    const uint32_t image[] = {OP_glEGLImageTargetTexture2DOES, 8};
    ok &= checkStream("foreign EGLImage handle", image, sizeof(image), false);
    const uint32_t es3[] = {OP_glDispatchCompute, 8};
    ok &= checkStream("unexposed ES3 opcode", es3, sizeof(es3), false);
    // A missing provider entry must be rejected before generated decode calls it.
    DirectGles2Decoder decoder;
    if (!decoder.initialize()) return 1;
    decoder.glClear = nullptr;
    ChecksumCalculator checksum;
    checksum.setVersion(0);
    HostUnixStream unused(-1);
    uint32_t packet[] = {OP_glClear, 12, GL_COLOR_BUFFER_BIT};
    ok &= decoder.decodePacket(packet, sizeof(packet), &unused, &checksum) == 0;
    // The generated callback also handles absent native functions without a call.
    decoder.glCreateProgram = nullptr;
    ok &= decoder.glCreateProgram_dec(&decoder) == 0 && decoder.protocolFault();
    if (ok) printf("PROTOCOL_OK missing native entry and callback\n");
    return ok ? 0 : 1;
}
