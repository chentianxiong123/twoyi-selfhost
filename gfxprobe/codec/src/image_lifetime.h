// Keep allocator leases alive for native GL image siblings, including objects
// deleted from a share group but still attached to another framebuffer.
// Ordinary TexImage/RenderbufferStorage redefinition conservatively keeps the
// last import pinned until another import, object deletion or group teardown.
#pragma once
#include <GLES2/gl2.h>
#include <map>
#include <memory>
#include <mutex>

namespace containercodec {
struct ImageShareGroup {
    struct Object { std::shared_ptr<void> backing; };
    std::mutex mutex;
    std::map<GLuint, std::shared_ptr<Object>> textures, renderbuffers;
    // Snapshot the backing, not the mutable name/object record. A later
    // reimport or numeric name reuse must not replace an existing image's pin.
    std::shared_ptr<void> retain(GLenum kind, GLuint name) {
        std::lock_guard<std::mutex> lock(mutex);
        auto &objects=kind==GL_TEXTURE ? textures : renderbuffers;
        auto found=objects.find(name);
        return found==objects.end() ? nullptr : found->second->backing;
    }
};
class ImageLifetimes {
public:
    explicit ImageLifetimes(std::shared_ptr<ImageShareGroup> share) : share_(std::move(share)) {}
    void import(GLenum kind, GLuint name, std::shared_ptr<void> backing) {
        std::lock_guard<std::mutex> lock(share_->mutex);
        object(kind,name)->backing=std::move(backing);
    }
    void attach(GLuint fbo, GLenum attachment, GLenum kind, GLuint name) {
        if (!fbo) return;
        std::lock_guard<std::mutex> lock(share_->mutex);
        if (name) framebuffers_[fbo][attachment]=object(kind,name);
        else if (auto it=framebuffers_.find(fbo); it!=framebuffers_.end()) {
            it->second.erase(attachment);
            if (it->second.empty()) framebuffers_.erase(it);
        }
    }
    void erase(GLenum kind, GLsizei n, const GLuint *names, GLuint bound_fbo) {
        std::lock_guard<std::mutex> lock(share_->mutex);
        auto &objects=kind==GL_TEXTURE ? share_->textures : share_->renderbuffers;
        for (GLsizei i=0;i<n;++i) {
            auto found=objects.find(names[i]);
            if (found==objects.end()) continue;
            // ES2 deletion detaches from the currently bound FBO only. Other
            // FBOs keep the old object even if this numeric name is reused.
            auto fbo=framebuffers_.find(bound_fbo);
            if (fbo!=framebuffers_.end()) {
                for (auto a=fbo->second.begin(); a!=fbo->second.end();) {
                    if (a->second==found->second) a=fbo->second.erase(a); else ++a;
                }
                if (fbo->second.empty()) framebuffers_.erase(fbo);
            }
            objects.erase(found);
        }
    }
    void eraseFramebuffers(GLsizei n, const GLuint *names) {
        std::lock_guard<std::mutex> lock(share_->mutex);
        for (GLsizei i=0;i<n;++i) framebuffers_.erase(names[i]);
    }
private:
    std::shared_ptr<ImageShareGroup::Object> object(GLenum kind, GLuint name) {
        auto &entry=(kind==GL_TEXTURE ? share_->textures : share_->renderbuffers)[name];
        if (!entry) entry=std::make_shared<ImageShareGroup::Object>();
        return entry;
    }
    std::shared_ptr<ImageShareGroup> share_;
    std::map<GLuint, std::map<GLenum, std::shared_ptr<ImageShareGroup::Object>>> framebuffers_;
};
} // namespace containercodec
