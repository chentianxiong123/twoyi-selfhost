// Application EGL producer. SF uses the separate existing vendor driver.
#define EGL_EGLEXT_PROTOTYPES 1
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <system/window.h>
#include <hardware/gralloc.h>
#include "window_handle.h"
#include "app_gpu_wire.h"
#include "render_wire.h"
#include "guest_unix_stream.h"
#include "GL2Encoder.h"
#include "gfxstream/guest/GLClientState.h"
#include "gfxstream/guest/GLSharedGroup.h"
#include "gfxstream/guest/ChecksumCalculator.h"
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <algorithm>
#include <map>
#include <memory>
#include <mutex>
#include <set>

using namespace gfxstream::guest;
using containercodec::GuestUnixStream;
namespace {
char display_handle,config_handle;
thread_local EGLint error=EGL_SUCCESS;
struct Surface;
struct Context {
    int control=-1,fd=-1;
    unsigned id=0;
    bool owned=false;
    bool first_current=true;
    bool post_supported=false;
    const char *extensions="";
    pthread_t owner{};
    Surface *surface=nullptr;
    ChecksumCalculator checksum;
    GLClientState state{2,0};
    GLSharedGroupPtr shared;
    std::unique_ptr<GuestUnixStream> stream;
    std::unique_ptr<GL2Encoder> encoder;
    ~Context() {
        encoder.reset(); stream.reset();
        if (control>=0) close(control);
        if (fd>=0) close(fd);
    }
};
struct Surface {
    ANativeWindow *window=nullptr;
    ANativeWindowBuffer *buffer=nullptr;
    Context *owner=nullptr;
    int width=1,height=1;
};
struct Image {
    ClientHandle handle{};
    int lease=-1;
    unsigned ticket=0;
    Image() { handle.fd=-1; }
    ~Image() { if (handle.fd>=0) close(handle.fd); if (lease>=0) close(lease); }
};
std::recursive_mutex mutex;
std::set<Context *> contexts;
std::set<Surface *> surfaces;
std::set<Image *> images;
std::set<char *> syncs;
std::map<EGLint,EGLint> config_attrs;
thread_local Context *current=nullptr;
bool initialized=false;
bool image_capable=false;
bool texture_image_capable=false;
int image_control=-1;
unsigned texture_image_count=0;
EGLBoolean bad(EGLint e) { error=e; return EGL_FALSE; }
bool valid(EGLDisplay d) { if (d!=&display_handle) return bad(EGL_BAD_DISPLAY); return true; }
gl2_client_context_t *accessor() { return current ? current->encoder.get() : nullptr; }
const GLubyte *codec_string(void *self, GLenum name) {
    const char *text=nullptr;
    switch (name) {
        case GL_VENDOR: text="AndroidContainer"; break;
        case GL_RENDERER: text="gfxstream public ES2 codec / native host GLES"; break;
        case GL_VERSION: text="OpenGL ES 2.0 AndroidContainer"; break;
        case GL_SHADING_LANGUAGE_VERSION: text="OpenGL ES GLSL ES 1.00"; break;
        case GL_EXTENSIONS: text=current ? current->extensions : ""; break;
        default: static_cast<GL2Encoder *>(self)->setError(GL_INVALID_ENUM);
    }
    return reinterpret_cast<const GLubyte *>(text);
}
int connect_control() {
    int fd=socket(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0);
    if (fd<0) return -1;
    sockaddr_un addr{}; addr.sun_family=AF_UNIX;
    strcpy(addr.sun_path,"/dev/socket/app_gpu");
    if (connect(fd,reinterpret_cast<sockaddr *>(&addr),sizeof(addr))) { close(fd); return -1; }
    struct timeval timeout{8,0};
    if (setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&timeout,sizeof(timeout)) ||
        setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof(timeout))) { close(fd); return -1; }
    return fd;
}
bool rpc(int fd, RenderMessage &m, const int *fds=nullptr, unsigned count=0) {
    size_t header=offsetof(RenderMessage,data);
    unsigned op=m.op;
    if (!send_rights(fd,&m,header+m.size,fds,count)) return false;
    ssize_t n;
    do { n=recv(fd,&m,sizeof(m),MSG_TRUNC); } while (n<0 && errno==EINTR);
    return n>=static_cast<ssize_t>(header) && m.op==op && m.size<=RENDER_BYTES &&
        n==static_cast<ssize_t>(header+m.size) && m.a[0]==1;
}
bool barrier(Context *c) {
    // A synchronous codec opcode orders stream traffic before seqpacket control.
    c->encoder->glFinish(c->encoder.get());
    return c->stream->flush()==0;
}
bool control(Context *c, unsigned op) {
    if (!barrier(c)) return false;
    RenderMessage m{}; m.op=op;
    return rpc(c->control,m);
}
void image_target(void *self, GLenum target, GLeglImageOES opaque) {
    std::lock_guard<std::recursive_mutex> lock(mutex);
    auto *encoder=static_cast<GL2Encoder *>(self);
    auto *image=static_cast<Image *>(opaque);
    if (!current || current->encoder.get()!=encoder || !images.count(image)) {
        encoder->setError(GL_INVALID_VALUE); return;
    }
    if (target!=GL_TEXTURE_2D && target!=GL_TEXTURE_EXTERNAL_OES && target!=GL_RENDERBUFFER) {
        encoder->setError(GL_INVALID_ENUM); return;
    }
    GLuint name=target==GL_RENDERBUFFER ? current->state.boundRenderbuffer() : current->state.getBoundTexture(target);
    if (!name) { encoder->setError(GL_INVALID_OPERATION); return; }
    RenderMessage m{}; m.op=image->ticket ? APP_GPU_TEXTURE_IMAGE_TARGET : APP_GPU_IMAGE;
    m.a[0]=target; m.a[1]=name; m.a[2]=image->ticket;
    if (!image->ticket) { m.size=sizeof(BufferInfo); memcpy(m.data,&image->handle.info,sizeof(BufferInfo)); }
    int rights[]={image->handle.fd,image->lease};
    if (!barrier(current) || !rpc(current->control,m,image->ticket ? nullptr : rights,image->ticket ? 0 : 2)) {
        encoder->setError(GL_INVALID_OPERATION); return;
    }
    if (m.a[1]) { encoder->setError(m.a[1]); return; }
    encoder->associateEGLImage(target,opaque,image->handle.info.width,image->handle.info.height);
}
bool acquire(Context *c, Surface *s) {
    if (!s->window || s->buffer) return true;
    int fence=-1;
    ANativeWindowBuffer *b=nullptr;
    int result=s->window->dequeueBuffer(s->window,&b,&fence);
    if (result) { fprintf(stderr,"Container EGL: dequeue failed error=%d\n",result); return false; }
    if (fence>=0) {
        pollfd p{fence,POLLIN,0};
        int rc; do { rc=poll(&p,1,2000); } while (rc<0 && errno==EINTR);
        if (rc!=1 || p.revents!=POLLIN) {
            fprintf(stderr,"Container EGL: acquire fence failed poll=%d events=%d\n",rc,p.revents);
            // An unsignaled acquire still belongs to the buffer. Transfer it
            // to cancelBuffer; never replace it with an already-complete -1.
            if (b) s->window->cancelBuffer(s->window,b,fence);
            else close(fence);
            return false;
        }
        close(fence);
    }
    ClientHandle h{};
    if (!b || b->common.magic!=ANDROID_NATIVE_BUFFER_MAGIC ||
        !unpack_graphic_handle(b->handle,&h) || !window_slot(h.info.slot) ||
        b->width!=static_cast<int>(h.info.width) || b->height!=static_cast<int>(h.info.height) ||
        b->stride!=static_cast<int>(h.info.stride) || b->format!=static_cast<int>(h.info.format)) {
        fprintf(stderr,"Container EGL: unsupported window handle\n");
        if (b) s->window->cancelBuffer(s->window,b,-1);
        return false;
    }
    RenderMessage m{}; m.op=APP_GPU_BIND; m.size=sizeof(h.info);
    memcpy(m.data,&h.info,sizeof(h.info));
    int rights[]={h.fd,b->handle->data[1]};
    if (!barrier(c) || !rpc(c->control,m,rights,2)) {
        fprintf(stderr,"Container EGL: host target bind failed slot=%u size=%ux%u\n",h.info.slot,h.info.width,h.info.height);
        s->window->cancelBuffer(s->window,b,-1); return false;
    }
    s->buffer=b; s->width=b->width; s->height=b->height;
    return true;
}
bool detach(Context *c) {
    Surface *s=c->surface;
    if ((!s || !s->window) && !barrier(c)) return false;
    if (s && s->window && s->buffer) {
        if (!control(c,APP_GPU_UNBIND)) return false;
        int rc=s->window->cancelBuffer(s->window,s->buffer,-1);
        s->buffer=nullptr;
        if (rc) return false;
    }
    if (s) s->owner=nullptr;
    c->surface=nullptr; c->owned=false;
    return true;
}
}

extern "C" {
EGLint eglGetError() { EGLint e=error; error=EGL_SUCCESS; return e; }
EGLDisplay eglGetDisplay(EGLNativeDisplayType id) { return id==EGL_DEFAULT_DISPLAY ? &display_handle : EGL_NO_DISPLAY; }
EGLBoolean eglInitialize(EGLDisplay d,EGLint *major,EGLint *minor) {
    std::lock_guard<std::recursive_mutex> lock(mutex);
    if (!valid(d)) return EGL_FALSE;
    if (!initialized) {
        int fd=connect_control();
        if (fd<0) return bad(EGL_NOT_INITIALIZED);
        RenderMessage m{}; m.op=APP_GPU_INFO;
        bool ok=rpc(fd,m) && m.a[1]==APP_GPU_VERSION && m.size && m.size%(2*sizeof(EGLint))==0;
        close(fd);
        if (!ok) return bad(EGL_NOT_INITIALIZED);
        image_capable=m.a[2]!=0;
        texture_image_capable=m.a[3]!=0;
        for (unsigned i=0;i<m.size/(2*sizeof(EGLint));++i) {
            EGLint pair[2]; memcpy(pair,m.data+i*sizeof(pair),sizeof(pair)); config_attrs[pair[0]]=pair[1];
        }
        gl2_client_context_t::setContextAccessor(&accessor);
        initialized=true;
        fprintf(stderr,"Container EGL: public codec initialized pid=%d\n",getpid());
    }
    if (major) *major=1;
    if (minor) *minor=4;
    return EGL_TRUE;
}
EGLBoolean eglTerminate(EGLDisplay d) { return valid(d); }
const char *eglQueryString(EGLDisplay d,EGLint key) {
    if (!d && key==EGL_EXTENSIONS) return "";
    if (!valid(d)) return nullptr;
    switch (key) {
        case EGL_VENDOR: return "AndroidContainer";
        case EGL_VERSION: return "1.4 AndroidContainer public GLES codec";
        case EGL_CLIENT_APIS: return "OpenGL_ES";
        case EGL_EXTENSIONS:
            if (image_capable && texture_image_capable) return
                "EGL_KHR_image_base EGL_ANDROID_image_native_buffer EGL_KHR_gl_texture_2D_image EGL_KHR_fence_sync";
            if (texture_image_capable) return "EGL_KHR_image_base EGL_KHR_gl_texture_2D_image EGL_KHR_fence_sync";
            return image_capable ? "EGL_KHR_image_base EGL_ANDROID_image_native_buffer EGL_KHR_fence_sync" : "EGL_KHR_fence_sync";
        default: bad(EGL_BAD_PARAMETER); return nullptr;
    }
}
EGLBoolean eglGetConfigs(EGLDisplay d,EGLConfig *out,EGLint cap,EGLint *count) {
    if (!valid(d)) return EGL_FALSE;
    if (!count || cap<0) return bad(EGL_BAD_PARAMETER);
    *count=(!out || cap>0) ? 1 : 0;
    if (out && cap>0) *out=&config_handle;
    return EGL_TRUE;
}
EGLBoolean eglGetConfigAttrib(EGLDisplay d,EGLConfig config,EGLint key,EGLint *value) {
    std::lock_guard<std::recursive_mutex> lock(mutex);
    if (!valid(d)) return EGL_FALSE;
    if (config!=&config_handle || !value) return bad(EGL_BAD_CONFIG);
    switch (key) {
        case EGL_CONFIG_ID: *value=1; break;
        case EGL_NATIVE_VISUAL_ID: *value=FORMAT_RGBA8888; break;
        case EGL_DEPTH_SIZE: *value=0; break; // Window FBO has stencil, no depth attachment.
        case EGL_NATIVE_VISUAL_TYPE: *value=0; break;
        case EGL_NATIVE_RENDERABLE: *value=EGL_TRUE; break;
        case EGL_SURFACE_TYPE: *value=EGL_WINDOW_BIT|EGL_PBUFFER_BIT; break;
        case EGL_RENDERABLE_TYPE: case EGL_CONFORMANT: *value=EGL_OPENGL_ES2_BIT; break;
        case EGL_COLOR_BUFFER_TYPE: *value=EGL_RGB_BUFFER; break;
        case EGL_MIN_SWAP_INTERVAL: *value=0; break;
        case EGL_MAX_SWAP_INTERVAL: *value=1; break;
        case EGL_TRANSPARENT_TYPE: *value=EGL_NONE; break;
        case EGL_BIND_TO_TEXTURE_RGB: case EGL_BIND_TO_TEXTURE_RGBA: *value=EGL_FALSE; break;
        case EGL_RECORDABLE_ANDROID: case EGL_FRAMEBUFFER_TARGET_ANDROID: *value=EGL_FALSE; break;
        default:
            if (!config_attrs.count(key)) return bad(EGL_BAD_ATTRIBUTE);
            *value=config_attrs[key];
    }
    return EGL_TRUE;
}
EGLBoolean eglChooseConfig(EGLDisplay d,const EGLint *attrs,EGLConfig *out,EGLint cap,EGLint *count) {
    if (!eglGetConfigs(d,out,cap,count)) return EGL_FALSE;
    for (const EGLint *a=attrs;a && *a!=EGL_NONE;a+=2) {
        if (a[1]==EGL_DONT_CARE) continue;
        EGLint v;
        if (!eglGetConfigAttrib(d,&config_handle,a[0],&v)) return EGL_FALSE;
        switch (a[0]) {
            case EGL_SURFACE_TYPE: case EGL_RENDERABLE_TYPE: case EGL_CONFORMANT:
                if ((v&a[1])!=a[1]) *count=0; break;
            case EGL_RED_SIZE: case EGL_GREEN_SIZE: case EGL_BLUE_SIZE: case EGL_ALPHA_SIZE:
            case EGL_DEPTH_SIZE: case EGL_STENCIL_SIZE: case EGL_BUFFER_SIZE:
            case EGL_SAMPLE_BUFFERS: case EGL_SAMPLES:
                if (v<a[1]) *count=0; break;
            default: if (v!=a[1]) *count=0;
        }
    }
    return EGL_TRUE;
}
EGLContext eglCreateContext(EGLDisplay d,EGLConfig config,EGLContext share,const EGLint *attrs) {
    std::lock_guard<std::recursive_mutex> lock(mutex);
    if (!valid(d)) return EGL_NO_CONTEXT;
    if (config!=&config_handle) { bad(EGL_BAD_CONFIG); return EGL_NO_CONTEXT; }
    Context *other=static_cast<Context *>(share);
    if (other && !contexts.count(other)) { bad(EGL_BAD_CONTEXT); return EGL_NO_CONTEXT; }
    for (const EGLint *a=attrs;a && *a!=EGL_NONE;a+=2) {
        if ((a[0]==EGL_CONTEXT_CLIENT_VERSION && a[1]==2) ||
            (a[0]==EGL_CONTEXT_MINOR_VERSION_KHR && a[1]==0) ||
            (a[0]==EGL_CONTEXT_FLAGS_KHR && a[1]==0) ||
            (a[0]==EGL_CONTEXT_PRIORITY_LEVEL_IMG && (a[1]==EGL_CONTEXT_PRIORITY_HIGH_IMG ||
                a[1]==EGL_CONTEXT_PRIORITY_MEDIUM_IMG || a[1]==EGL_CONTEXT_PRIORITY_LOW_IMG))) continue;
        bad(EGL_BAD_MATCH); return EGL_NO_CONTEXT;
    }
    auto c=std::make_unique<Context>();
    c->control=connect_control();
    int pair[2];
    if (c->control<0 || socketpair(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0,pair)) { bad(EGL_BAD_ALLOC); return EGL_NO_CONTEXT; }
    c->fd=pair[0];
    RenderMessage m{}; m.op=APP_GPU_OPEN; m.a[0]=APP_GPU_VERSION; m.a[2]=other ? other->id : 0;
    bool ok=rpc(c->control,m,&pair[1],1);
    close(pair[1]);
    AppGpuCaps caps{};
    if (m.size==sizeof(caps)) memcpy(&caps,m.data,sizeof(caps));
    if (!ok || caps.version!=APP_GPU_VERSION || caps.max_attribs<16) { bad(EGL_BAD_ALLOC); return EGL_NO_CONTEXT; }
    c->id=caps.context;
    c->post_supported=(caps.features&APP_GPU_POST_SUPPORTED)!=0;
    c->checksum.setVersion(0);
    c->shared=other ? other->shared : GLSharedGroupPtr(new GLSharedGroup());
    c->stream=std::make_unique<GuestUnixStream>(c->fd);
    c->encoder=std::make_unique<GL2Encoder>(c->stream.get(),&c->checksum);
    HostDriverCaps host{};
    host.max_vertex_attribs=caps.max_attribs; host.max_combined_texture_image_units=caps.max_units;
    host.max_texture_size=caps.max_texture; host.max_texture_size_cube_map=caps.max_cube;
    host.max_renderbuffer_size=caps.max_renderbuffer; host.max_color_attachments=1; host.max_draw_buffers=1;
    c->encoder->setVersion(2,0,2,0);
    c->encoder->setClientState(&c->state); c->state.initFromCaps(host);
    c->encoder->setClientStateMakeCurrent(&c->state,2,0,2,0);
    c->encoder->setSharedGroup(c->shared);
    // Skia wraps an RGBA8 window target only when this ES2 capability is
    // advertised. It adds formats to existing core calls, not new opcodes.
    if (caps.features&APP_GPU_RGB8_RGBA8) c->extensions="GL_OES_rgb8_rgba8";
    if (caps.features&APP_GPU_EGL_IMAGE) c->extensions=(caps.features&APP_GPU_RGB8_RGBA8) ?
        "GL_OES_rgb8_rgba8 GL_OES_EGL_image GL_OES_EGL_image_external" :
        "GL_OES_EGL_image GL_OES_EGL_image_external";
    c->encoder->setExtensions(c->extensions,{}); c->encoder->setInitialized(); c->encoder->setNoHostError(false);
    // Upstream defaults advertise ES3 and external images even for an ES2
    // encoder. Describe only the capabilities this transport actually exposes.
    c->encoder->glGetString=&codec_string;
    c->encoder->glEGLImageTargetTexture2DOES=&image_target;
    c->encoder->glEGLImageTargetRenderbufferStorageOES=&image_target;
    Context *result=c.release(); contexts.insert(result);
    fprintf(stderr,"Container EGL: context=%u public encoder ES2 stencil=8\n",result->id);
    return result;
}
EGLBoolean eglDestroyContext(EGLDisplay d,EGLContext handle) {
    std::lock_guard<std::recursive_mutex> lock(mutex);
    auto *c=static_cast<Context *>(handle);
    if (!valid(d)) return EGL_FALSE;
    if (!contexts.count(c)) return bad(EGL_BAD_CONTEXT);
    if (c->owned && !pthread_equal(c->owner,pthread_self())) return bad(EGL_BAD_ACCESS);
    if (c->owned && !detach(c)) return bad(EGL_CONTEXT_LOST);
    if (current==c) current=nullptr;
    contexts.erase(c); delete c;
    return EGL_TRUE;
}
EGLSurface eglCreateWindowSurface(EGLDisplay d,EGLConfig config,EGLNativeWindowType window,const EGLint *attrs) {
    std::lock_guard<std::recursive_mutex> lock(mutex);
    if (!valid(d)) return EGL_NO_SURFACE;
    if (config!=&config_handle) { bad(EGL_BAD_CONFIG); return EGL_NO_SURFACE; }
    auto *w=reinterpret_cast<ANativeWindow *>(window);
    if (!w || w->common.magic!=ANDROID_NATIVE_WINDOW_MAGIC) { bad(EGL_BAD_NATIVE_WINDOW); return EGL_NO_SURFACE; }
    for (const EGLint *a=attrs;a && *a!=EGL_NONE;a+=2)
        if (a[0]!=EGL_RENDER_BUFFER || a[1]!=EGL_BACK_BUFFER) {
            fprintf(stderr,"Container EGL: unsupported window attribute %#x=%#x\n",a[0],a[1]);
            bad(EGL_BAD_ATTRIBUTE); return EGL_NO_SURFACE;
        }
    for (auto *s : surfaces) if (s->window==w) { bad(EGL_BAD_ALLOC); return EGL_NO_SURFACE; }
    // Android's libEGL wrapper owns API connect/disconnect and applies the
    // native visual. Reconnecting here rejects its already-connected Surface.
    int usage=native_window_set_usage(w,GRALLOC_USAGE_HW_RENDER|GRALLOC_USAGE_HW_TEXTURE);
    int format=native_window_set_buffers_format(w,FORMAT_RGBA8888);
        // A native GL FBO has its origin at the bottom of this linear AHB.
        // Carry the correction with the queued buffer so SF also transforms
        // crops and subwindows, without changing software producers.
    int transform=native_window_set_buffers_transform(w,NATIVE_WINDOW_TRANSFORM_FLIP_V);
    int width=0,height=0;
    int qw=w->query(w,NATIVE_WINDOW_WIDTH,&width),qh=w->query(w,NATIVE_WINDOW_HEIGHT,&height);
    if (usage || format || transform || qw || qh || !panel_size(width,height)) {
        fprintf(stderr,"Container EGL: rejected window %dx%d usage=%d format=%d transform=%d query=%d/%d\n",
                width,height,usage,format,transform,qw,qh);
        bad(EGL_BAD_NATIVE_WINDOW); return EGL_NO_SURFACE;
    }
    auto *s=new Surface; s->window=w; s->width=width; s->height=height;
    w->common.incRef(&w->common); surfaces.insert(s);
    fprintf(stderr,"Container EGL: window surface %dx%d\n",width,height);
    return s;
}
EGLSurface eglCreatePbufferSurface(EGLDisplay d,EGLConfig config,const EGLint *attrs) {
    std::lock_guard<std::recursive_mutex> lock(mutex);
    if (!valid(d)) return EGL_NO_SURFACE;
    if (config!=&config_handle) { bad(EGL_BAD_CONFIG); return EGL_NO_SURFACE; }
    for (const EGLint *a=attrs;a && *a!=EGL_NONE;a+=2)
        if ((a[0]!=EGL_WIDTH && a[0]!=EGL_HEIGHT) || a[1]!=1) { bad(EGL_BAD_MATCH); return EGL_NO_SURFACE; }
    auto *s=new Surface; surfaces.insert(s); return s;
}
EGLBoolean eglDestroySurface(EGLDisplay d,EGLSurface handle) {
    std::lock_guard<std::recursive_mutex> lock(mutex);
    auto *s=static_cast<Surface *>(handle);
    if (!valid(d)) return EGL_FALSE;
    if (!surfaces.count(s)) return bad(EGL_BAD_SURFACE);
    if (s->owner) {
        if (s->owner!=current) return bad(EGL_BAD_ACCESS);
        if (!detach(current)) return bad(EGL_CONTEXT_LOST);
        current=nullptr;
    }
    if (s->window) {
        s->window->common.decRef(&s->window->common);
    }
    surfaces.erase(s); delete s; return EGL_TRUE;
}
EGLBoolean eglMakeCurrent(EGLDisplay d,EGLSurface draw,EGLSurface read,EGLContext handle) {
    std::lock_guard<std::recursive_mutex> lock(mutex);
    if (!valid(d)) return EGL_FALSE;
    auto *c=static_cast<Context *>(handle);
    auto *s=static_cast<Surface *>(draw);
    if (draw!=read || (c ? !contexts.count(c) || !surfaces.count(s) : draw!=EGL_NO_SURFACE)) return bad(EGL_BAD_MATCH);
    // EGL atomically releases this thread's old context/surface when binding
    // another context. A surface owned by our current context is transferable;
    // only a different thread's ownership must reject the new binding.
    if ((c && c->owned && !pthread_equal(c->owner,pthread_self())) ||
            (s && s->owner && s->owner!=c && s->owner!=current)) return bad(EGL_BAD_ACCESS);
    if (current==c && (!c || c->surface==s)) return EGL_TRUE;
    if (current && !detach(current)) return bad(EGL_CONTEXT_LOST);
    current=nullptr;
    if (c) {
        if (!acquire(c,s)) return bad(EGL_BAD_ALLOC);
        c->owned=true; c->owner=pthread_self(); c->surface=s; s->owner=c;
        c->encoder->setClientStateMakeCurrent(&c->state,2,0,2,0);
        current=c;
        if (c->first_current) {
            c->encoder->glViewport(c->encoder.get(),0,0,s->width,s->height);
            c->encoder->glScissor(c->encoder.get(),0,0,s->width,s->height);
            c->first_current=false;
        }
    }
    return EGL_TRUE;
}
EGLBoolean eglSwapBuffers(EGLDisplay d,EGLSurface handle) {
    std::lock_guard<std::recursive_mutex> lock(mutex);
    auto *s=static_cast<Surface *>(handle);
    if (!valid(d)) return EGL_FALSE;
    if (!surfaces.count(s) || !current || current->surface!=s) return bad(EGL_BAD_SURFACE);
    if (!s->window) return control(current,APP_GPU_FINISH) ? EGL_TRUE : bad(EGL_CONTEXT_LOST);
    if (!s->buffer) return bad(EGL_CONTEXT_LOST);
    // The negotiated host operation finishes and releases the target before
    // acknowledging. Keep the split protocol for older host libraries.
    bool posted=current->post_supported ? control(current,APP_GPU_POST) :
        control(current,APP_GPU_FINISH) && control(current,APP_GPU_UNBIND);
    if (!posted) return bad(EGL_CONTEXT_LOST);
    ANativeWindowBuffer *b=s->buffer; s->buffer=nullptr;
    if (s->window->queueBuffer(s->window,b,-1)) return bad(EGL_BAD_NATIVE_WINDOW);
    return acquire(current,s) ? EGL_TRUE : bad(EGL_BAD_ALLOC);
}
EGLBoolean eglSwapInterval(EGLDisplay d,EGLint interval) {
    if (!valid(d)) return EGL_FALSE;
    if (!current || !current->surface) return bad(EGL_BAD_CONTEXT);
    auto *w=current->surface->window;
    return !w || !w->setSwapInterval(w,interval) ? EGL_TRUE : bad(EGL_BAD_PARAMETER);
}
EGLBoolean eglQuerySurface(EGLDisplay d,EGLSurface handle,EGLint key,EGLint *v) {
    std::lock_guard<std::recursive_mutex> lock(mutex);
    auto *s=static_cast<Surface *>(handle);
    if (!valid(d)) return EGL_FALSE;
    if (!surfaces.count(s) || !v) return bad(EGL_BAD_SURFACE);
    switch (key) {
        case EGL_WIDTH: *v=s->width; break;
        case EGL_HEIGHT: *v=s->height; break;
        case EGL_CONFIG_ID: *v=1; break;
        case EGL_RENDER_BUFFER: *v=EGL_BACK_BUFFER; break;
        case EGL_SWAP_BEHAVIOR: *v=EGL_BUFFER_DESTROYED; break;
        default: return bad(EGL_BAD_ATTRIBUTE);
    }
    return EGL_TRUE;
}
EGLBoolean eglSurfaceAttrib(EGLDisplay d,EGLSurface handle,EGLint key,EGLint value) {
    std::lock_guard<std::recursive_mutex> lock(mutex);
    if (!valid(d)) return EGL_FALSE;
    if (!surfaces.count(static_cast<Surface *>(handle))) return bad(EGL_BAD_SURFACE);
    if (key==EGL_SWAP_BEHAVIOR && value==EGL_BUFFER_DESTROYED) return EGL_TRUE;
    return bad(EGL_BAD_MATCH);
}
EGLBoolean eglQueryContext(EGLDisplay d,EGLContext handle,EGLint key,EGLint *v) {
    std::lock_guard<std::recursive_mutex> lock(mutex);
    if (!valid(d)) return EGL_FALSE;
    if (!contexts.count(static_cast<Context *>(handle)) || !v) return bad(EGL_BAD_CONTEXT);
    switch (key) {
        case EGL_CONTEXT_CLIENT_VERSION: *v=2; break;
        case EGL_CONTEXT_CLIENT_TYPE: *v=EGL_OPENGL_ES_API; break;
        case EGL_CONFIG_ID: *v=1; break;
        default: return bad(EGL_BAD_ATTRIBUTE);
    }
    return EGL_TRUE;
}
EGLContext eglGetCurrentContext() { return current; }
EGLDisplay eglGetCurrentDisplay() { return current ? &display_handle : EGL_NO_DISPLAY; }
EGLSurface eglGetCurrentSurface(EGLint which) {
    if (which!=EGL_DRAW && which!=EGL_READ) { bad(EGL_BAD_PARAMETER); return EGL_NO_SURFACE; }
    return current ? current->surface : EGL_NO_SURFACE;
}
EGLBoolean eglReleaseThread() {
    std::lock_guard<std::recursive_mutex> lock(mutex);
    bool ok=!current || detach(current);
    current=nullptr; return ok ? EGL_TRUE : bad(EGL_CONTEXT_LOST);
}
EGLBoolean eglBindAPI(EGLenum api) { return api==EGL_OPENGL_ES_API ? EGL_TRUE : bad(EGL_BAD_PARAMETER); }
EGLenum eglQueryAPI() { return EGL_OPENGL_ES_API; }
EGLBoolean eglWaitClient() { return !current || control(current,APP_GPU_FINISH) ? EGL_TRUE : bad(EGL_CONTEXT_LOST); }
EGLBoolean eglWaitGL() { return eglWaitClient(); }
EGLBoolean eglWaitNative(EGLint engine) { return engine==EGL_CORE_NATIVE_ENGINE ? EGL_TRUE : bad(EGL_BAD_PARAMETER); }
EGLImageKHR eglCreateImageKHR(EGLDisplay d,EGLContext context,EGLenum target,EGLClientBuffer buffer,const EGLint *attrs) {
    std::lock_guard<std::recursive_mutex> lock(mutex);
    if (!valid(d)) return EGL_NO_IMAGE_KHR;
    EGLint level=0; EGLBoolean preserved=EGL_FALSE;
    for (const EGLint *a=attrs;a && *a!=EGL_NONE;a+=2) {
        if (a[0]==EGL_IMAGE_PRESERVED_KHR && (a[1]==EGL_TRUE || a[1]==EGL_FALSE)) preserved=a[1];
        else if (a[0]==EGL_GL_TEXTURE_LEVEL_KHR) {
            if (target!=EGL_GL_TEXTURE_2D_KHR) { bad(EGL_BAD_MATCH); return EGL_NO_IMAGE_KHR; }
            level=a[1];
        } else {
            bad(EGL_BAD_PARAMETER); return EGL_NO_IMAGE_KHR;
        }
    }
    if (target==EGL_GL_TEXTURE_2D_KHR && texture_image_capable) {
        auto *source=static_cast<Context *>(context);
        if (!contexts.count(source)) { bad(EGL_BAD_CONTEXT); return EGL_NO_IMAGE_KHR; }
        uintptr_t name=reinterpret_cast<uintptr_t>(buffer);
        if (!name || name>UINT32_MAX) { bad(EGL_BAD_PARAMETER); return EGL_NO_IMAGE_KHR; }
        // Never touch another thread's encoder/stream. An unbound context
        // was drained by detach(); other-thread GL access requires the
        // application's normal inter-context synchronization.
        if (source==current && !barrier(source)) { bad(EGL_CONTEXT_LOST); return EGL_NO_IMAGE_KHR; }
        if (image_control<0) image_control=connect_control();
        RenderMessage m{}; m.op=APP_GPU_TEXTURE_IMAGE_CREATE;
        m.a[0]=source->id; m.a[1]=name; m.a[2]=level; m.a[3]=preserved;
        if (image_control<0 || !rpc(image_control,m)) { bad(EGL_BAD_ALLOC); return EGL_NO_IMAGE_KHR; }
        if (m.a[1]!=EGL_SUCCESS || !m.a[2]) { bad(m.a[1]); return EGL_NO_IMAGE_KHR; }
        auto image=std::make_unique<Image>();
        image->ticket=m.a[2];
        image->handle.info.width=source->state.queryTexWidth(level,name);
        image->handle.info.height=source->state.queryTexHeight(level,name);
        // gfxstream does not populate per-level dimensions for GenerateMipmap.
        // A successful native nonzero-level export requires a complete mip
        // chain, whose dimensions follow the base level.
        if (level>0 && level<32) {
            if (!image->handle.info.width) image->handle.info.width=
                std::max(1,source->state.queryTexWidth(0,name)>>level);
            if (!image->handle.info.height) image->handle.info.height=
                std::max(1,source->state.queryTexHeight(0,name)>>level);
        }
        ++texture_image_count;
        Image *result=image.release(); images.insert(result); return result;
    }
    if (!image_capable || context!=EGL_NO_CONTEXT || target!=EGL_NATIVE_BUFFER_ANDROID || !buffer) {
        bad(EGL_BAD_PARAMETER); return EGL_NO_IMAGE_KHR;
    }
    auto *native=reinterpret_cast<ANativeWindowBuffer *>(buffer);
    ClientHandle h{}; struct stat st;
    if (native->common.magic!=ANDROID_NATIVE_BUFFER_MAGIC || !unpack_graphic_handle(native->handle,&h) ||
        !((bitmap_slot(h.info.slot) && bitmap_size(h.info.width,h.info.height)) ||
          (window_slot(h.info.slot) && panel_size(h.info.width,h.info.height))) || !window_format(h.info.format) ||
        native->width!=static_cast<int>(h.info.width) || native->height!=static_cast<int>(h.info.height) ||
        native->stride!=static_cast<int>(h.info.stride) || native->format!=static_cast<int>(h.info.format) ||
        h.info.stride<h.info.width || h.info.stride>16384 || fstat(h.fd,&st) ||
        st.st_size<static_cast<off_t>(h.info.stride)*h.info.height*4) {
        bad(EGL_BAD_PARAMETER); return EGL_NO_IMAGE_KHR;
    }
    auto image=std::make_unique<Image>(); image->handle=h;
    image->handle.fd=fcntl(h.fd,F_DUPFD_CLOEXEC,0);
    image->lease=fcntl(native->handle->data[1],F_DUPFD_CLOEXEC,0);
    if (image->handle.fd<0 || image->lease<0) { bad(EGL_BAD_ALLOC); return EGL_NO_IMAGE_KHR; }
    Image *result=image.release(); images.insert(result); return result;
}
EGLBoolean eglDestroyImageKHR(EGLDisplay d,EGLImageKHR opaque) {
    std::lock_guard<std::recursive_mutex> lock(mutex);
    if (!valid(d)) return EGL_FALSE;
    auto *image=static_cast<Image *>(opaque);
    if (!images.count(image)) return bad(EGL_BAD_PARAMETER);
    if (image->ticket) {
        RenderMessage m{}; m.op=APP_GPU_TEXTURE_IMAGE_DESTROY; m.a[0]=image->ticket;
        if (!rpc(image_control,m)) return bad(EGL_BAD_ACCESS);
        if (m.a[1]!=EGL_SUCCESS) return bad(m.a[1]);
        if (!--texture_image_count) { close(image_control); image_control=-1; }
    }
    images.erase(image);
    delete image; return EGL_TRUE;
}
EGLSyncKHR eglCreateSyncKHR(EGLDisplay d,EGLenum type,const EGLint *attrs) {
    std::lock_guard<std::recursive_mutex> lock(mutex);
    if (!valid(d)) return EGL_NO_SYNC_KHR;
    if (type!=EGL_SYNC_FENCE_KHR || (attrs && *attrs!=EGL_NONE)) {
        bad(EGL_BAD_ATTRIBUTE); return EGL_NO_SYNC_KHR;
    }
    if (!current) { bad(EGL_BAD_MATCH); return EGL_NO_SYNC_KHR; }
    // Synchronous implementation: the real host glFinish roundtrip completes
    // every prior command before publishing a signaled fence object.
    if (!barrier(current)) { bad(EGL_CONTEXT_LOST); return EGL_NO_SYNC_KHR; }
    auto *sync=new char; syncs.insert(sync); return sync;
}
EGLBoolean eglDestroySyncKHR(EGLDisplay d,EGLSyncKHR opaque) {
    std::lock_guard<std::recursive_mutex> lock(mutex);
    if (!valid(d)) return EGL_FALSE;
    auto *sync=static_cast<char *>(opaque);
    if (!syncs.erase(sync)) return bad(EGL_BAD_PARAMETER);
    delete sync; return EGL_TRUE;
}
EGLint eglClientWaitSyncKHR(EGLDisplay d,EGLSyncKHR sync,EGLint flags,EGLTimeKHR timeout) {
    std::lock_guard<std::recursive_mutex> lock(mutex);
    (void)timeout;
    if (!valid(d)) return EGL_FALSE;
    if (!syncs.count(static_cast<char *>(sync)) || (flags&~EGL_SYNC_FLUSH_COMMANDS_BIT_KHR))
        return bad(EGL_BAD_PARAMETER);
    return EGL_CONDITION_SATISFIED_KHR;
}
EGLBoolean eglGetSyncAttribKHR(EGLDisplay d,EGLSyncKHR sync,EGLint attribute,EGLint *value) {
    std::lock_guard<std::recursive_mutex> lock(mutex);
    if (!valid(d)) return EGL_FALSE;
    if (!value || !syncs.count(static_cast<char *>(sync))) return bad(EGL_BAD_PARAMETER);
    switch (attribute) {
        case EGL_SYNC_TYPE_KHR: *value=EGL_SYNC_FENCE_KHR; break;
        case EGL_SYNC_STATUS_KHR: *value=EGL_SIGNALED_KHR; break;
        case EGL_SYNC_CONDITION_KHR: *value=EGL_SYNC_PRIOR_COMMANDS_COMPLETE_KHR; break;
        default: return bad(EGL_BAD_ATTRIBUTE);
    }
    return EGL_TRUE;
}
__eglMustCastToProperFunctionPointerType eglGetProcAddress(const char *name) {
    static void *self=nullptr;
    if (!self) {
        Dl_info info{};
        if (dladdr(reinterpret_cast<void *>(&eglGetProcAddress),&info)) self=dlopen(info.dli_fname,RTLD_NOW|RTLD_LOCAL);
    }
    if (!self || !name || !strcmp(name,"eglGetProcAddress")) return nullptr;
    return reinterpret_cast<__eglMustCastToProperFunctionPointerType>(dlsym(self,name));
}
}
