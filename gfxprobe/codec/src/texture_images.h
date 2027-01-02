// Opaque, process-scoped EGLImage tickets. The broker connection owns tickets;
// imported native siblings retain their own reference after broker/source exit.
#pragma once
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <cstdint>
#include <cstring>
#include <limits>
#include <map>
#include <memory>
#include <mutex>

namespace containercodec {
inline bool hasExtension(const char *list, const char *name) {
    size_t n=std::strlen(name);
    for (const char *p=list; p && (p=std::strstr(p,name)); p+=n)
        if ((p==list || p[-1]==' ') && (!p[n] || p[n]==' ')) return true;
    return false;
}
struct ImagePeer {
    int pid; uint64_t start;
    bool operator==(const ImagePeer &other) const { return pid==other.pid && start==other.start; }
};
struct TextureImage {
    EGLDisplay display;
    EGLImageKHR image;
    PFNEGLDESTROYIMAGEKHRPROC destroy;
    std::shared_ptr<void> backing;
    ~TextureImage() { destroy(display,image); }
};
class TextureImages {
public:
    static bool supported(EGLDisplay display) {
        const char *ext=eglQueryString(display,EGL_EXTENSIONS);
        return hasExtension(ext,"EGL_KHR_image_base") &&
            hasExtension(ext,"EGL_KHR_gl_texture_2D_image") &&
            eglGetProcAddress("eglCreateImageKHR") && eglGetProcAddress("eglDestroyImageKHR") &&
            eglGetProcAddress("glEGLImageTargetTexture2DOES") &&
            eglGetProcAddress("glEGLImageTargetRenderbufferStorageOES");
    }
    uint32_t create(ImagePeer peer, const void *owner, EGLDisplay display, EGLContext context,
                    uint32_t texture, EGLint level, EGLBoolean preserved,
                    std::shared_ptr<void> backing, EGLint &error) {
        std::lock_guard<std::mutex> lock(mutex_);
        error=EGL_BAD_ALLOC;
        if (entries_.size()>=1024 || next_==std::numeric_limits<uint32_t>::max()) return 0;
        if (!supported(display)) { error=EGL_BAD_MATCH; return 0; }
        EGLint type=0;
        if (!context || !eglQueryContext(display,context,EGL_CONTEXT_CLIENT_TYPE,&type)) {
            eglGetError(); error=EGL_BAD_CONTEXT; return 0;
        }
        if (!texture || level<0 || (preserved!=EGL_TRUE && preserved!=EGL_FALSE)) {
            error=EGL_BAD_PARAMETER; return 0;
        }
        auto create=reinterpret_cast<PFNEGLCREATEIMAGEKHRPROC>(eglGetProcAddress("eglCreateImageKHR"));
        auto destroy=reinterpret_cast<PFNEGLDESTROYIMAGEKHRPROC>(eglGetProcAddress("eglDestroyImageKHR"));
        const EGLint attrs[]={EGL_GL_TEXTURE_LEVEL_KHR,level,EGL_IMAGE_PRESERVED_KHR,static_cast<EGLint>(preserved),EGL_NONE};
        EGLImageKHR image=create(display,context,EGL_GL_TEXTURE_2D_KHR,
            reinterpret_cast<EGLClientBuffer>(static_cast<uintptr_t>(texture)),attrs);
        if (!image) { error=eglGetError(); return 0; }
        auto value=std::shared_ptr<TextureImage>(new TextureImage{display,image,destroy,std::move(backing)});
        uint32_t ticket=++next_;
        entries_.emplace(ticket,Entry{peer,owner,std::move(value)});
        error=EGL_SUCCESS;
        return ticket;
    }
    std::shared_ptr<TextureImage> get(ImagePeer peer, uint32_t ticket) {
        std::lock_guard<std::mutex> lock(mutex_);
        auto found=entries_.find(ticket);
        return found!=entries_.end() && found->second.peer==peer ? found->second.value : nullptr;
    }
    bool erase(ImagePeer peer, const void *owner, uint32_t ticket) {
        std::shared_ptr<TextureImage> released;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            auto found=entries_.find(ticket);
            if (found==entries_.end() || !(found->second.peer==peer) || found->second.owner!=owner) return false;
            released=std::move(found->second.value); entries_.erase(found);
        }
        return true;
    }
    void clearOwner(const void *owner) {
        // Run native destruction outside the registry lock.
        std::map<uint32_t,Entry> released;
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto it=entries_.begin();it!=entries_.end();) {
            if (it->second.owner==owner) { auto old=it++; released.insert(entries_.extract(old)); }
            else ++it;
        }
    }
private:
    struct Entry { ImagePeer peer; const void *owner; std::shared_ptr<TextureImage> value; };
    std::mutex mutex_;
    uint32_t next_=0;
    std::map<uint32_t,Entry> entries_;
};
} // namespace containercodec
