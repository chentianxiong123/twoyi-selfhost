// Host-side codec roundtrip: real GL2Encoder -> Unix socket -> generated
// gles2_dec -> DirectGles2Decoder -> Mesa/EGL GLES2 context.
#include <GLES2/gl2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <thread>
#include <vector>
#include <unistd.h>

#include "GL2Encoder.h"
#include "gfxstream/guest/GLClientState.h"
#include "gfxstream/guest/GLSharedGroup.h"
#include "guest_unix_stream.h"
#include "host_bridge.h"

using gfxstream::guest::GLClientState;
using gfxstream::guest::GLSharedGroup;
using gfxstream::guest::GLSharedGroupPtr;
using gfxstream::guest::HostDriverCaps;
using gfxstream::guest::ChecksumCalculator;

static GL2Encoder* E = nullptr;

static GLenum fail(const char* where) {
    GLenum e = E ? E->glGetError(E) : GL_NO_ERROR;
    fprintf(stderr, "FAIL %s (glGetError=0x%x)\n", where, e);
    return e;
}

static bool check_no_error(const char* where) {
    GLenum e = E->glGetError(E);
    if (e != GL_NO_ERROR) {
        fprintf(stderr, "FAIL %s: glGetError=0x%x\n", where, e);
        return false;
    }
    return true;
}

static GLuint compile_shader(GLenum type, const char* src) {
    GLuint s = E->glCreateShader(E, type);
    E->glShaderSource(E, s, 1, &src, nullptr);
    E->glCompileShader(E, s);
    GLint ok = 0;
    E->glGetShaderiv(E, s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512] = {0};
        GLsizei n = 0;
        E->glGetShaderInfoLog(E, s, sizeof(log), &n, log);
        fprintf(stderr, "shader compile failed: %.*s\n", n, log);
    }
    return ok ? s : 0;
}

static int exercise() {
    const char* vsrc =
        "attribute vec2 aPos;\n"
        "attribute vec2 aUV;\n"
        "varying vec2 vUV;\n"
        "void main() { vUV = aUV; gl_Position = vec4(aPos, 0.0, 1.0); }\n";
    const char* fsrc =
        "precision mediump float;\n"
        "varying vec2 vUV;\n"
        "uniform sampler2D uTex;\n"
        "uniform vec4 uTint;\n"
        "void main() { gl_FragColor = texture2D(uTex, vUV) * uTint; }\n";
    GLuint vs = compile_shader(GL_VERTEX_SHADER, vsrc);
    GLuint fs = compile_shader(GL_FRAGMENT_SHADER, fsrc);
    if (!vs || !fs) return 1;
    GLuint prog = E->glCreateProgram(E);
    E->glAttachShader(E, prog, vs);
    E->glAttachShader(E, prog, fs);
    E->glBindAttribLocation(E, prog, 0, "aPos");
    E->glBindAttribLocation(E, prog, 1, "aUV");
    E->glLinkProgram(E, prog);
    GLint linked = 0;
    E->glGetProgramiv(E, prog, GL_LINK_STATUS, &linked);
    if (!linked) {
        char log[512] = {0}; GLsizei n = 0;
        E->glGetProgramInfoLog(E, prog, sizeof(log), &n, log);
        fprintf(stderr, "link failed: %.*s\n", n, log);
        return 1;
    }
    E->glUseProgram(E, prog);
    GLint uTex = E->glGetUniformLocation(E, prog, "uTex");
    GLint uTint = E->glGetUniformLocation(E, prog, "uTint");
    if (uTex < 0 || uTint < 0) { fprintf(stderr, "uniform lookup failed %d %d\n", uTex, uTint); return 1; }
    E->glUniform1i(E, uTex, 0);
    E->glViewport(E, 0, 0, 16, 16);

    // FBO: RGBA texture color + STENCIL_INDEX8 renderbuffer.
    GLuint fbo = 0, color_tex = 0, stencil_rb = 0;
    E->glGenFramebuffers(E, 1, &fbo);
    E->glBindFramebuffer(E, GL_FRAMEBUFFER, fbo);
    E->glGenTextures(E, 1, &color_tex);
    E->glBindTexture(E, GL_TEXTURE_2D, color_tex);
    E->glTexParameteri(E, GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    E->glTexParameteri(E, GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    E->glTexImage2D(E, GL_TEXTURE_2D, 0, GL_RGBA, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    E->glFramebufferTexture2D(E, GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color_tex, 0);
    E->glGenRenderbuffers(E, 1, &stencil_rb);
    E->glBindRenderbuffer(E, GL_RENDERBUFFER, stencil_rb);
    E->glRenderbufferStorage(E, GL_RENDERBUFFER, GL_STENCIL_INDEX8, 16, 16);
    E->glFramebufferRenderbuffer(E, GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, stencil_rb);
    GLenum fbo_status = E->glCheckFramebufferStatus(E, GL_FRAMEBUFFER);
    if (fbo_status != GL_FRAMEBUFFER_COMPLETE) {
        fprintf(stderr, "FAIL fbo status=0x%x\n", fbo_status);
        return 1;
    }

    // More than the stream's 64 KiB staging buffer: header and pixels are sent
    // separately, and the host must reassemble the packet across arbitrary reads.
    GLuint large = 0;
    E->glGenTextures(E, 1, &large);
    E->glBindTexture(E, GL_TEXTURE_2D, large);
    std::vector<uint8_t> pixels(256 * 256 * 4, 255);
    E->glTexImage2D(E, GL_TEXTURE_2D, 0, GL_RGBA, 256, 256, 0, GL_RGBA,
                    GL_UNSIGNED_BYTE, pixels.data());
    E->glFramebufferTexture2D(E, GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, large, 0);
    // Match attachment dimensions so the check remains valid on ES2 drivers.
    E->glRenderbufferStorage(E, GL_RENDERBUFFER, GL_STENCIL_INDEX8, 256, 256);
    uint8_t corner[4]{};
    E->glReadPixels(E, 255, 255, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, corner);
    if (memcmp(corner, "\xff\xff\xff\xff", 4)) { fprintf(stderr, "FAIL large upload/readback\n"); return 1; }
    E->glFramebufferTexture2D(E, GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color_tex, 0);
    E->glRenderbufferStorage(E, GL_RENDERBUFFER, GL_STENCIL_INDEX8, 16, 16);
    E->glDeleteTextures(E, 1, &large);

    // Texture base upload red, then 2x2 sub-update green at (0,0).
    GLuint tex = 0;
    E->glGenTextures(E, 1, &tex);
    E->glBindTexture(E, GL_TEXTURE_2D, tex);
    E->glTexParameteri(E, GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    E->glTexParameteri(E, GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    E->glTexParameteri(E, GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    E->glTexParameteri(E, GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    uint8_t base_red[16 * 16 * 4];
    for (int i = 0; i < 16 * 16; ++i) {
        base_red[i*4+0] = 255; base_red[i*4+1] = 0; base_red[i*4+2] = 0; base_red[i*4+3] = 255;
    }
    E->glTexImage2D(E, GL_TEXTURE_2D, 0, GL_RGBA, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, base_red);
    uint8_t sub_green[2 * 2 * 4];
    for (int i = 0; i < 2 * 2; ++i) {
        sub_green[i*4+0] = 0; sub_green[i*4+1] = 255; sub_green[i*4+2] = 0; sub_green[i*4+3] = 255;
    }
    E->glTexSubImage2D(E, GL_TEXTURE_2D, 0, 0, 0, 2, 2, GL_RGBA, GL_UNSIGNED_BYTE, sub_green);

    // VBO with 16-byte prefix, interleaved pos/uv, indexed by IBO with 4-byte prefix.
    float vbo_data[4 + 16] = {
        9,9,9,9, // 16-byte VBO offset prefix
        -1,-1, 0,0,
         1,-1, 1,0,
         1, 1, 1,1,
        -1, 1, 0,1,
    };
    GLuint vbo = 0, ibo = 0;
    E->glGenBuffers(E, 1, &vbo);
    E->glBindBuffer(E, GL_ARRAY_BUFFER, vbo);
    E->glBufferData(E, GL_ARRAY_BUFFER, sizeof(vbo_data), vbo_data, GL_STATIC_DRAW);
    uint16_t ibo_data[2 + 6] = {0xffff, 0xffff, 0, 1, 2, 0, 2, 3};
    E->glGenBuffers(E, 1, &ibo);
    E->glBindBuffer(E, GL_ELEMENT_ARRAY_BUFFER, ibo);
    E->glBufferData(E, GL_ELEMENT_ARRAY_BUFFER, sizeof(ibo_data), ibo_data, GL_STATIC_DRAW);
    E->glEnableVertexAttribArray(E, 0);
    E->glEnableVertexAttribArray(E, 1);
    E->glVertexAttribPointer(E, 0, 2, GL_FLOAT, GL_FALSE, 16, (const void*)16);
    E->glVertexAttribPointer(E, 1, 2, GL_FLOAT, GL_FALSE, 16, (const void*)24);
    E->glActiveTexture(E, GL_TEXTURE0);
    E->glBindTexture(E, GL_TEXTURE_2D, tex);
    E->glUniform4f(E, uTint, 1, 1, 1, 1);

    // Draw textured quad using VBO offsets + IBO offset.
    E->glClearColor(E, 0, 0, 1, 1);
    E->glClear(E, GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    E->glDrawElements(E, GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, (const void*)4);
    E->glFinish(E);
    if (!check_no_error("textured VBO/IBO offset draw")) return 1;
    uint8_t px[4] = {0};
    E->glReadPixels(E, 0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
    if (!(px[0] == 0 && px[1] == 255 && px[2] == 0 && px[3] == 255)) {
        fprintf(stderr, "FAIL subtexture pixel(0,0)=%u,%u,%u,%u\n", px[0],px[1],px[2],px[3]);
        return 1;
    }
    E->glReadPixels(E, 8, 8, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
    if (!(px[0] == 255 && px[1] == 0 && px[2] == 0 && px[3] == 255)) {
        fprintf(stderr, "FAIL base texture pixel(8,8)=%u,%u,%u,%u\n", px[0],px[1],px[2],px[3]);
        return 1;
    }

    // Make texture white, then test stencil renderbuffer behavior.
    uint8_t white[16 * 16 * 4];
    memset(white, 255, sizeof(white));
    E->glTexSubImage2D(E, GL_TEXTURE_2D, 0, 0, 0, 16, 16, GL_RGBA, GL_UNSIGNED_BYTE, white);
    E->glClearColor(E, 0, 0, 1, 1);
    E->glClearStencil(E, 0);
    E->glClear(E, GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    E->glEnable(E, GL_STENCIL_TEST);
    E->glStencilMask(E, 0xff);
    E->glStencilFunc(E, GL_ALWAYS, 1, 0xff);
    E->glStencilOp(E, GL_KEEP, GL_KEEP, GL_REPLACE);
    E->glUniform4f(E, uTint, 1, 0, 0, 1);
    E->glDrawElements(E, GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, (const void*)4);
    E->glFinish(E);
    E->glReadPixels(E, 8, 8, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
    if (!(px[0] == 255 && px[1] == 0 && px[2] == 0 && px[3] == 255)) {
        fprintf(stderr, "FAIL stencil replace draw=%u,%u,%u,%u\n", px[0],px[1],px[2],px[3]);
        return 1;
    }
    // Stencil mismatch must reject the green draw.
    E->glStencilFunc(E, GL_EQUAL, 2, 0xff);
    E->glUniform4f(E, uTint, 0, 1, 0, 1);
    E->glDrawElements(E, GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, (const void*)4);
    E->glFinish(E);
    E->glReadPixels(E, 8, 8, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
    if (!(px[0] == 255 && px[1] == 0 && px[2] == 0 && px[3] == 255)) {
        fprintf(stderr, "FAIL stencil rejection pixel=%u,%u,%u,%u\n", px[0],px[1],px[2],px[3]);
        return 1;
    }
    // Stencil match + client arrays + client indices (Data path).
    E->glStencilFunc(E, GL_EQUAL, 1, 0xff);
    E->glBindBuffer(E, GL_ARRAY_BUFFER, 0);
    E->glBindBuffer(E, GL_ELEMENT_ARRAY_BUFFER, 0);
    float client_verts[16] = {
        -1,-1, 0,0,
         1,-1, 1,0,
         1, 1, 1,1,
        -1, 1, 0,1,
    };
    uint16_t client_indices[6] = {0, 1, 2, 0, 2, 3};
    E->glVertexAttribPointer(E, 0, 2, GL_FLOAT, GL_FALSE, 16, client_verts);
    E->glVertexAttribPointer(E, 1, 2, GL_FLOAT, GL_FALSE, 16, client_verts + 2);
    E->glDrawElements(E, GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, client_indices);
    E->glFinish(E);
    if (!check_no_error("client arrays + stencil match")) return 1;
    E->glReadPixels(E, 8, 8, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
    if (!(px[0] == 0 && px[1] == 255 && px[2] == 0 && px[3] == 255)) {
        fprintf(stderr, "FAIL stencil match/client arrays pixel=%u,%u,%u,%u\n", px[0],px[1],px[2],px[3]);
        return 1;
    }

    printf("PIXELS_OK vbo_ibo_offsets texture_subupdate stencil_reject_match client_arrays\n");

    // Query roundtrip sanity.
    GLint max_tex = 0;
    E->glGetIntegerv(E, GL_MAX_TEXTURE_SIZE, &max_tex);
    if (max_tex <= 0) { fprintf(stderr, "FAIL GL_MAX_TEXTURE_SIZE=%d\n", max_tex); return 1; }

    E->glDisable(E, GL_STENCIL_TEST);
    E->glBindFramebuffer(E,GL_FRAMEBUFFER,0);
    GLint guest_fbo=-1;
    E->glGetIntegerv(E,GL_FRAMEBUFFER_BINDING,&guest_fbo);
    if (guest_fbo!=0 || E->glCheckFramebufferStatus(E,GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE) {
        fprintf(stderr,"FAIL window framebuffer zero mapping\n"); return 1;
    }
    E->glClearColor(E,0,0,1,1); E->glClear(E,GL_COLOR_BUFFER_BIT);
    E->glFinish(E);
    if (!check_no_error("final")) return 1;

    return 0;
}

int main() {
    int sv[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv)) { perror("socketpair"); return 2; }
    timeval timeout{10, 0};
    for (int fd : sv) {
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
    }
    int host_ok = 0;
    char host_err[512] = {};
    std::thread host([&] {
        host_ok = host_roundtrip_server(sv[1], host_err, sizeof(host_err));
        shutdown(sv[1], SHUT_RDWR);
        close(sv[1]);
    });
    int result = 1;
    {
        const char* fragment_env = getenv("CODEC_FRAGMENT_BYTES");
        size_t fragment = fragment_env ? strtoul(fragment_env, nullptr, 10) : 0;
        containercodec::GuestUnixStream stream(sv[0], 64 * 1024, fragment);
        RoundtripCaps wire{};
        if (stream.readFully(&wire, sizeof(wire)) && wire.max_attribs >= 16) {
            HostDriverCaps caps{};
            caps.max_vertex_attribs = wire.max_attribs;
            caps.max_combined_texture_image_units = wire.max_units;
            caps.max_texture_size = wire.max_texture;
            caps.max_texture_size_cube_map = wire.max_cube;
            caps.max_renderbuffer_size = wire.max_renderbuffer;
            caps.max_color_attachments = 1;
            caps.max_draw_buffers = 1;
            ChecksumCalculator checksum;
            checksum.setVersion(0);
            GLClientState state(2, 0);
            GLSharedGroupPtr shared(new GLSharedGroup());
            GL2Encoder enc(&stream, &checksum);
            E = &enc;
            enc.setVersion(2, 0, 2, 0);
            enc.setClientState(&state);
            state.initFromCaps(caps);
            enc.setClientStateMakeCurrent(&state, 2, 0, 2, 0);
            enc.setSharedGroup(shared);
            enc.setExtensions("", {});
            enc.setInitialized();
            enc.setNoHostError(false);
            result = exercise();
            if (stream.flush() < 0) result = 1;
            E = nullptr;
        } else {
            fprintf(stderr, "FAIL host caps handshake (attribs=%u)\n", wire.max_attribs);
        }
    }
    shutdown(sv[0], result == 0 ? SHUT_WR : SHUT_RDWR);
    host.join();
    close(sv[0]);
    if (!host_ok) { fprintf(stderr, "host failed: %s\n", host_err); result = 1; }
    if (!result) printf("ROUNDTRIP_OK real_caps=1 extensions=none\n");
    return result;
}
