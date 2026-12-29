#pragma once
#include <stddef.h>
#include <stdint.h>

// Test-only handshake; production uses the authenticated control channel.
struct RoundtripCaps {
    uint32_t max_attribs, max_units, max_texture, max_cube, max_renderbuffer;
};

#ifdef __cplusplus
extern "C" {
#endif

// Test harness only: creates a real host EGL/GLES2 pbuffer context on the
// calling thread, then runs the packet framing + gles2 decoder loop until the
// peer closes fd. Returns 1 on success; on failure writes a reason to err.
int host_roundtrip_server(int fd, char* err, size_t err_size);

#ifdef __cplusplus
}
#endif
