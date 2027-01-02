#include "app_host.h"
#include "app_gpu_wire.h"
#include "render_wire.h"
#include "direct_decoder.h"
#include "host_unix_stream.h"
#include "texture_images.h"
#include <EGL/eglext.h>
#include <GLES2/gl2ext.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include <map>
#include <mutex>
#include <vector>

struct AppCodecGroup {
    struct Window { AHardwareBuffer *buffer = nullptr; RegisteredBuffer registered{}; struct stat lease{}; };
    struct Context {
        EGLContext context; pid_t pid; uint64_t start;
        std::shared_ptr<containercodec::ImageShareGroup> images;
    };
    std::mutex mutex;
    Window windows[WINDOW_COUNT];
    Window bitmaps[BITMAP_COUNT];
    Window *find(unsigned slot) {
        if (window_slot(slot)) return &windows[slot-WINDOW_FIRST];
        if (bitmap_slot(slot)) return &bitmaps[slot-BITMAP_FIRST];
        return nullptr;
    }
    std::map<unsigned, Context> contexts;
    containercodec::TextureImages texture_images;
    unsigned next = 0;
};

extern "C" AppCodecGroup *app_codec_group_open() { return new AppCodecGroup; }
extern "C" void app_codec_group_close(AppCodecGroup *g) {
    if (!g) return;
    for (auto &w : g->windows) if (w.buffer) AHardwareBuffer_release(w.buffer);
    for (auto &w : g->bitmaps) if (w.buffer) AHardwareBuffer_release(w.buffer);
    delete g;
}
extern "C" bool app_codec_publish(AppCodecGroup *g, AHardwareBuffer *b, const RegisteredBuffer *r, int lease) {
    if (!g || !b || !r || !g->find(r->info.slot)) return false;
    struct stat st;
    if (fstat(lease, &st) || !S_ISFIFO(st.st_mode)) return false;
    std::lock_guard<std::mutex> lock(g->mutex);
    auto &w = *g->find(r->info.slot);
    if (w.buffer) return false;
    AHardwareBuffer_acquire(b);
    w = {b, *r, st};
    return true;
}
extern "C" void app_codec_forget(AppCodecGroup *g, unsigned slot) {
    if (!g || !g->find(slot)) return;
    std::lock_guard<std::mutex> lock(g->mutex);
    auto &w = *g->find(slot);
    if (w.buffer) AHardwareBuffer_release(w.buffer);
    w = {};
}

namespace {
struct ImageBacking {
    AHardwareBuffer *buffer;
    int lease;
    ImageBacking(AHardwareBuffer *b, int fd) : buffer(b), lease(fd) {}
    ~ImageBacking() {
        // Normal object releases finish their current context here. Session
        // teardown already finished before unbinding. Avoid finishing every
        // ordinary FBO edit just to maintain the lifetime ledger.
        glFinish();
        AHardwareBuffer_release(buffer);
        if (lease>=0) close(lease);
    }
};
bool extension(const char *list, const char *name) {
    size_t n=strlen(name);
    for (const char *p=list; p && (p=strstr(p,name)); p+=n)
        if ((p==list || p[-1]==' ') && (!p[n] || p[n]==' ')) return true;
    return false;
}
bool image_support(EGLDisplay display) {
    return extension(eglQueryString(display,EGL_EXTENSIONS),"EGL_ANDROID_image_native_buffer") &&
        extension(eglQueryString(display,EGL_EXTENSIONS),"EGL_KHR_image_base") &&
        eglGetProcAddress("eglGetNativeClientBufferANDROID") && eglGetProcAddress("eglCreateImageKHR") &&
        eglGetProcAddress("eglDestroyImageKHR") && eglGetProcAddress("glEGLImageTargetTexture2DOES") &&
        eglGetProcAddress("glEGLImageTargetRenderbufferStorageOES");
}
bool read_full(int fd, void *p, size_t bytes, bool *clean_eof=nullptr) {
    auto *out = static_cast<unsigned char *>(p);
    size_t initial=bytes;
    if (clean_eof) *clean_eof=false;
    while (bytes) {
        ssize_t n = recv(fd, out, bytes, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) {
            if (clean_eof) *clean_eof=n==0 && bytes==initial;
            return false;
        }
        bytes -= n; out += n;
    }
    return true;
}
struct Session {
    AppCodecGroup *group;
    pid_t pid;
    uint64_t start;
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLConfig config{};
    EGLContext context = EGL_NO_CONTEXT;
    EGLSurface surface = EGL_NO_SURFACE;
    unsigned id = 0;
    int stream_fd = -1, lease = -1;
    AHardwareBuffer *target = nullptr;
    GLuint texture = 0, fbo = 0, stencil = 0;
    containercodec::DirectGles2Decoder decoder;

    Session(AppCodecGroup *g, pid_t p, uint64_t s) : group(g), pid(p), start(s) {}
    ~Session() {
        group->texture_images.clearOwner(this);
        if (context) {
            glFinish();
            clearTarget();
            if (texture) glDeleteTextures(1, &texture);
            if (fbo) glDeleteFramebuffers(1, &fbo);
            if (stencil) glDeleteRenderbuffers(1, &stencil);
            eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
            std::lock_guard<std::mutex> lock(group->mutex);
            group->contexts.erase(id);
            decoder.clearImageShareGroup();
            eglDestroyContext(display, context);
        }
        if (surface) eglDestroySurface(display, surface);
        if (stream_fd >= 0) close(stream_fd);
        if (display) eglReleaseThread();
    }
    void clearTarget() {
        if (context && fbo) {
            GLint old;
            glGetIntegerv(GL_FRAMEBUFFER_BINDING, &old);
            glBindFramebuffer(GL_FRAMEBUFFER, fbo);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
            glBindFramebuffer(GL_FRAMEBUFFER, old);
        }
        decoder.setDefaultFramebuffer(0);
        if (target) AHardwareBuffer_release(target);
        target = nullptr;
        if (lease >= 0) close(lease);
        lease = -1;
    }
    bool info(RenderMessage &m) {
        if (!display) {
            display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
            const EGLint attrs[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
                EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8,
                EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_STENCIL_SIZE, 8, EGL_NONE};
            EGLint n = 0;
            if (!eglInitialize(display, nullptr, nullptr) ||
                !eglChooseConfig(display, attrs, &config, 1, &n) || !n) return false;
        }
        // Attribute/value pairs from the actual host config. Window support is
        // supplied by the AHB FBO producer rather than the host EGL surface.
        const EGLint keys[] = {EGL_RED_SIZE,EGL_GREEN_SIZE,EGL_BLUE_SIZE,EGL_ALPHA_SIZE,
            EGL_DEPTH_SIZE,EGL_STENCIL_SIZE,EGL_BUFFER_SIZE,EGL_SAMPLE_BUFFERS,EGL_SAMPLES,
            EGL_CONFIG_CAVEAT,EGL_LEVEL,EGL_MAX_PBUFFER_WIDTH,EGL_MAX_PBUFFER_HEIGHT,EGL_MAX_PBUFFER_PIXELS};
        auto *out = reinterpret_cast<EGLint *>(m.data);
        for (unsigned i=0;i<sizeof(keys)/sizeof(*keys);++i) {
            out[i*2] = keys[i];
            if (!eglGetConfigAttrib(display, config, keys[i], &out[i*2+1])) return false;
        }
        m.size = 2*sizeof(keys); m.a[0] = 1; m.a[1] = APP_GPU_VERSION;
        m.a[2] = image_support(display);
        m.a[3] = containercodec::TextureImages::supported(display);
        return true;
    }
    bool open(RenderMessage &m, int fd) {
        unsigned share_id=m.a[2]; // info() replaces reply fields, including a[2].
        if (context || fd < 0 || m.size || m.a[0] != APP_GPU_VERSION || !info(m)) return false;
        int type; socklen_t size = sizeof(type);
        if (getsockopt(fd, SOL_SOCKET, SO_TYPE, &type, &size) || type != SOCK_STREAM) return false;
        struct sockaddr_storage addr{}; size = sizeof(addr);
        if (getpeername(fd, reinterpret_cast<sockaddr *>(&addr), &size) || addr.ss_family != AF_UNIX) return false;
        const EGLint attrs[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
        const EGLint dimensions[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
        {
            std::lock_guard<std::mutex> lock(group->mutex);
            EGLContext share = EGL_NO_CONTEXT;
            auto images=std::make_shared<containercodec::ImageShareGroup>();
            if (share_id) {
                auto found = group->contexts.find(share_id);
                if (found == group->contexts.end() || found->second.pid != pid ||
                    found->second.start != start) return false;
                share = found->second.context;
                images = found->second.images;
            }
            context = eglCreateContext(display, config, share, attrs);
            if (!context) return false;
            id = ++group->next;
            decoder.setImageShareGroup(images);
            group->contexts.emplace(id, AppCodecGroup::Context{context,pid,start,images});
        }
        surface = eglCreatePbufferSurface(display, config, dimensions);
        if (!surface || !eglMakeCurrent(display,surface,surface,context) || !decoder.initialize()) return false;
        AppGpuCaps caps{APP_GPU_VERSION,id,0,0,0,0,0,0};
        caps.features|=APP_GPU_POST_SUPPORTED;
        const GLenum keys[] = {GL_MAX_VERTEX_ATTRIBS,GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS,
            GL_MAX_TEXTURE_SIZE,GL_MAX_CUBE_MAP_TEXTURE_SIZE,GL_MAX_RENDERBUFFER_SIZE};
        uint32_t *values[] = {&caps.max_attribs,&caps.max_units,&caps.max_texture,&caps.max_cube,&caps.max_renderbuffer};
        for (unsigned i=0;i<5;++i) { GLint v=0; glGetIntegerv(keys[i],&v); if (v<=0) return false; *values[i]=v; }
        if (caps.max_attribs<16) return false;
        const char *extensions=reinterpret_cast<const char *>(glGetString(GL_EXTENSIONS));
        const char *version=reinterpret_cast<const char *>(glGetString(GL_VERSION));
        if ((image_support(display) || containercodec::TextureImages::supported(display)) &&
                extension(extensions,"GL_OES_EGL_image"))
            caps.features|=APP_GPU_EGL_IMAGE;
        int major=0,minor=0;
        if (version) sscanf(version,"OpenGL ES %d.%d",&major,&minor);
        const char *rgb=extensions ? strstr(extensions,"GL_OES_rgb8_rgba8") : nullptr;
        if (major>=3 || (rgb && (rgb==extensions || rgb[-1]==' ') &&
            (rgb[sizeof("GL_OES_rgb8_rgba8")-1]==' ' ||
             rgb[sizeof("GL_OES_rgb8_rgba8")-1]==0))) caps.features|=APP_GPU_RGB8_RGBA8;
        glGenTextures(1,&texture); glGenFramebuffers(1,&fbo); glGenRenderbuffers(1,&stencil);
        memcpy(m.data,&caps,sizeof(caps)); m.size=sizeof(caps); m.a[0]=1;
        struct timeval timeout{2,0};
        if (setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof(timeout)) ||
            setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&timeout,sizeof(timeout))) return false;
        stream_fd=fd;
        return true;
    }
    bool createTextureImage(RenderMessage &m) {
        // A context-free broker connection owns image tickets independently
        // of the source context's control/stream lifetime.
        if (context || m.size) return false;
        unsigned source=m.a[0],name=m.a[1];
        EGLint level=static_cast<EGLint>(m.a[2]);
        EGLBoolean preserved=m.a[3];
        if (!display && !info(m)) return false;
        EGLint error=EGL_BAD_CONTEXT;
        uint32_t ticket=0;
        {
            std::lock_guard<std::mutex> lock(group->mutex);
            auto found=group->contexts.find(source);
            if (found!=group->contexts.end() && found->second.pid==pid && found->second.start==start) {
                if (!name) error=EGL_BAD_PARAMETER;
                else if (preserved!=EGL_TRUE && preserved!=EGL_FALSE) error=EGL_BAD_PARAMETER;
                else ticket=group->texture_images.create({pid,start},this,display,found->second.context,
                    name,level,preserved,found->second.images->retain(GL_TEXTURE,name),error);
            }
        }
        m.a[0]=1; m.a[1]=error; m.a[2]=ticket; m.size=0;
        return true;
    }
    bool destroyTextureImage(RenderMessage &m) {
        if (context || m.size) return false;
        bool ok=group->texture_images.erase({pid,start},this,m.a[0]);
        m.a[0]=1; m.a[1]=ok ? EGL_SUCCESS : EGL_BAD_PARAMETER;
        return true;
    }
    bool targetTextureImage(RenderMessage &m) {
        if (!context || m.size || !m.a[1] ||
            (m.a[0]!=GL_TEXTURE_2D && m.a[0]!=GL_TEXTURE_EXTERNAL_OES && m.a[0]!=GL_RENDERBUFFER)) return false;
        auto image=group->texture_images.get({pid,start},m.a[2]);
        if (!image) { m.a[0]=1; m.a[1]=GL_INVALID_VALUE; return true; }
        bool rb=m.a[0]==GL_RENDERBUFFER;
        GLint bound=0;
        glGetIntegerv(rb ? GL_RENDERBUFFER_BINDING : GL_TEXTURE_BINDING_2D,&bound);
        if (rb ? static_cast<GLuint>(bound)!=m.a[1] : !glIsTexture(m.a[1])) return false;
        glFinish();
        GLenum previous=glGetError();
        if (previous) decoder.setPendingError(previous);
        if (rb) {
            auto target=reinterpret_cast<PFNGLEGLIMAGETARGETRENDERBUFFERSTORAGEOESPROC>(eglGetProcAddress("glEGLImageTargetRenderbufferStorageOES"));
            target(GL_RENDERBUFFER,image->image);
        } else {
            glBindTexture(GL_TEXTURE_2D,m.a[1]);
            auto target=reinterpret_cast<PFNGLEGLIMAGETARGETTEXTURE2DOESPROC>(eglGetProcAddress("glEGLImageTargetTexture2DOES"));
            target(GL_TEXTURE_2D,image->image);
            glBindTexture(GL_TEXTURE_2D,bound);
        }
        GLenum error=glGetError();
        if (!error) decoder.imageLifetimes()->import(rb ? GL_RENDERBUFFER : GL_TEXTURE,m.a[1],image);
        m.a[0]=1; m.a[1]=error;
        return true;
    }
    bool image(RenderMessage &m, int pixel, int writer) {
        if (!context || !image_support(display) || m.size!=sizeof(BufferInfo) || pixel<0 || writer<0 ||
                (m.a[0]!=GL_TEXTURE_2D && m.a[0]!=GL_TEXTURE_EXTERNAL_OES && m.a[0]!=GL_RENDERBUFFER) ||
                !m.a[1]) return false;
        BufferInfo info; memcpy(&info,m.data,sizeof(info));
        if (!(bitmap_slot(info.slot) || window_slot(info.slot))) return false;
        AHardwareBuffer *buffer=nullptr;
        {
            std::lock_guard<std::mutex> lock(group->mutex);
            auto &w=*group->find(info.slot);
            struct stat st;
            if (!w.buffer || !matches_buffer(&w.registered,&info,pixel) ||
                    fstat(writer,&st) || !S_ISFIFO(st.st_mode) || st.st_dev!=w.lease.st_dev ||
                    st.st_ino!=w.lease.st_ino || (fcntl(writer,F_GETFL)&O_ACCMODE)!=O_WRONLY) return false;
            AHardwareBuffer_Desc desc{}; AHardwareBuffer_describe(w.buffer,&desc);
            uint64_t required=m.a[0]==GL_RENDERBUFFER ? AHARDWAREBUFFER_USAGE_GPU_FRAMEBUFFER :
                AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE;
            if (!(desc.usage & required)) return false;
            buffer=w.buffer; AHardwareBuffer_acquire(buffer);
        }
        bool renderbuffer=m.a[0]==GL_RENDERBUFFER;
        GLint bound=0;
        glGetIntegerv(renderbuffer ? GL_RENDERBUFFER_BINDING : GL_TEXTURE_BINDING_2D,&bound);
        if (renderbuffer ? static_cast<GLuint>(bound)!=m.a[1] : !glIsTexture(m.a[1])) {
            AHardwareBuffer_release(buffer); return false;
        }
        int retained=fcntl(writer,F_DUPFD_CLOEXEC,0);
        if (retained<0) { AHardwareBuffer_release(buffer); return false; }
        auto backing=std::make_shared<ImageBacking>(buffer,retained);
        // SF seals its screenshot with glFinish before returning capture's
        // completed fence. The guest consumer waits that fence before import.
        // Finish this context before replacing any old sibling/lease as well.
        glFinish();
        GLenum previous=glGetError();
        if (previous) decoder.setPendingError(previous);
        auto client=reinterpret_cast<PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC>(eglGetProcAddress("eglGetNativeClientBufferANDROID"));
        auto create=reinterpret_cast<PFNEGLCREATEIMAGEKHRPROC>(eglGetProcAddress("eglCreateImageKHR"));
        auto destroy=reinterpret_cast<PFNEGLDESTROYIMAGEKHRPROC>(eglGetProcAddress("eglDestroyImageKHR"));
        const EGLint attrs[]={EGL_IMAGE_PRESERVED_KHR,EGL_TRUE,EGL_NONE};
        EGLImageKHR imported=create(display,EGL_NO_CONTEXT,EGL_NATIVE_BUFFER_ANDROID,client(buffer),attrs);
        bool ok=imported!=EGL_NO_IMAGE_KHR;
        GLenum error=GL_OUT_OF_MEMORY;
        if (ok) {
            if (!renderbuffer) {
                // GL2Encoder maps external RGBA samplers/bindings to 2D.
                // Its active native 2D binding may currently belong to the
                // other guest target, so change storage without changing it.
                glBindTexture(GL_TEXTURE_2D,m.a[1]);
                auto target=reinterpret_cast<PFNGLEGLIMAGETARGETTEXTURE2DOESPROC>(eglGetProcAddress("glEGLImageTargetTexture2DOES"));
                target(GL_TEXTURE_2D,imported);
                glBindTexture(GL_TEXTURE_2D,bound);
            } else {
                auto target=reinterpret_cast<PFNGLEGLIMAGETARGETRENDERBUFFERSTORAGEOESPROC>(eglGetProcAddress("glEGLImageTargetRenderbufferStorageOES"));
                target(GL_RENDERBUFFER,imported);
            }
            // Native GL siblings retain the backing after this image dies.
            destroy(display,imported);
            error=glGetError();
            ok=error==GL_NO_ERROR;
            if (ok) decoder.imageLifetimes()->import(renderbuffer ? GL_RENDERBUFFER : GL_TEXTURE,m.a[1],backing);
        }
        m.a[0]=1; m.a[1]=ok ? GL_NO_ERROR : error; m.size=0;
        return true;
    }
    bool bind(RenderMessage &m, int pixel, int writer) {
        if (!context || m.size != sizeof(BufferInfo) || pixel<0 || writer<0) return false;
        BufferInfo info; memcpy(&info,m.data,sizeof(info));
        if (!window_slot(info.slot)) return false;
        AHardwareBuffer *b = nullptr;
        {
            std::lock_guard<std::mutex> lock(group->mutex);
            auto &w=group->windows[info.slot-WINDOW_FIRST];
            struct stat st;
            if (!w.buffer || !matches_buffer(&w.registered,&info,pixel) ||
                fstat(writer,&st) || !S_ISFIFO(st.st_mode) || st.st_dev!=w.lease.st_dev ||
                st.st_ino!=w.lease.st_ino || (fcntl(writer,F_GETFL)&O_ACCMODE)!=O_WRONLY) return false;
            AHardwareBuffer_Desc desc{}; AHardwareBuffer_describe(w.buffer,&desc);
            if (!(desc.usage & AHARDWAREBUFFER_USAGE_GPU_FRAMEBUFFER)) return false;
            b=w.buffer; AHardwareBuffer_acquire(b);
        }
        glFinish(); clearTarget();
        target=b; lease=writer;
        auto client=reinterpret_cast<PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC>(eglGetProcAddress("eglGetNativeClientBufferANDROID"));
        auto create=reinterpret_cast<PFNEGLCREATEIMAGEKHRPROC>(eglGetProcAddress("eglCreateImageKHR"));
        auto destroy=reinterpret_cast<PFNEGLDESTROYIMAGEKHRPROC>(eglGetProcAddress("eglDestroyImageKHR"));
        auto imageTarget=reinterpret_cast<PFNGLEGLIMAGETARGETTEXTURE2DOESPROC>(eglGetProcAddress("glEGLImageTargetTexture2DOES"));
        if (!client || !create || !destroy || !imageTarget) return false;
        GLint old_tex,old_rb,old_fbo;
        glGetIntegerv(GL_TEXTURE_BINDING_2D,&old_tex); glGetIntegerv(GL_RENDERBUFFER_BINDING,&old_rb);
        glGetIntegerv(GL_FRAMEBUFFER_BINDING,&old_fbo);
        const EGLint attrs[]={EGL_IMAGE_PRESERVED_KHR,EGL_TRUE,EGL_NONE};
        EGLImageKHR image=create(display,EGL_NO_CONTEXT,EGL_NATIVE_BUFFER_ANDROID,client(b),attrs);
        if (!image) return false;
        glBindTexture(GL_TEXTURE_2D,texture); imageTarget(GL_TEXTURE_2D,image); destroy(display,image);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        glBindRenderbuffer(GL_RENDERBUFFER,stencil);
        glRenderbufferStorage(GL_RENDERBUFFER,GL_STENCIL_INDEX8,info.width,info.height);
        glBindFramebuffer(GL_FRAMEBUFFER,fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,texture,0);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_STENCIL_ATTACHMENT,GL_RENDERBUFFER,stencil);
        GLenum complete=glCheckFramebufferStatus(GL_FRAMEBUFFER);
        glBindTexture(GL_TEXTURE_2D,old_tex); glBindRenderbuffer(GL_RENDERBUFFER,old_rb);
        glBindFramebuffer(GL_FRAMEBUFFER,old_fbo);
        if (complete!=GL_FRAMEBUFFER_COMPLETE || glGetError()!=GL_NO_ERROR) return false;
        decoder.setDefaultFramebuffer(fbo);
        m.a[0]=1; m.a[1]=info.width; m.a[2]=info.height; m.size=0;
        return true;
    }
};
}

extern "C" bool app_codec_serve(AppCodecGroup *group, int control, pid_t pid, uint64_t start, int journal) {
    Session session(group,pid,start);
    ChecksumCalculator checksum; checksum.setVersion(0);
    unsigned commands=0,packets=0,frames=0,images=0,posts=0;
    bool ok=true;
    for (;;) {
        struct pollfd p[]={{control,POLLIN,0},{session.stream_fd,POLLIN,0}};
        int ready; do { ready=poll(p,2,-1); } while (ready<0 && errno==EINTR);
        if (ready<0) { ok=false; break; }
        if (p[1].revents) {
            uint32_t header[2];
            bool clean_eof=false;
            if (!read_full(session.stream_fd,header,sizeof(header),&clean_eof)) { ok=clean_eof; break; }
            if (header[1]<8 || header[1]>64u*1024u*1024u) { ok=false; break; }
            std::vector<uint8_t> bytes(header[1]); memcpy(bytes.data(),header,8);
            containercodec::HostUnixStream stream(session.stream_fd);
            if (!read_full(session.stream_fd,bytes.data()+8,bytes.size()-8) ||
                session.decoder.decodePacket(bytes.data(),bytes.size(),&stream,&checksum)!=bytes.size() || stream.failed()) {
                dprintf(journal,"app codec rejected pid=%d opcode=%u bytes=%u reason=%s\n",pid,header[0],header[1],
                    session.decoder.protocolFault()?session.decoder.protocolFault():"transport");
                ok=false; break;
            }
            ++packets;
        }
        if (!p[0].revents) continue;
        RenderMessage m{}; size_t bytes=0; int fds[MAX_FDS];
        int count=receive_message(control,&m,sizeof(m),&bytes,fds,MAX_FDS);
        if (count<0 || !bytes) { ok=!bytes && errno==EPIPE; break; }
        const size_t header=offsetof(RenderMessage,data);
        ok=bytes>=header && m.size<=RENDER_BYTES && bytes==header+m.size;
        unsigned op=m.op;
        if (ok && op==APP_GPU_INFO) ok=!count && !m.size && !session.context && session.info(m);
        else if (ok && op==APP_GPU_OPEN) {
            ok=count==1 && session.open(m,fds[0]);
            if (ok) fds[0]=-1;
        } else if (ok && op==APP_GPU_BIND) {
            ok=count==2 && session.bind(m,fds[0],fds[1]);
            // bind takes the lease even when a later EGL import step fails.
            if (count==2 && session.lease==fds[1]) fds[1]=-1;
        } else if (ok && op==APP_GPU_IMAGE) {
            unsigned target=m.a[0];
            BufferInfo source{};
            if (m.size==sizeof(source)) memcpy(&source,m.data,sizeof(source));
            ok=count==2 && session.image(m,fds[0],fds[1]);
            if (ok && ++images<=8)
                dprintf(journal,"app image pid=%d context=%u import=%u target=%#x error=%u slot=%u size=%ux%u\n",
                    pid,session.id,images,target,m.a[1],source.slot,source.width,source.height);
        } else if (ok && op==APP_GPU_TEXTURE_IMAGE_CREATE) {
            unsigned source=m.a[0],name=m.a[1];
            ok=!count && session.createTextureImage(m);
            if (ok && ++images<=8)
                dprintf(journal,"app texture image pid=%d source=%u texture=%u ticket=%u error=%#x\n",pid,source,name,m.a[2],m.a[1]);
        } else if (ok && op==APP_GPU_TEXTURE_IMAGE_TARGET) {
            unsigned ticket=m.a[2];
            ok=!count && session.targetTextureImage(m);
            if (ok && ++images<=8)
                dprintf(journal,"app texture target pid=%d context=%u ticket=%u error=%#x\n",pid,session.id,ticket,m.a[1]);
        } else if (ok && op==APP_GPU_TEXTURE_IMAGE_DESTROY) {
            ok=!count && session.destroyTextureImage(m);
        } else if (ok && (op==APP_GPU_FINISH || op==APP_GPU_UNBIND || op==APP_GPU_POST)) {
            ok=!count && !m.size && session.context && (op!=APP_GPU_POST || session.target);
            if (ok) {
                glFinish();
                // A -1 queue fence is valid after this host acknowledgement.
                if (op==APP_GPU_UNBIND || op==APP_GPU_POST) session.clearTarget();
                if (op!=APP_GPU_UNBIND) ++frames;
                if (op==APP_GPU_POST) ++posts;
                m.a[0]=1;
            }
        } else ok=false;
        for (int i=0;i<count;++i) if (fds[i]>=0) close(fds[i]);
        if (!ok) { dprintf(journal,"app codec control rejected pid=%d op=%u fds=%d\n",pid,op,count); break; }
        ++commands;
        if (op==APP_GPU_OPEN || (op==APP_GPU_BIND && !frames) ||
                ((op==APP_GPU_FINISH || op==APP_GPU_POST) && frames<=3))
            dprintf(journal,"app codec pid=%d op=%u context=%u result=%u frames=%u\n",pid,op,session.id,m.a[0],frames);
        if (send(control,&m,header+m.size,MSG_NOSIGNAL)!=static_cast<ssize_t>(header+m.size)) { ok=false; break; }
    }
    dprintf(journal,"app codec closed pid=%d commands=%u packets=%u frames=%u images=%u posts=%u ok=%d\n",
            pid,commands,packets,frames,images,posts,ok);
    return ok;
}
