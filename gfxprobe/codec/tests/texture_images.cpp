// Real native images, independent contexts and pipe leases. No extension-only
// mock: verify pixels after source/context/ticket destruction and name reuse.
#include "texture_images.h"
#include "direct_decoder.h"
#include <GLES2/gl2ext.h>
#include <cstdio>
#include <poll.h>
#include <unistd.h>
#include <thread>
using namespace containercodec;
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"FAIL line %d: %s EGL=%#x GL=%#x\n",__LINE__,#x,eglGetError(),glGetError()); return 1; } } while (0)
struct Lease {
    int reader,writer;
    Lease() { int p[2]; if (pipe(p)) _exit(2); reader=p[0]; writer=p[1]; }
    ~Lease() { close(reader); if (writer>=0) close(writer); }
    std::shared_ptr<void> take() {
        auto p=std::shared_ptr<void>(new int(writer),[](void *p) { close(*static_cast<int *>(p)); delete static_cast<int *>(p); });
        writer=-1; return p;
    }
    bool retired() { pollfd p{reader,0,0}; return poll(&p,1,0)==1 && (p.revents&POLLHUP); }
};
int main() {
    EGLDisplay display=eglGetDisplay(EGL_DEFAULT_DISPLAY);
    CHECK(eglInitialize(display,nullptr,nullptr) && TextureImages::supported(display));
    const EGLint attrs[]={EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_ES2_BIT,EGL_NONE};
    EGLConfig config; EGLint count;
    CHECK(eglChooseConfig(display,attrs,&config,1,&count) && count);
    const EGLint size[]={EGL_WIDTH,2,EGL_HEIGHT,2,EGL_NONE};
    const EGLint version[]={EGL_CONTEXT_CLIENT_VERSION,2,EGL_NONE};
    EGLSurface surface=eglCreatePbufferSurface(display,config,size);
    EGLContext source=eglCreateContext(display,config,EGL_NO_CONTEXT,version);
    EGLContext consumer=eglCreateContext(display,config,EGL_NO_CONTEXT,version);
    CHECK(surface && source && consumer && eglMakeCurrent(display,surface,surface,source));
    GLuint texture; glGenTextures(1,&texture); glBindTexture(GL_TEXTURE_2D,texture);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    const unsigned char red[16]={255,0,0,255,255,0,0,255,255,0,0,255,255,0,0,255};
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,2,2,0,GL_RGBA,GL_UNSIGNED_BYTE,red);
    glGenerateMipmap(GL_TEXTURE_2D);
    glFinish(); CHECK(glGetError()==GL_NO_ERROR);
    TextureImages registry;
    ImagePeer peer{42,100},foreign{43,100},reused_pid{42,101};
    char broker,other; EGLint error;
    CHECK(!registry.create(peer,&broker,display,EGL_NO_CONTEXT,texture,0,EGL_TRUE,nullptr,error));
    CHECK(error==EGL_BAD_CONTEXT);
    CHECK(!registry.create(peer,&broker,display,source,0,0,EGL_TRUE,nullptr,error));
    CHECK(error!=EGL_SUCCESS);
    CHECK(!registry.create(peer,&broker,display,source,texture,-1,EGL_TRUE,nullptr,error));
    CHECK(error!=EGL_SUCCESS);
    auto share=std::make_shared<ImageShareGroup>();
    ImageLifetimes original(share); Lease old,replacement;
    original.import(GL_TEXTURE,texture,old.take());
    uint32_t ticket=0,mip_ticket=0;
    std::thread broker_thread([&] {
        // Production's broker has no current GL context; source remains
        // current on a different worker and was explicitly finished above.
        ticket=registry.create(peer,&broker,display,source,texture,0,EGL_TRUE,share->retain(GL_TEXTURE,texture),error);
        if (ticket) mip_ticket=registry.create(peer,&broker,display,source,texture,1,EGL_TRUE,share->retain(GL_TEXTURE,texture),error);
        eglReleaseThread();
    });
    broker_thread.join();
    CHECK(ticket && mip_ticket && error==EGL_SUCCESS);
    CHECK(!registry.get(foreign,ticket) && !registry.get(reused_pid,ticket));
    CHECK(!registry.erase(peer,&other,ticket) && !registry.erase(foreign,&broker,ticket));
    // Numeric source reuse and source-context teardown leave the old image
    // and its exact allocator pin intact.
    glDeleteTextures(1,&texture); original.erase(GL_TEXTURE,1,&texture,0);
    CHECK(!old.retired());
    glBindTexture(GL_TEXTURE_2D,texture); original.import(GL_TEXTURE,texture,replacement.take());
    glDeleteTextures(1,&texture); original.erase(GL_TEXTURE,1,&texture,0);
    CHECK(replacement.retired() && !old.retired());
    CHECK(eglMakeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT));
    CHECK(eglDestroyContext(display,source));
    CHECK(eglMakeCurrent(display,surface,surface,consumer));
    auto image=registry.get(peer,ticket); CHECK(image);
    auto bind=reinterpret_cast<PFNGLEGLIMAGETARGETTEXTURE2DOESPROC>(eglGetProcAddress("glEGLImageTargetTexture2DOES"));
    auto bind_rb=reinterpret_cast<PFNGLEGLIMAGETARGETRENDERBUFFERSTORAGEOESPROC>(eglGetProcAddress("glEGLImageTargetRenderbufferStorageOES"));
    GLuint target,fbo,rb; glGenTextures(1,&target); glBindTexture(GL_TEXTURE_2D,target);
    bind(GL_TEXTURE_2D,image->image);
    glGenFramebuffers(1,&fbo); glBindFramebuffer(GL_FRAMEBUFFER,fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,target,0);
    CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE);
    unsigned char pixel[4]{}; glReadPixels(0,0,1,1,GL_RGBA,GL_UNSIGNED_BYTE,pixel);
    CHECK(pixel[0]==255 && pixel[1]==0 && pixel[2]==0 && pixel[3]==255);
    auto dest_share=std::make_shared<ImageShareGroup>(); ImageLifetimes siblings(dest_share);
    siblings.import(GL_TEXTURE,target,image);
    glGenRenderbuffers(1,&rb); glBindRenderbuffer(GL_RENDERBUFFER,rb); bind_rb(GL_RENDERBUFFER,image->image);
    CHECK(glGetError()==GL_NO_ERROR); siblings.import(GL_RENDERBUFFER,rb,image);
    CHECK(registry.erase(peer,&broker,ticket));
    CHECK(!registry.get(peer,ticket) && !registry.erase(peer,&broker,ticket));
    image.reset(); CHECK(!old.retired());
    glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,rb);
    glClearColor(0,1,0,1); glClear(GL_COLOR_BUFFER_BIT); glFinish();
    glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,target,0);
    glReadPixels(0,0,1,1,GL_RGBA,GL_UNSIGNED_BYTE,pixel);
    CHECK(pixel[0]==0 && pixel[1]==255 && pixel[2]==0 && pixel[3]==255);
    glDeleteTextures(1,&target); siblings.erase(GL_TEXTURE,1,&target,fbo); CHECK(!old.retired());
    glDeleteRenderbuffers(1,&rb); siblings.erase(GL_RENDERBUFFER,1,&rb,fbo); glFinish();
    CHECK(!old.retired());
    image=registry.get(peer,mip_ticket); CHECK(image);
    glGenRenderbuffers(1,&rb); glBindRenderbuffer(GL_RENDERBUFFER,rb); bind_rb(GL_RENDERBUFFER,image->image);
    GLint width=0,height=0;
    glGetRenderbufferParameteriv(GL_RENDERBUFFER,GL_RENDERBUFFER_WIDTH,&width);
    glGetRenderbufferParameteriv(GL_RENDERBUFFER,GL_RENDERBUFFER_HEIGHT,&height);
    CHECK(width==1 && height==1);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,rb);
    CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE);
    glReadPixels(0,0,1,1,GL_RGBA,GL_UNSIGNED_BYTE,pixel);
    CHECK(pixel[0]==255 && pixel[1]==0 && pixel[2]==0 && pixel[3]==255);
    CHECK(registry.erase(peer,&broker,mip_ticket)); image.reset(); glDeleteRenderbuffers(1,&rb); glFinish();
    CHECK(old.retired());
    // Disconnect retires owned tickets, while a held import reference survives.
    glGenTextures(1,&target); glBindTexture(GL_TEXTURE_2D,target);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,2,2,0,GL_RGBA,GL_UNSIGNED_BYTE,red);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glFinish();
    uint32_t next=registry.create(peer,&broker,display,consumer,target,0,EGL_TRUE,nullptr,error);
    CHECK(next>ticket && error==EGL_SUCCESS);
    image=registry.get(peer,next); registry.clearOwner(&broker);
    CHECK(!registry.get(peer,next) && image); image.reset();
    glDeleteTextures(1,&target); glDeleteFramebuffers(1,&fbo);
    CHECK(glGetError()==GL_NO_ERROR);
    eglMakeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
    eglDestroyContext(display,consumer); eglDestroySurface(display,surface); eglTerminate(display);
    puts("TEXTURE_IMAGE_OK pixels independent-context source-exit ticket-exit siblings leases peer start owner invalid stale disconnect");
}
