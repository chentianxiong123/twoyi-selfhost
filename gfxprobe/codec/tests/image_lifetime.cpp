// Real EGL contexts + decoder packets: GL image siblings must pin allocator
// writers after EGLImage destruction, GL deletion and numeric name reuse.
#include "direct_decoder.h"
#include "host_unix_stream.h"
#include "gles2_opcodes.h"
#include <cstdio>
#include <initializer_list>
#include <poll.h>
#include <unistd.h>
#include <vector>
using namespace containercodec;
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x); return 1; } } while (0)
static bool packet(DirectGles2Decoder &d, unsigned op, std::initializer_list<uint32_t> args) {
    std::vector<uint32_t> bytes{op,static_cast<uint32_t>((args.size()+2)*4)};
    bytes.insert(bytes.end(),args);
    ChecksumCalculator checksum; checksum.setVersion(0);
    HostUnixStream unused(-1);
    return d.decodePacket(bytes.data(),bytes.size()*4,&unused,&checksum)==bytes.size()*4;
}
struct Lease {
    int reader=-1,writer=-1;
    Lease() { int p[2]; if (!pipe(p)) { reader=p[0]; writer=p[1]; } }
    ~Lease() { if (reader>=0) close(reader); if (writer>=0) close(writer); }
    std::shared_ptr<void> backing() {
        int fd=dup(writer); close(writer); writer=-1;
        return std::shared_ptr<void>(new int(fd),[](void *p) { close(*static_cast<int *>(p)); delete static_cast<int *>(p); });
    }
    bool retired() { pollfd p{reader,0,0}; return poll(&p,1,0)==1 && (p.revents&POLLHUP); }
};
int main() {
    EGLDisplay display=eglGetDisplay(EGL_DEFAULT_DISPLAY);
    CHECK(eglInitialize(display,nullptr,nullptr));
    const EGLint attrs[]={EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_ES2_BIT,EGL_NONE};
    EGLConfig config; EGLint count;
    CHECK(eglChooseConfig(display,attrs,&config,1,&count) && count);
    const EGLint size[]={EGL_WIDTH,2,EGL_HEIGHT,2,EGL_NONE};
    const EGLint version[]={EGL_CONTEXT_CLIENT_VERSION,2,EGL_NONE};
    EGLSurface surface=eglCreatePbufferSurface(display,config,size);
    EGLContext a=eglCreateContext(display,config,EGL_NO_CONTEXT,version);
    EGLContext b=eglCreateContext(display,config,a,version);
    CHECK(surface && a && b && eglMakeCurrent(display,surface,surface,a));
    auto share=std::make_shared<ImageShareGroup>();
    DirectGles2Decoder first,second;
    CHECK(first.initialize() && second.initialize());
    first.setImageShareGroup(share); second.setImageShareGroup(share);
    GLuint tex; glGenTextures(1,&tex); glBindTexture(GL_TEXTURE_2D,tex);
    const unsigned char red[16]={255,0,0,255,255,0,0,255,255,0,0,255,255,0,0,255};
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,2,2,0,GL_RGBA,GL_UNSIGNED_BYTE,red);
    Lease old; first.imageLifetimes()->import(GL_TEXTURE,tex,old.backing());
    CHECK(!old.retired());
    CHECK(eglMakeCurrent(display,surface,surface,b));
    GLuint fbo; glGenFramebuffers(1,&fbo);
    CHECK(packet(second,OP_glBindFramebuffer,{GL_FRAMEBUFFER,fbo}));
    CHECK(packet(second,OP_glFramebufferTexture2D,{GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,tex,0}));
    CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE);
    CHECK(eglMakeCurrent(display,surface,surface,a));
    CHECK(packet(first,OP_glDeleteTextures,{1,4,tex}));
    CHECK(!glIsTexture(tex) && !old.retired());
    // Reusing a deleted name creates a distinct object; it cannot steal the
    // old framebuffer's lease.
    glBindTexture(GL_TEXTURE_2D,tex);
    Lease replacement; first.imageLifetimes()->import(GL_TEXTURE,tex,replacement.backing());
    CHECK(packet(first,OP_glDeleteTextures,{1,4,tex}));
    CHECK(replacement.retired() && !old.retired());
    CHECK(eglMakeCurrent(display,surface,surface,b));
    unsigned char pixel[4]{}; glReadPixels(0,0,1,1,GL_RGBA,GL_UNSIGNED_BYTE,pixel);
    CHECK(pixel[0]==255 && pixel[1]==0 && pixel[2]==0 && pixel[3]==255);
    // A failed replacement must leave the old attachment and lease intact.
    CHECK(packet(second,OP_glFramebufferTexture2D,{GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,0xffffffff,0}));
    CHECK(glGetError()!=GL_NO_ERROR && !old.retired());
    CHECK(packet(second,OP_glDeleteFramebuffers,{1,4,fbo}));
    CHECK(old.retired());
    GLuint rb; glGenRenderbuffers(1,&rb); glBindRenderbuffer(GL_RENDERBUFFER,rb);
    glRenderbufferStorage(GL_RENDERBUFFER,GL_RGBA4,2,2);
    Lease renderbuffer; second.imageLifetimes()->import(GL_RENDERBUFFER,rb,renderbuffer.backing());
    glGenFramebuffers(1,&fbo);
    CHECK(packet(second,OP_glBindFramebuffer,{GL_FRAMEBUFFER,fbo}));
    CHECK(packet(second,OP_glFramebufferRenderbuffer,{GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,rb}));
    CHECK(packet(second,OP_glDeleteRenderbuffers,{1,4,rb}));
    CHECK(renderbuffer.retired());
    CHECK(packet(second,OP_glDeleteFramebuffers,{1,4,fbo}));
    Lease teardown; first.imageLifetimes()->import(GL_TEXTURE,123,teardown.backing());
    first.clearImageShareGroup(); second.clearImageShareGroup(); share.reset();
    CHECK(teardown.retired());
    CHECK(glGetError()==GL_NO_ERROR);
    eglMakeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
    eglDestroyContext(display,b); eglDestroyContext(display,a);
    eglDestroySurface(display,surface); eglTerminate(display);
    puts("IMAGE_LIFETIME_OK shared-context FBO-retention name-reuse invalid-attach renderbuffer teardown");
    return 0;
}
