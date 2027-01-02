// One app-local Android 13 SurfaceFlinger slice. No host service registration.
#define _GNU_SOURCE
#include "endpoint.h"
#include "properties.h"
#include "window_step.h"
#include "ime_packet.h"
#include "identities.h"
#include "app_render.h"
#include "host_dns.h"
#include "inherited_art.h"
#include "../../jni/render_executor.h"
#include "frame_protocol.h"
#include <android/log.h>
#include <android/native_window_jni.h>
#include <GLES2/gl2.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define LOG(...) __android_log_print(ANDROID_LOG_INFO,"ACLocal",__VA_ARGS__)
#define REQUIRE(x) do { if (!(x)) { LOG("failed line=%d %s errno=%d", __LINE__, #x, errno); goto done; } } while (0)
int shim_run_root_on_stack(const char *, const char *, int, char **, char **, void *, size_t);
// Captured on the UI thread before starting the launcher worker. Only the
// post-fork ART child writes to its private copy; the UI stack is then idle.
static void *main_top;
static size_t main_room;
JNIEXPORT jboolean JNICALL Java_io_androidcontainer_localsf_GuestSession_rememberMainStack(
        JNIEnv *env, jclass cls) {
    (void)env; (void)cls;
    pthread_attr_t attr;
    if (gettid() != getpid() || pthread_getattr_np(pthread_self(), &attr)) return false;
    void *base;
    size_t size;
    int error = pthread_attr_getstack(&attr, &base, &size);
    pthread_attr_destroy(&attr);
    uintptr_t top = (uintptr_t)__builtin_frame_address(0) & ~(uintptr_t)15;
    if (error || top <= (uintptr_t)base || top - (uintptr_t)base > size) return false;
    main_top = (void *)top;
    main_room = top - (uintptr_t)base;
    return true;
}
int export_linear_buffer(AHardwareBuffer *, BufferInfo *);

enum { SM, HSM, ALLOC, HWC, CONFIGSTORE, SCENE, SF, OBSERVER, ZYGOTE, CHILDREN };
enum { JOURNAL_FRAMES = 1024 };
static const char *const exe[] = {"system/bin/servicemanager", "system/bin/hwservicemanager",
    "vendor/bin/hw/android.hardware.graphics.allocator@2.0-service",
    "vendor/bin/hw/android.hardware.graphics.composer@2.1-service",
    "vendor/bin/hw/android.hardware.configstore@1.1-service", "data/sf-scene", "system/bin/surfaceflinger", "system/bin/servicemanager", "data/container-zygote"};
static const char *const channel[CHILDREN] = {[SM]="AC_REGISTRY_FD", [HSM]="AC_HWREGISTRY_FD", [ALLOC]="AC_ALLOCATOR_FD", [HWC]="AC_COMPOSER_FD", [SCENE]="AC_STEP_FD", [SF]="AC_RENDER_FD", [OBSERVER]=NULL};

typedef struct {
    pid_t child[CHILDREN];
    int pair[CHILDREN][2], prop, dir, logdw, log, journal, identity, zygote, app_gpu;
    AppRenderGroup *app_render;
    HostDns *dns;
    GuestIdentities *identities;
    const char *root;
    char boot[4096], server[4096], standalone[4096], classpath[4096];
    bool system, native_dns, native_binder;
    int system_seconds;
    void *properties;
    JNIEnv *env;
    jobject activity;
    jmethodID poll_touch, poll_window, frame_presented, ime_state;
    unsigned display_generation;
    bool pressed, sketch, live, apk, stopped, touched, displayed, input_ready;
    unsigned sampled, input_seq, panel_imports, frame_slots, full_panels;
    unsigned offscreen_slot, offscreen_texture;
    int leases[WINDOW_COUNT];
    unsigned retired, spills, peak_windows;
    int px, py;
    RegisteredBuffer pool[POOL_SIZE], inputs[WINDOW_COUNT];
    AHardwareBuffer *windows[WINDOW_COUNT];
    bool gpu_windows[WINDOW_COUNT];
    size_t window_bytes;
    struct {
        AHardwareBuffer *buffer;
        RegisteredBuffer registered;
        int lease;
        size_t bytes;
    } bitmaps[BITMAP_COUNT];
    size_t bitmap_bytes;
    unsigned targets, allocated, imports, used, last_imports;
} Run;

static bool spawn(Run *r, int role) {
    char log[512], fd[64];
    snprintf(log,sizeof(log),"%s/data/%d.log",r->root,role);
    if (channel[role] && r->pair[role][1] >= 0) snprintf(fd,sizeof(fd),"%s=%d",channel[role],r->pair[role][1]);
    char frames[16];
    snprintf(frames,sizeof(frames),"%d",r->live ? 0 : FRAME_COUNT);
    char *args[] = {role == OBSERVER ? "--observe" : frames, NULL};
    bool java = (role == SCENE && r->sketch) || role == ZYGOTE;
    const char *program = java && role != ZYGOTE ? "system/bin/app_process64" : exe[role];
    if (role == HSM && r->system) program = "system/bin/container-hwregistry";
    char *java_args[] = {"-Xusejit:false", "-Xuseprofiledjit:false", "-Xnoimage-dex2oat", "-Xms8m", "-Xmx96m",
                         "/system/bin", r->apk ? "io.androidcontainer.runtime.Launcher" : "io.androidcontainer.sketch.Sketch", frames, NULL};
    if (java && r->system) {
        // Allow existing compiled code and ART's normal interpreter while
        // retaining the JIT-disable option above.
        java_args[4] = "-Xmx256m";
        java_args[6] = "io.androidcontainer.server.Bootstrap";
        java_args[7] = NULL;
    }
    char identity[64], zygote[64];
    snprintf(identity, sizeof(identity), "AC_IDENTITY_FD=%d", r->identity);
    snprintf(zygote, sizeof(zygote), "ANDROID_SOCKET_zygote=%d", r->zygote);
    char *env[] = {"ANDROID_ROOT=/system", "ANDROID_DATA=/data", "ANDROID_RUNTIME_ROOT=/apex/com.android.runtime",
                   "ANDROID_I18N_ROOT=/apex/com.android.i18n", "ANDROID_ART_ROOT=/apex/com.android.art",
                   "ANDROID_TZDATA_ROOT=/apex/com.android.tzdata", "ANDROID_SYSTEM_EXT_ROOT=/system_ext",
                   "TMPDIR=/data", "AC_RENDER_DIRECT=1", "AC_WINDOW=1", channel[role] && r->pair[role][1] >= 0 ? fd : NULL,
                   role == ZYGOTE ? "CLASSPATH=/data/bootstrap.jar" :
                   java && r->system ? r->classpath : java && r->apk ? "CLASSPATH=/data/runner.apk" : java ? "CLASSPATH=/data/sketch.apk" : NULL,
                   r->boot, r->system ? r->server : NULL, r->standalone,
                   "ANDROID_CONSCRYPT_ROOT=/apex/com.android.conscrypt", "ART_APEX_DATA=/data/misc/apexdata/com.android.art",
                   "ANDROID_STORAGE=/storage", "EXTERNAL_STORAGE=/sdcard", "TZ=UTC",
                   r->system && (java || role == SM) ? identity : NULL, role == ZYGOTE ? zygote : NULL,
                   r->system && !r->system_seconds && role == SCENE ? "AC_SYSTEM_UI=1" : NULL,
                   r->native_dns ? "AC_DNS_NATIVE=1" : NULL,
                   r->native_binder ? "AC_BINDER_NATIVE=1" : NULL, NULL};
    // Each role needs a different subset. A missing channel is not the end of envp.
    size_t used = 0;
    for (size_t i = 0; i < sizeof(env)/sizeof(*env); ++i) if (env[i] && env[i][0]) env[used++] = env[i];
    env[used] = NULL;
    pid_t parent = getpid(), pid = fork();
    if (!pid) {
        if (prctl(PR_SET_PDEATHSIG, SIGKILL) || getppid() != parent) _exit(120);
        if (r->system && (role == SCENE || role == ZYGOTE) && setpgid(0, 0)) _exit(120);
        for (int i = 0; i < CHILDREN; ++i) {
            if (r->pair[i][0] >= 0) close(r->pair[i][0]);
            if (i != role && r->pair[i][1] >= 0) close(r->pair[i][1]);
        }
        close(r->dir); close(r->prop); close(r->logdw); close(r->log); close(r->journal);
        if (r->identities) munmap(r->identities, sizeof(*r->identities));
        if (r->identity >= 0 && !(r->system && (java || role == SM))) close(r->identity);
        if (r->zygote >= 0 && role != ZYGOTE) close(r->zygote);
        if (r->app_gpu >= 0) close(r->app_gpu);
        host_dns_after_fork(r->dns);
        int out = open(log,O_WRONLY|O_TRUNC|O_CREAT|O_CLOEXEC,0600);
        if (out < 0 || dup2(out, 2) < 0 || dup2(out, 1) < 0) _exit(121);
        close(out);
        // This child never returns to the host VM. Its inherited Java heaps,
        // boot images and JIT reservations block the new ART's low mappings.
        if (java && r->system && release_inherited_art(parent)) _exit(123);
        shim_run_root_on_stack(r->root, program,
                role == ZYGOTE ? 0 : java ? (r->system ? 7 : 8) : (role == SCENE || role == OBSERVER),
                java ? java_args : args, env, java ? main_top : NULL, java ? main_room : 0);
        _exit(122);
    }
    if (pid < 0) return false;
    r->child[role] = pid;
    if (r->system && (role == SCENE || role == ZYGOTE) &&
            guest_identity_add(r->identities, pid, role == SCENE ? 1000 : 0, 1000) < 0) return false;
    dprintf(r->journal,"role=%d pid=%d %s\n",role,pid,program);
    LOG("role=%d pid=%d %s",role,pid,program);
    if (r->pair[role][1] >= 0) { close(r->pair[role][1]); r->pair[role][1] = -1; }
    return true;
}

static bool alive(Run *r) {
    for (int i=0;i<CHILDREN;++i) if (r->child[i]>0) {
        int status;
        pid_t pid = TEMP_FAILURE_RETRY(waitpid(r->child[i], &status, WNOHANG));
        if (!pid) continue;
        r->child[i] = 0;
        if (r->journal >= 0) dprintf(r->journal,"exited role=%d status=%#x\n", i, pid < 0 ? -1 : status);
        LOG("exited role=%d status=%#x", i, pid < 0 ? -1 : status);
        return false;
    }
    return true;
}

static bool property(Run *r, unsigned *ready) {
    int sock = accept4(r->prop,NULL,NULL,SOCK_CLOEXEC);
    if (sock < 0) return false;
    struct timeval timeout = {.tv_sec=1};
    setsockopt(sock,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof(timeout));
    if (r->system) {
        if (!guest_property_request(r->properties,sock,ready)) LOG("incomplete property request");
        close(sock);
        return true;
    }
    struct { uint32_t op; char name[32], value[92]; } msg;
    ssize_t bytes = recv(sock,&msg,sizeof(msg),MSG_WAITALL);
    close(sock);
    if (bytes == sizeof(msg) && msg.op == 1 && !strncmp(msg.value,"true",sizeof(msg.value))) {
        if (!strncmp(msg.name,"servicemanager.ready",sizeof(msg.name))) *ready |= 1;
        if (!strncmp(msg.name,"hwservicemanager.ready",sizeof(msg.name))) *ready |= 2;
    }
    return true;
}

static int service_socket(const char *root, const char *name, int type) {
    struct sockaddr_un addr = {.sun_family=AF_UNIX};
    if (snprintf(addr.sun_path,sizeof(addr.sun_path),"%s/dev/socket/%s",root,name) >=
        (int)sizeof(addr.sun_path)) return -1;
    int fd = socket(AF_UNIX,type|SOCK_CLOEXEC,0);
    if (fd >= 0 && (bind(fd,(struct sockaddr *)&addr,sizeof(addr)) ||
                    (type != SOCK_DGRAM && listen(fd,16)))) { close(fd); return -1; }
    return fd;
}

// Android logger header: id, tid, seconds, nanoseconds; then priority, tag, text.
static void logs(Run *r) {
    char buf[4097];
    for (int i=0; i<64; ++i) {
        ssize_t n = recv(r->logdw,buf,sizeof(buf)-1,MSG_DONTWAIT);
        if (n < 0) break;
        if (n < 14 || buf[0] == 2 || buf[0] == 5 || buf[0] == 6) continue;
        buf[n] = 0;
        char *tag = buf+12, *text = tag+strlen(tag)+1;
        if (text < buf+n) dprintf(r->log,"%d %s: %s\n",buf[11],tag,text);
    }
}

static bool managers(Run *r) {
    if (!spawn(r,SM) || !spawn(r,HSM)) return false;
    unsigned ready = 0;
    for (int i=0; i<80 && ready!=3; ++i) {
        logs(r);
        struct pollfd p = {.fd=r->prop,.events=POLLIN};
        if (!alive(r) || poll(&p,1,100)<0 || (p.revents && !property(r,&ready))) return false;
    }
    LOG("manager ready mask=%u",ready);
    if (r->system) return ready == 3;
    // Only new processes use the ready snapshot. Existing mappings stay valid.
    return ready == 3 && !renameat(r->dir,"data/ready",r->dir,"dev/__properties__");
}

static void drop_window(Run *r, unsigned i) {
    app_codec_forget(app_render_codecs(r->app_render),WINDOW_FIRST+i);
    if (r->leases[i] >= 0) close(r->leases[i]);
    r->leases[i] = -1;
    if (r->windows[i]) {
        r->window_bytes-=(size_t)r->inputs[i].info.stride*r->inputs[i].info.height*4;
        AHardwareBuffer_release(r->windows[i]);
    }
    r->windows[i] = NULL;
    r->gpu_windows[i] = false;
}

// Never reuse a slot on allocator free alone. HIDL, BLAST and EGL may
// independently retain the writer. Also pin sampled inputs through POST.
_Static_assert(WINDOW_COUNT <= 32 && WINDOW_FIRST + WINDOW_COUNT <= BITMAP_FIRST,
               "window indices must fit the frame bitset and not overlap bitmaps");
static bool retire_windows(Run *r) {
    for (unsigned i=0;i<WINDOW_COUNT;++i) {
        if (r->leases[i]<0 || (r->frame_slots & (1u<<i)) ||
                (r->offscreen_texture && r->offscreen_slot == i)) continue;
        struct pollfd lease = {.fd=r->leases[i]};
        if (TEMP_FAILURE_RETRY(poll(&lease,1,0)) < 0 || (lease.revents & (POLLERR|POLLNVAL))) return false;
        if (!(lease.revents & POLLHUP)) continue;
        drop_window(r,i);
        ++r->retired;
    }
    return true;
}

static bool loan_bitmap(Run *r, int channel, const Packet *request) {
    if (!bitmap_size(request->info.width,request->info.height) ||
            !window_format(request->info.format) || request->action) return false;
    unsigned free_slot=BITMAP_COUNT;
    for (unsigned i=0;i<BITMAP_COUNT;++i) {
        if (r->bitmaps[i].buffer) {
            struct pollfd p={.fd=r->bitmaps[i].lease};
            if (TEMP_FAILURE_RETRY(poll(&p,1,0))<0 || (p.revents&(POLLERR|POLLNVAL))) return false;
            if (p.revents&POLLHUP) {
                app_codec_forget(app_render_codecs(r->app_render),BITMAP_FIRST+i);
                AHardwareBuffer_release(r->bitmaps[i].buffer);
                close(r->bitmaps[i].lease);
                r->bitmap_bytes-=r->bitmaps[i].bytes;
                r->bitmaps[i].buffer=NULL;
            }
        }
        if (!r->bitmaps[i].buffer && free_slot==BITMAP_COUNT) free_slot=i;
    }
    Packet reply={.type=ALLOC_PANEL};
    // Bound retained AHB memory as well as the number of descriptors.
    const size_t budget=64u*1024u*1024u;
    size_t estimate=(size_t)request->info.width*request->info.height*4;
    if (free_slot==BITMAP_COUNT || estimate>budget-r->bitmap_bytes)
        return send_packet(channel,&reply,NULL,0);
    AHardwareBuffer_Desc desc={.width=request->info.width,.height=request->info.height,.layers=1,
        .format=request->info.format,
        .usage=AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN | AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE |
               AHARDWAREBUFFER_USAGE_GPU_FRAMEBUFFER};
    AHardwareBuffer *buffer=NULL;
    int lease[2]={-1,-1}, fd=-1;
    RegisteredBuffer registered={.info={BITMAP_FIRST+free_slot,desc.width,desc.height,0,desc.format}};
    bool ok=!AHardwareBuffer_allocate(&desc,&buffer);
    if (ok) fd=export_linear_buffer(buffer,&registered.info);
    size_t bytes=(size_t)registered.info.stride*desc.height*4;
    ok=ok && fd>=0 && bytes<=budget-r->bitmap_bytes && !fstat(fd,&registered.identity) &&
        !pipe2(lease,O_CLOEXEC) &&
        app_codec_publish(app_render_codecs(r->app_render),buffer,&registered,lease[1]);
    if (ok) {
        r->bitmaps[free_slot].buffer=buffer;
        r->bitmaps[free_slot].registered=registered;
        r->bitmaps[free_slot].lease=lease[0];
        r->bitmaps[free_slot].bytes=bytes;
        r->bitmap_bytes+=bytes;
        reply.type=BUFFER; reply.info=registered.info;
        int rights[]={fd,lease[1]};
        ok=send_packet(channel,&reply,rights,2);
        dprintf(r->journal,"bitmap loan slot=%u size=%ux%u bytes=%zu retained=%zu\n",
            registered.info.slot,desc.width,desc.height,bytes,r->bitmap_bytes);
    } else {
        if (buffer) AHardwareBuffer_release(buffer);
        if (lease[0]>=0) close(lease[0]);
        ok=send_packet(channel,&reply,NULL,0);
    }
    if (fd>=0) close(fd);
    if (lease[1]>=0) close(lease[1]);
    return ok;
}

static bool loan(Run *r) {
    int channel = r->pair[ALLOC][0], fds[MAX_FDS];
    Packet request, reply = {0};
    int count = receive_packet(channel,&request,fds);
    for (int i=0; i<count; ++i) close(fds[i]);
    if (count != 0) return false;
    if (request.type==ALLOC_BITMAP) return loan_bitmap(r,channel,&request);
    int fd;
    RegisteredBuffer *slot;
    int writer = -1;
    if (request.type == ALLOC_WINDOW) {
        if (request.action>1 || !window_format(request.info.format) ||
            !panel_size(request.info.width,request.info.height) || !retire_windows(r)) return false;
        unsigned i = 0;
        while (i<WINDOW_COUNT && r->windows[i]) ++i;
        const size_t budget=64u*1024u*1024u;
        size_t estimate=(size_t)request.info.width*request.info.height*4;
        if (i == WINDOW_COUNT || estimate>budget-r->window_bytes) {
            if (!r->apk && !r->system) return false;
            if (++r->spills <= 8) dprintf(r->journal,
                "window pool full size=%ux%u gpu=%u retained=%zu slots=%u limit=%u\n",
                request.info.width,request.info.height,request.action,r->window_bytes,
                r->allocated-r->retired,(unsigned)WINDOW_COUNT);
            reply.type = ALLOC_PANEL;
            return send_packet(channel,&reply,NULL,0);
        }
        int lease[2];
        if (pipe2(lease,O_CLOEXEC)) return false;
        r->leases[i] = lease[0];
        writer = lease[1];
        AHardwareBuffer_Desc desc = {.width=request.info.width,.height=request.info.height,.layers=1,
            .format=request.info.format == FORMAT_RGBX8888 ? AHARDWAREBUFFER_FORMAT_R8G8B8X8_UNORM :
                    AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM,
            .usage=AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN | AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE |
                   (request.action ? AHARDWAREBUFFER_USAGE_GPU_FRAMEBUFFER : 0) |
                   (r->sketch ? AHARDWAREBUFFER_USAGE_CPU_READ_RARELY : 0)};
        int error=AHardwareBuffer_allocate(&desc,&r->windows[i]);
        if (error) {
            dprintf(r->journal,"window allocation failed size=%ux%u usage=%llu error=%d\n",
                desc.width,desc.height,(unsigned long long)desc.usage,error);
            close(writer); return false;
        }
        slot = &r->inputs[i];
        r->gpu_windows[i] = request.action != 0;
        slot->info = (BufferInfo){WINDOW_FIRST+i,desc.width,desc.height,0,request.info.format};
        fd = export_linear_buffer(r->windows[i],&slot->info);
        if (fd<0) dprintf(r->journal,"window export failed size=%ux%u stride=%u\n",desc.width,desc.height,slot->info.stride);
        size_t bytes=(size_t)slot->info.stride*slot->info.height*4;
        if (fd<0 || bytes>budget-r->window_bytes) {
            if (fd>=0) close(fd);
            close(writer); close(r->leases[i]); r->leases[i]=-1;
            AHardwareBuffer_release(r->windows[i]); r->windows[i]=NULL;
            reply.type=ALLOC_PANEL;
            return send_packet(channel,&reply,NULL,0);
        }
        r->window_bytes+=bytes;
        ++r->allocated;
        if (r->allocated-r->retired>r->peak_windows) {
            r->peak_windows=r->allocated-r->retired;
            dprintf(r->journal,"window peak=%u size=%ux%u retained=%zu\n",
                    r->peak_windows,desc.width,desc.height,r->window_bytes);
        }
        reply.type = BUFFER;
    } else if (request.type == ALLOC_TARGET && r->targets < SLOT_COUNT) {
        unsigned i = r->targets++;
        slot = &r->pool[i];
        slot->info = (BufferInfo){i,WIDTH,HEIGHT,512,FORMAT_RGBA8888};
        fd = memfd_create("sf-target",MFD_CLOEXEC);
        if (fd >= 0 && ftruncate(fd,512*HEIGHT*4)) { close(fd); return false; }
        reply.type = SHARED_MEMORY;
    } else {
        dprintf(r->journal,"unexpected allocation type=%u targets=%u windows=%u\n",request.type,r->targets,r->allocated);
        LOG("unexpected allocation type=%u targets=%u windows=%u",request.type,r->targets,r->allocated);
        return false;
    }
    reply.info = slot->info;
    int rights[] = {fd,writer};
    bool ok = fd >= 0 && !fstat(fd,&slot->identity);
    if (ok && writer>=0 && r->app_render)
        ok=app_codec_publish(app_render_codecs(r->app_render),r->windows[slot->info.slot-WINDOW_FIRST],slot,writer);
    ok = ok && send_packet(channel,&reply,rights,writer >= 0 ? 2 : 1);
    if (writer >= 0) close(writer);
    if (fd >= 0) close(fd);
    LOG("loan slot=%u stride=%u inode=%llu",slot->info.slot,slot->info.stride,(unsigned long long)slot->identity.st_ino);
    return ok;
}

// SF samples variable-sized subwindows through the same external texture
// path as the primary AHB. A sealed extent keeps the source stable while mapped.
static bool sample_panel(int fd, unsigned w, unsigned h, unsigned format) {
    if (!panel_size(w,h) || !window_format(format)) return false;
    size_t bytes = w*h*4;
    struct stat st;
    int seals = fcntl(fd,F_GET_SEALS);
    int required = F_SEAL_GROW | F_SEAL_SHRINK;
    if (seals < 0 || (seals & required) != required || fstat(fd,&st) ||
        !S_ISREG(st.st_mode) || st.st_size != (off_t)bytes) return false;
    void *src = mmap(NULL,bytes,PROT_READ,MAP_SHARED,fd,0);
    if (src == MAP_FAILED) return false;
    bool ok = render_import_external(w,h,src,format == FORMAT_RGBX8888);
    munmap(src,bytes);
    return ok;
}

static bool command(Run *r, DirectDisplay *display, int gl) {
    RenderMessage m = {0};
    const size_t header = offsetof(RenderMessage,data);
    size_t len = 0;
    int fd = -1;
    int count = receive_message(gl,&m,sizeof(m),&len,&fd,1);
    bool ok = count >= 0 && len >= header && m.size <= RENDER_BYTES && len == header+m.size;
    if (ok && m.op == BIND_WINDOW_TARGET) {
        BufferInfo info = {m.a[0],m.a[1],m.a[2],m.a[3],m.a[4]};
        unsigned i = info.slot - WINDOW_FIRST;
        ok = !m.size && count == 1 && !r->offscreen_texture && i < WINDOW_COUNT &&
             r->windows[i] && r->gpu_windows[i] && m.a[5] &&
             matches_buffer(&r->inputs[i],&info,fd) && render_bind_ahb(r->windows[i],m.a[5]);
        if (ok) { r->offscreen_slot = i; r->offscreen_texture = m.a[5]; }
    } else if (ok && m.op == SEAL_WINDOW_TARGET) {
        ok = !m.size && !count && r->offscreen_texture &&
             m.a[0] == WINDOW_FIRST+r->offscreen_slot && m.a[2] == r->offscreen_texture &&
             render_attachment(m.a[1],m.a[2]);
        if (ok) {
            glFinish();
            ok = glGetError() == GL_NO_ERROR;
            if (ok) dprintf(r->journal,"SF offscreen completed slot=%u size=%ux%u\n",m.a[0],
                    r->inputs[r->offscreen_slot].info.width,r->inputs[r->offscreen_slot].info.height);
            r->offscreen_texture = 0;
        }
    } else if (ok && m.op == IMPORT_WINDOW) {
        BufferInfo info = {m.a[0],m.a[1],m.a[2],m.a[3],m.a[4]};
        unsigned i = info.slot - WINDOW_FIRST;
        ok = !m.size && count == 1 && i < WINDOW_COUNT && r->windows[i] &&
             matches_buffer(&r->inputs[i],&info,fd) && render_sample_ahb(r->windows[i]);
        if (ok) { r->sampled = i; ++r->imports; r->frame_slots |= 1u << i; r->used |= 1u << i; }
    } else if (ok && m.op == IMPORT_PANEL) {
        ok = (r->apk || r->system) && !m.size && count == 1 && sample_panel(fd,m.a[0],m.a[1],m.a[2]);
        if (ok) {
            ++r->panel_imports;
            if (m.a[0] == WIDTH && m.a[1] == HEIGHT) ++r->full_panels;
        }
    } else if (ok) {
        ok = !count && m.op != IMPORT_EXTERNAL && local_render(display,&m);
    }
    if (count == 1) close(fd);
    if (!ok) {
        dprintf(r->journal,"render rejected op=%u bytes=%zu fds=%d args=%u,%u,%u,%u\n",
                len>=header?m.op:0,len,count,m.a[0],m.a[1],m.a[2],m.a[3]);
        LOG("render rejected op=%u bytes=%zu fds=%d",len>=header?m.op:0,len,count);
        return false;
    }
    return send(gl,&m,header+m.size,MSG_NOSIGNAL) == (ssize_t)(header+m.size);
}

static bool next_frame(Run *r, unsigned frame) {
    WindowStep step = {.frame=frame};
    JNIEnv *env = r->env;
    jintArray event;
    do {
        event = (*env)->CallObjectMethod(env,r->activity,r->poll_touch);
        if ((*env)->ExceptionCheck(env)) return false;
        if (!event && (r->apk || r->system)) return true;
        if (!event && r->live) {
            logs(r);
            if (!alive(r)) return false;
        }
    } while (!event && r->live);
    r->touched = event != NULL;
    if (event) {
        int length = (*env)->GetArrayLength(env,event);
        if (r->live && !length) {
            (*env)->DeleteLocalRef(env,event);
            r->stopped = true;
            return true;
        }
        if (r->system && length >= IME_HEADER && length <= IME_HEADER + IME_TEXT) {
            int32_t packet[IME_HEADER + IME_TEXT];
            (*env)->GetIntArrayRegion(env,event,0,length,packet);
            (*env)->DeleteLocalRef(env,event);
            if ((*env)->ExceptionCheck(env) || !ime_valid(packet,(size_t)length,false)) return false;
            if (!r->input_ready) return true;
            ++r->input_seq;
            return send(r->pair[SCENE][0],packet,(size_t)length*4,MSG_NOSIGNAL|MSG_DONTWAIT) == length*4;
        }
        if (length != 3) return false;
        jint fields[3];
        (*env)->GetIntArrayRegion(env,event,0,3,fields);
        (*env)->DeleteLocalRef(env,event);
        if ((*env)->ExceptionCheck(env) || fields[0]<0 || fields[0]>4 || fields[1]<0 ||
            fields[1]>=WIDTH || fields[2]<0 || fields[2]>=HEIGHT) return false;
        step.action = fields[0]+1; // Android ACTION_DOWN is 0; reserve 0 for no change.
        r->px = step.x = fields[1];
        r->py = step.y = fields[2];
        r->pressed = step.action == TOUCH_DOWN || step.action == TOUCH_MOVE;
    }
    if (r->system && !r->input_ready) return true;
    if (r->apk || r->system) step.frame = ++r->input_seq;
    return send(r->pair[SCENE][0],&step,sizeof(step),MSG_NOSIGNAL | MSG_DONTWAIT) == sizeof(step);
}

static bool present(Run *r,DirectDisplay *display, unsigned frame) {
    Packet p;
    int fds[MAX_FDS], hwc = r->pair[HWC][0];
    int count = receive_packet(hwc,&p,fds);
    if (count < 0) return false;
    bool windowed = r->apk || r->system;
    bool cached = false;
    // A dialog, dim layer or other partial window may be the only source of a
    // new composition. Validate the completed HWC target, not source coverage.
    bool valid = p.info.slot < SLOT_COUNT && p.action == KEEP;
    if (!valid) LOG("invalid target frame=%u seq=%u slot=%u action=%u imports=%u last=%u panels=%u",
                    frame,p.sequence,p.info.slot,p.action,r->imports,r->last_imports,r->panel_imports);
    r->last_imports = r->imports;
    if (valid) {
        RegisteredBuffer expected[POOL_SIZE];
        memcpy(expected,r->pool,sizeof(expected));
        expected[frame % SLOT_COUNT] = r->pool[p.info.slot];
        valid = match_frame(&p,fds,count,frame,expected,-1);
    }
    for (int i=1;i<count;++i) if (!wait_and_close(fds[i])) valid = false;
    if (count) close(fds[0]);
    RenderMessage post = {.op=POST_TARGET,.a={frame,p.info.slot}};
    if (!valid || !direct_hwc_present(display,&post,&cached)) {
        dprintf(r->journal,"target post failed frame=%u valid=%d slot=%u samples=%#x panels=%u full=%u cached=%d\n",
                frame,valid,p.info.slot,r->frame_slots,r->panel_imports,r->full_panels,cached);
        LOG("target post failed frame=%u valid=%d slot=%u panels=%u",frame,valid,p.info.slot,r->panel_imports);
        return false;
    }
    uint64_t hash, expected=14695981039346656037ull;
    memcpy(&hash,post.a+2,sizeof(hash));
    const BufferInfo *source = &r->inputs[r->sampled].info;
    // A real WMS scene may add solid dim layers, crop, alpha or transforms
    // without importing another texture. Source-count alone cannot prove an
    // identity blit. Keep source equality for fixtures; system sessions verify
    // the sealed target, backing, fences and actual displayed scene instead.
    bool composite = r->system || r->panel_imports || (windowed &&
            (__builtin_popcount(r->frame_slots) > 1 || source->width != WIDTH || source->height != HEIGHT));
    if (cached) {
        if (frame<JOURNAL_FRAMES) dprintf(r->journal,"cached frame=%u slot=%u\n",frame,p.info.slot);
    } else if (composite) {
        // Multiple windows and a single translated/clipped subwindow differ
        // from their source. The sealed full HWC target was checked above.
        // Record its actual output hash; activity.py checks the settled images.
        if (frame<JOURNAL_FRAMES) dprintf(r->journal,"panel frame=%u samples=%u slots=%#x full=%u\n",
                               frame,r->panel_imports,r->frame_slots,r->full_panels);
    } else if (r->sketch) {
        // SF holds the sampled buffer through this synchronous HWC present.
        // Activity frames have an independent input sequence and may repeat.
        AHardwareBuffer *input = r->windows[r->sampled];
        if (!direct_checksum_oriented(input, &expected,r->gpu_windows[r->sampled])) return false;
        if (!r->live && (!frame || r->touched || frame+1 == FRAME_COUNT)) {
            // Three points on the fixture stroke, away from the progress strip.
            void *address = NULL;
            if (AHardwareBuffer_lock(input,AHARDWAREBUFFER_USAGE_CPU_READ_RARELY,-1,NULL,&address)) return false;
            const uint32_t *pixels = address;
            unsigned stride = r->inputs[r->sampled].info.stride;
            dprintf(r->journal,"ink frame=%u pixels=%08x,%08x,%08x\n",frame,
                    pixels[200*stride+120],pixels[300*stride+240],pixels[600*stride+240]);
            if (AHardwareBuffer_unlock(input,NULL)) return false;
        }
    } else {
        unsigned left=frame*5 % 400, top=80 + frame*7 % 640;
        for (unsigned y=0;y<HEIGHT;y++) for (unsigned x=0;x<WIDTH;x++) {
            unsigned pixel = y < 48 ? 0xffc06000u + frame : 0xff302010u;
            if (x>=left && x<left+80 && y>=top && y<top+80) pixel=0xff60e040u;
            if (r->pressed) {
                int dx=(int)x-r->px, dy=(int)y-r->py;
                if (dx*dx+dy*dy <= 32*32) pixel=0xff40c0ffu;
            }
            expected=(expected ^ pixel)*1099511628211ull;
        }
    }
    // Cached posts were checked against the last sealed hash by HWC present.
    bool pixels_ok = cached || composite || hash == expected;
    if (!pixels_ok) {
        dprintf(r->journal,"mismatch frame=%u slot=%u hash=%llx want=%llx\n",frame,p.info.slot,
                (unsigned long long)hash,(unsigned long long)expected);
        LOG("mismatch frame=%u slot=%u hash=%llx want=%llx",frame,p.info.slot,(unsigned long long)hash,(unsigned long long)expected);
    }
    if (!r->live || !frame || (windowed && frame<JOURNAL_FRAMES)) dprintf(r->journal,"%s frame=%u slot=%u latch=%lld hash=%llx\n",
            direct_latch(display) ? "HWC" : "offscreen",frame,p.info.slot,(long long)direct_latch(display),(unsigned long long)hash);
    r->frame_slots = r->panel_imports = r->full_panels = 0;
    Packet reply = {.type=COMPLETE,.sequence=frame,.info.slot=p.info.slot};
    return pixels_ok && send_packet(hwc,&reply,NULL,0);
}

JNIEXPORT jlong JNICALL Java_io_androidcontainer_localsf_GuestSession_acquireWindow(
        JNIEnv *env, jclass cls, jobject surface) {
    (void)cls;
    return (jlong)(intptr_t)ANativeWindow_fromSurface(env,surface);
}

static bool update_window(Run *r, DirectDisplay *display, unsigned frame) {
    JNIEnv *env = r->env;
    jlong value = (*env)->CallLongMethod(env,r->activity,r->poll_window);
    if ((*env)->ExceptionCheck(env)) return false;
    if (value == -1) return true;
    ANativeWindow *window = (ANativeWindow *)(intptr_t)value;
    bool ok = direct_set_window(display,window);
    if (window) ANativeWindow_release(window);
    if (ok) dprintf(r->journal,"display %s generation=%u frames=%u latch=%lld\n",
                    value ? "attached" : "detached", ++r->display_generation, frame,
                    (long long)direct_latch(display));
    else LOG("display change failed frames=%u attach=%d",frame,value != 0);
    return ok;
}

static bool render(Run *r,DirectDisplay *display) {
#define CHECK_LOOP(x) do { if (!(x)) { dprintf(r->journal,"failed line=%d %s errno=%d\n",__LINE__,#x,errno); return false; } } while (0)
    int gl=r->pair[SF][0];
    struct pollfd p[]={{gl,POLLIN,0},{r->pair[HWC][0],POLLIN,0},{r->prop,POLLIN,0},{r->logdw,POLLIN,0},
                       {r->pair[ALLOC][0],POLLIN,0},{r->apk || r->system ? r->pair[SCENE][0] : -1,POLLIN,0},
                       {r->app_gpu,POLLIN,0},{host_dns_listener(r->dns),POLLIN,0}};
    unsigned ready=0, frame=0, commands=0;
    struct timespec start, now;
    // Screen-off suspend must not extend a headless probe past the ADB deadline.
    clockid_t timer = r->system ? CLOCK_BOOTTIME : CLOCK_MONOTONIC;
    clock_gettime(timer,&start);
    struct timespec boot_start = start;
    unsigned last_commands=0;
    while (commands-last_commands<65536) {
        clock_gettime(timer,&now);
        if (r->system && !r->system_seconds && !r->input_ready && now.tv_sec-boot_start.tv_sec > 120) {
            dprintf(r->journal,"system input startup timed out\n");
            return false;
        }
        if (r->system && r->system_seconds && (now.tv_sec-boot_start.tv_sec > r->system_seconds ||
                (now.tv_sec-boot_start.tv_sec == r->system_seconds && now.tv_nsec >= boot_start.tv_nsec))) {
            if (!alive(r)) return false;
            dprintf(r->journal,"observation complete frames=%u commands=%u seconds=%d\n",frame,commands,r->system_seconds);
            return true;
        }
        if (!r->system && (!r->apk || !frame) && now.tv_sec-start.tv_sec > 25) break;
        // Choreographer can schedule zero or many frames for a touch. Keep
        // servicing GPU and HWC traffic even when there is no new input.
        CHECK_LOOP(alive(r));
        CHECK_LOOP(TEMP_FAILURE_RETRY(poll(p,8,r->apk || (r->system && r->input_ready) ? 16 : 100))>=0);
        if (p[6].revents) CHECK_LOOP(app_render_accept(r->app_render,r->app_gpu));
        if (p[7].revents) CHECK_LOOP(host_dns_accept(r->dns));
        // The guest can finish its last Activity or the owner can explicitly
        // close the session. Losing just the display does neither.
        if (p[5].revents) {
            int32_t packet[IME_HEADER + IME_TEXT] = {0};
            ssize_t size = recv(p[5].fd,packet,sizeof(packet),MSG_DONTWAIT|MSG_TRUNC);
            uint8_t state = *(uint8_t *)packet;
            if (r->system) {
                if (size == 1 && state == 1 && !r->input_ready) {
                    r->input_ready = true;
                    dprintf(r->journal,"system input ready\n");
                } else {
                    CHECK_LOOP(size > 0 && size <= (ssize_t)sizeof(packet) && size%4 == 0 &&
                            ime_valid(packet,(size_t)size/4,true));
                    jintArray values = (*r->env)->NewIntArray(r->env,size/4);
                    CHECK_LOOP(values);
                    (*r->env)->SetIntArrayRegion(r->env,values,0,size/4,packet);
                    (*r->env)->CallVoidMethod(r->env,r->activity,r->ime_state,values);
                    (*r->env)->DeleteLocalRef(r->env,values);
                    CHECK_LOOP(!(*r->env)->ExceptionCheck(r->env));
                }
            } else {
                bool destroyed = size==1 && state==6;
                dprintf(r->journal,"windows allocated=%u retired=%u spills=%u\n",r->allocated,r->retired,r->spills);
                dprintf(r->journal,"activity closed frames=%u inputs=%u destroyed=%d reason=%s\n",
                        frame,r->input_seq,destroyed,r->stopped ? "host" : "guest");
                return destroyed;
            }
        }
        CHECK_LOOP(update_window(r,display,frame));
        if (r->system) {
            CHECK_LOOP(next_frame(r,frame));
            if (r->stopped) {
                dprintf(r->journal,"system closed frames=%u inputs=%u reason=host\n",frame,r->input_seq);
                return true;
            }
        }
        if (r->apk && frame && !r->stopped) {
            if (!next_frame(r,frame)) return false;
            if (r->stopped) {
                WindowStep close_step = {.frame=r->input_seq+1,.action=TOUCH_NONE};
                if (send(p[5].fd,&close_step,sizeof(close_step),MSG_NOSIGNAL|MSG_DONTWAIT)!=sizeof(close_step)) return false;
                start=now;
            }
        }
        if (r->stopped && now.tv_sec-start.tv_sec>2) return false;
        if (p[4].revents) CHECK_LOOP(loan(r));
        if (p[3].revents) logs(r);
        if (p[2].revents) CHECK_LOOP(property(r,&ready));
        if (p[1].revents) {
            CHECK_LOOP(present(r,display,frame));
            ++frame;
            if (!r->live && frame == FRAME_COUNT) {
                dprintf(r->journal,"window inputs=%u used=%#x imports=%u\n",r->allocated,r->used,r->imports);
                LOG("window inputs=%u used=%#x imports=%u",r->allocated,r->used,r->imports);
                if (__builtin_popcount(r->used)<2 || r->imports<FRAME_COUNT) return false;
                LOG("verified frames=%u commands=%u",frame,commands);
                return true;
            }
            if (!r->system && !r->apk && !next_frame(r,frame)) return false;
            if (!r->apk && r->stopped) {
                LOG("interactive closed frames=%u",frame);
                return true;
            }
            if (r->live && !r->stopped) {
                last_commands=commands;
                clock_gettime(timer,&start);
            }
        }
        if (p[0].revents) {
            ++commands;
            CHECK_LOOP(command(r,display,gl));
        }
        if (r->system && r->input_ready && !r->displayed && direct_latch(display)) {
            (*r->env)->CallVoidMethod(r->env,r->activity,r->frame_presented);
            if ((*r->env)->ExceptionCheck(r->env)) return false;
            r->displayed = true;
        }
    }
    return false;
#undef CHECK_LOOP
}

static bool read_classpath(int dir, const char *path, const char *prefix, char *out, size_t size) {
    int fd = openat(dir, path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return false;
    ssize_t n = TEMP_FAILURE_RETRY(read(fd, out, size));
    close(fd);
    return n > (ssize_t)strlen(prefix) && n < (ssize_t)size && !strncmp(out, prefix, strlen(prefix));
}

JNIEXPORT jboolean JNICALL Java_io_androidcontainer_localsf_GuestSession_run(
        JNIEnv *env,jobject self,jstring root,jboolean sketch,jboolean live,jboolean apk,jboolean system,jint seconds) {
    if (system && seconds && (seconds < 30 || seconds > 180)) return false;
    Run r = {.system=system,.system_seconds=seconds,.apk=apk,.sketch=sketch,.live=live,.journal=-1,.dir=-1,.prop=-1,.logdw=-1,.log=-1,.identity=-1,.zygote=-1,.app_gpu=-1,.env=env,.activity=self};
    memset(r.pair,-1,sizeof(r.pair));
    memset(r.leases,-1,sizeof(r.leases));
    bool ok=false;
    DirectDisplay *display=NULL;
    r.root=(*env)->GetStringUTFChars(env,root,NULL);
    REQUIRE(r.root);
    r.poll_touch=(*env)->GetMethodID(env,(*env)->GetObjectClass(env,self),"pollTouch","()[I");
    r.poll_window=(*env)->GetMethodID(env,(*env)->GetObjectClass(env,self),"pollWindow","()J");
    r.frame_presented=(*env)->GetMethodID(env,(*env)->GetObjectClass(env,self),"framePresented","()V");
    r.ime_state=(*env)->GetMethodID(env,(*env)->GetObjectClass(env,self),"imeState","([I)V");
    REQUIRE(r.poll_touch && r.poll_window && r.frame_presented && r.ime_state);
    r.dir=open(r.root,O_DIRECTORY|O_RDONLY|O_CLOEXEC);
    if (sketch) REQUIRE(read_classpath(r.dir,"data/bootclasspath","BOOTCLASSPATH=",r.boot,sizeof(r.boot)));
    if (system) {
        REQUIRE(read_classpath(r.dir,"data/serverclasspath","SYSTEMSERVERCLASSPATH=",r.server,sizeof(r.server)));
        REQUIRE(read_classpath(r.dir,"data/standalone","STANDALONE_SYSTEMSERVER_JARS=",r.standalone,sizeof(r.standalone)));
        r.properties = guest_properties_open(r.dir);
        REQUIRE(r.properties);
        int len = snprintf(r.classpath,sizeof(r.classpath),"CLASSPATH=/data/bootstrap.jar:%s",
                           r.server+strlen("SYSTEMSERVERCLASSPATH="));
        REQUIRE(len > 0 && (size_t)len < sizeof(r.classpath));
        r.identity = memfd_create("guest-identities", MFD_CLOEXEC);
        REQUIRE(r.identity >= 0 && !ftruncate(r.identity, sizeof(GuestIdentities)));
        r.identities = mmap(NULL, sizeof(GuestIdentities), PROT_READ|PROT_WRITE, MAP_SHARED, r.identity, 0);
        if (r.identities == MAP_FAILED) { r.identities = NULL; goto done; }
        r.identities->magic = GUEST_IDENTITY_MAGIC;
        r.zygote = service_socket(r.root, "zygote", SOCK_STREAM);
        REQUIRE(r.zygote >= 0);
        if (!faccessat(r.dir, "data/app-hwui", F_OK, 0)) {
            r.app_gpu = service_socket(r.root, "app_gpu", SOCK_SEQPACKET);
            REQUIRE(r.app_gpu >= 0);
        }
    }
    r.prop=service_socket(r.root,"property_service",SOCK_STREAM);
    r.logdw=service_socket(r.root,"logdw",SOCK_DGRAM);
    r.log=openat(r.dir,"data/guest.log",O_WRONLY|O_CREAT|O_TRUNC|O_CLOEXEC,0600);
    r.journal=openat(r.dir,"data/presents.log",O_WRONLY|O_CREAT|O_TRUNC|O_CLOEXEC,0600);
    REQUIRE(r.journal>=0 && (!live || sketch));
    if (system) {
        r.native_dns=!faccessat(r.dir,"data/native-dns",F_OK,0);
        r.native_binder=!faccessat(r.dir,"data/native-binder",F_OK,0);
        dprintf(r.journal,"binder transport=%s\n",r.native_binder ? "public-userspace-v1" : "compatibility");
        r.dns=r.native_dns ? host_dns_open_native(r.journal,r.identities) : host_dns_open(r.journal,r.identities);
        REQUIRE(r.dns);
        dprintf(r.journal,"dns transport=%s legacy-listener=%d\n",r.native_dns ? "container-v1" : "twoyi-channel2",!r.native_dns);
    }
    REQUIRE(!socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,r.pair[SM]));
    if (system) REQUIRE(!socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,r.pair[HSM]));
    REQUIRE(r.dir>=0 && r.prop>=0 && r.logdw>=0 && r.log>=0 && managers(&r));
    for (int i=ALLOC;i<CHILDREN;++i) if (channel[i])
        REQUIRE(!socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,r.pair[i]));
    for (int i=ALLOC;i<=SF;++i) REQUIRE(spawn(&r,i));
    if (system) {
        pid_t publishers[] = {r.child[ALLOC], r.child[HWC], r.child[CONFIGSTORE], r.child[SCENE]};
        REQUIRE(send(r.pair[HSM][0], publishers, sizeof(publishers), MSG_NOSIGNAL) == sizeof(publishers));
        close(r.pair[HSM][0]);
        r.pair[HSM][0] = -1;
    }
    pid_t peers[] = {r.child[SF],r.child[SCENE],r.child[SCENE]};
    size_t bytes = (system ? 3 : 2) * sizeof(pid_t);
    REQUIRE(send(r.pair[SM][0],peers,bytes,MSG_NOSIGNAL)==(ssize_t)bytes);
    if (system) REQUIRE(spawn(&r,ZYGOTE) && spawn(&r,OBSERVER));
    if (r.app_gpu >= 0) {
        r.app_render = app_render_open(r.journal, r.identities);
        REQUIRE(r.app_render);
    }
    display=direct_open(NULL);
    REQUIRE(display && render(&r,display));
    ok=true;
done:
    app_render_close(r.app_render);
    r.app_render=NULL;
    if (r.app_gpu >= 0) close(r.app_gpu);
    if (!alive(&r)) ok=false;
    // The original Zygote moves app children to SystemServer's private group.
    // Both groups were created above; neither includes the host APK process.
    if (system) for (int i = SCENE; i <= ZYGOTE; ++i)
        if ((i == SCENE || i == ZYGOTE) && r.child[i] > 0) kill(-r.child[i], SIGKILL);
    for (int i=0;i<CHILDREN;++i) if (r.child[i]>0) kill(r.child[i],SIGKILL);
    for (int i=0;i<CHILDREN;++i) {
        if (r.child[i]>0 && TEMP_FAILURE_RETRY(waitpid(r.child[i],NULL,0)) != r.child[i]) ok=false;
        for (int j=0;j<2;++j) if (r.pair[i][j]>=0) close(r.pair[i][j]);
    }
    host_dns_close(r.dns);
    if (r.logdw>=0) { logs(&r); close(r.logdw); }
    if (r.log>=0) close(r.log);
    if (r.journal>=0) close(r.journal);
    if (r.properties) munmap(r.properties,GUEST_AREA_SIZE);
    if (r.identities) munmap(r.identities,sizeof(*r.identities));
    if (r.identity>=0) close(r.identity);
    if (r.zygote>=0) close(r.zygote);
    if (r.dir>=0) close(r.dir);
    if (r.prop>=0) close(r.prop);
    if (r.root) (*env)->ReleaseStringUTFChars(env,root,r.root);
    local_render_close();
    for (unsigned i=0;i<WINDOW_COUNT;++i) drop_window(&r,i);
    for (unsigned i=0;i<BITMAP_COUNT;++i) if (r.bitmaps[i].buffer) {
        close(r.bitmaps[i].lease);
        AHardwareBuffer_release(r.bitmaps[i].buffer);
    }
    direct_close(display);
    return ok;
}
