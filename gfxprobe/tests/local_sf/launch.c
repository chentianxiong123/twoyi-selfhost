// One app-local Android 13 SurfaceFlinger slice. No host service registration.
#define _GNU_SOURCE
#include "endpoint.h"
#include "window_step.h"
#include "../../jni/render_executor.h"
#include "frame_protocol.h"
#include <android/log.h>
#include <android/native_window_jni.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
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
int shim_run_root(const char *, const char *, int, char **, char **);
int export_linear_buffer(AHardwareBuffer *, BufferInfo *);

enum { SM, HSM, ALLOC, HWC, CONFIGSTORE, SCENE, SF, CHILDREN };
static const char *const exe[] = {"system/bin/servicemanager", "system/bin/hwservicemanager",
    "vendor/bin/hw/android.hardware.graphics.allocator@2.0-service",
    "vendor/bin/hw/android.hardware.graphics.composer@2.1-service",
    "vendor/bin/hw/android.hardware.configstore@1.1-service", "data/sf-scene", "system/bin/surfaceflinger"};
static const char *const channel[] = {[SM]="AC_REGISTRY_FD", [ALLOC]="AC_ALLOCATOR_FD", [HWC]="AC_COMPOSER_FD", [SCENE]="AC_STEP_FD", [SF]="AC_RENDER_FD"};

typedef struct {
    pid_t child[CHILDREN];
    int pair[CHILDREN][2], prop, dir, logdw, log;
    const char *root;
    JNIEnv *env;
    jobject activity;
    jmethodID poll_touch;
    bool pressed;
    int px, py;
    RegisteredBuffer pool[POOL_SIZE], inputs[WINDOW_COUNT];
    AHardwareBuffer *windows[WINDOW_COUNT];
    unsigned targets, allocated, imports, used, last_imports;
} Run;

static bool spawn(Run *r, int role) {
    char log[512], fd[64];
    snprintf(log,sizeof(log),"%s/data/%d.log",r->root,role);
    if (channel[role]) snprintf(fd,sizeof(fd),"%s=%d",channel[role],r->pair[role][1]);
    char frames[16];
    snprintf(frames,sizeof(frames),"%d",FRAME_COUNT);
    char *args[] = {frames, NULL};
    char *env[] = {"ANDROID_ROOT=/system", "ANDROID_DATA=/data", "ANDROID_RUNTIME_ROOT=/apex/com.android.runtime",
                   "ANDROID_I18N_ROOT=/apex/com.android.i18n", "AC_RENDER_DIRECT=1", "AC_WINDOW=1", channel[role] ? fd : NULL, NULL};
    pid_t parent = getpid(), pid = fork();
    if (!pid) {
        if (prctl(PR_SET_PDEATHSIG, SIGKILL) || getppid() != parent) _exit(120);
        for (int i = 0; i < CHILDREN; ++i) {
            if (r->pair[i][0] >= 0) close(r->pair[i][0]);
            if (i != role && r->pair[i][1] >= 0) close(r->pair[i][1]);
        }
        close(r->dir); close(r->prop); close(r->logdw); close(r->log);
        int out = open(log,O_WRONLY|O_TRUNC|O_CREAT|O_CLOEXEC,0600);
        if (out < 0 || dup2(out, 2) < 0 || dup2(out, 1) < 0) _exit(121);
        close(out);
        shim_run_root(r->root,exe[role],role == SCENE, args, env);
        _exit(122);
    }
    if (pid < 0) return false;
    r->child[role] = pid;
    LOG("role=%d pid=%d %s",role,pid,exe[role]);
    if (r->pair[role][1] >= 0) { close(r->pair[role][1]); r->pair[role][1] = -1; }
    return true;
}

static bool alive(Run *r) {
    for (int i=0;i<CHILDREN;++i) if (r->child[i]>0) {
        int status;
        pid_t pid = TEMP_FAILURE_RETRY(waitpid(r->child[i], &status, WNOHANG));
        if (!pid) continue;
        r->child[i] = 0;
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
                    (type == SOCK_STREAM && listen(fd,16)))) { close(fd); return -1; }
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
    // Only new processes use the ready snapshot. Existing mappings stay valid.
    return ready == 3 && !renameat(r->dir,"data/ready",r->dir,"dev/__properties__");
}

static bool loan(Run *r) {
    int channel = r->pair[ALLOC][0], fds[MAX_FDS];
    Packet request, reply = {0};
    int count = receive_packet(channel,&request,fds);
    for (int i=0; i<count; ++i) close(fds[i]);
    if (count != 0) return false;
    int fd;
    RegisteredBuffer *slot;
    if (request.type == ALLOC_WINDOW && r->allocated < WINDOW_COUNT) {
        unsigned i = r->allocated++;
        AHardwareBuffer_Desc desc = {.width=WIDTH,.height=HEIGHT,.layers=1,
            .format=AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM,
            .usage=AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN | AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE};
        if (AHardwareBuffer_allocate(&desc,&r->windows[i])) return false;
        slot = &r->inputs[i];
        slot->info = (BufferInfo){WINDOW_FIRST+i,WIDTH,HEIGHT,0,FORMAT_RGBA8888};
        fd = export_linear_buffer(r->windows[i],&slot->info);
        reply.type = BUFFER;
    } else if (request.type == ALLOC_TARGET && r->targets < SLOT_COUNT) {
        unsigned i = r->targets++;
        slot = &r->pool[i];
        slot->info = (BufferInfo){i,WIDTH,HEIGHT,512,FORMAT_RGBA8888};
        fd = memfd_create("sf-target",MFD_CLOEXEC);
        if (fd >= 0 && ftruncate(fd,512*HEIGHT*4)) { close(fd); return false; }
        reply.type = SHARED_MEMORY;
    } else {
        LOG("unexpected allocation type=%u targets=%u windows=%u",request.type,r->targets,r->allocated);
        return false;
    }
    if (fd < 0) return false;
    reply.info = slot->info;
    bool ok = !fstat(fd,&slot->identity) && send_packet(channel,&reply,&fd,1);
    close(fd);
    LOG("loan slot=%u stride=%u inode=%llu",slot->info.slot,slot->info.stride,(unsigned long long)slot->identity.st_ino);
    return ok;
}

static bool command(Run *r, DirectDisplay *display, int gl) {
    RenderMessage m;
    const size_t header = offsetof(RenderMessage,data);
    size_t len = 0;
    int fd = -1;
    int count = receive_message(gl,&m,sizeof(m),&len,&fd,1);
    bool ok = count >= 0 && len >= header && m.size <= RENDER_BYTES && len == header+m.size;
    if (ok && m.op == IMPORT_WINDOW) {
        BufferInfo info = {m.a[0],m.a[1],m.a[2],m.a[3],m.a[4]};
        unsigned i = info.slot - WINDOW_FIRST;
        ok = !m.size && count == 1 && i < r->allocated &&
             matches_buffer(&r->inputs[i],&info,fd) && render_sample_ahb(r->windows[i]);
        if (ok) { ++r->imports; r->used |= 1u << i; }
    } else if (ok) {
        ok = !count && m.op != IMPORT_EXTERNAL && local_render(display,&m);
    }
    if (count == 1) close(fd);
    if (!ok) { LOG("render rejected op=%u bytes=%zu fds=%d",len>=header?m.op:0,len,count); return false; }
    return send(gl,&m,header+m.size,MSG_NOSIGNAL) == (ssize_t)(header+m.size);
}

static bool next_frame(Run *r, unsigned frame) {
    WindowStep step = {.frame=frame};
    JNIEnv *env = r->env;
    jintArray event = (*env)->CallObjectMethod(env,r->activity,r->poll_touch);
    if ((*env)->ExceptionCheck(env)) return false;
    if (event) {
        if ((*env)->GetArrayLength(env,event) != 3) return false;
        jint fields[3];
        (*env)->GetIntArrayRegion(env,event,0,3,fields);
        (*env)->DeleteLocalRef(env,event);
        if ((*env)->ExceptionCheck(env) || fields[0]<0 || fields[0]>3 || fields[1]<0 ||
            fields[1]>=WIDTH || fields[2]<0 || fields[2]>=HEIGHT) return false;
        step.action = fields[0]+1; // Android ACTION_DOWN is 0; reserve 0 for no change.
        r->px = step.x = fields[1];
        r->py = step.y = fields[2];
        r->pressed = step.action == TOUCH_DOWN || step.action == TOUCH_MOVE;
    }
    return send(r->pair[SCENE][0],&step,sizeof(step),MSG_NOSIGNAL) == sizeof(step);
}

static bool present(Run *r,DirectDisplay *display, unsigned frame) {
    Packet p;
    int fds[MAX_FDS], hwc = r->pair[HWC][0];
    int count = receive_packet(hwc,&p,fds);
    if (count < 0) return false;
    bool valid = p.info.slot < SLOT_COUNT && p.action == KEEP && r->imports > r->last_imports;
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
    if (!valid || !direct_command(display,&post)) return false;
    uint64_t hash, expected=14695981039346656037ull;
    memcpy(&hash,post.a+2,sizeof(hash));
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
    if (hash!=expected) LOG("mismatch frame=%u slot=%u hash=%llx want=%llx",frame,p.info.slot,(unsigned long long)hash,(unsigned long long)expected);
    Packet reply = {.type=COMPLETE,.sequence=frame,.info.slot=p.info.slot};
    return hash==expected && send_packet(hwc,&reply,NULL,0);
}

static bool render(Run *r,DirectDisplay *display) {
    int gl=r->pair[SF][0];
    struct pollfd p[]={{gl,POLLIN,0},{r->pair[HWC][0],POLLIN,0},{r->prop,POLLIN,0},{r->logdw,POLLIN,0},
                       {r->pair[ALLOC][0],POLLIN,0}};
    unsigned ready=0, frame=0, commands=0;
    struct timespec start, now;
    clock_gettime(CLOCK_MONOTONIC,&start);
    while (commands<65536) {
        clock_gettime(CLOCK_MONOTONIC,&now);
        if (now.tv_sec-start.tv_sec > 25) break;
        if (!alive(r) || TEMP_FAILURE_RETRY(poll(p,5,100))<0) return false;
        if (p[4].revents && !loan(r)) return false;
        if (p[3].revents) logs(r);
        if (p[2].revents && !property(r,&ready)) return false;
        if (p[1].revents) {
            if (!present(r,display,frame)) { LOG("present failed frame=%u",frame); return false; }
            if (++frame == FRAME_COUNT) {
                LOG("window inputs=%u used=%#x imports=%u",r->allocated,r->used,r->imports);
                if (__builtin_popcount(r->used)<2 || r->imports<FRAME_COUNT) return false;
                LOG("verified frames=%u commands=%u",frame,commands);
                return true;
            }
            if (!next_frame(r,frame)) return false;
        }
        if (p[0].revents) {
            ++commands;
            if (!command(r,display,gl)) return false;
        }
    }
    return false;
}

JNIEXPORT jboolean JNICALL Java_io_androidcontainer_localsf_MainActivity_run(
        JNIEnv *env,jobject self,jobject surface,jstring root) {
    Run r = {.dir=-1,.prop=-1,.logdw=-1,.log=-1,.env=env,.activity=self};
    memset(r.pair,-1,sizeof(r.pair));
    bool ok=false;
    ANativeWindow *window=ANativeWindow_fromSurface(env,surface);
    DirectDisplay *display=NULL;
    r.root=(*env)->GetStringUTFChars(env,root,NULL);
    REQUIRE(window && r.root);
    r.poll_touch=(*env)->GetMethodID(env,(*env)->GetObjectClass(env,self),"pollTouch","()[I");
    REQUIRE(r.poll_touch);
    r.dir=open(r.root,O_DIRECTORY|O_RDONLY|O_CLOEXEC);
    r.prop=service_socket(r.root,"property_service",SOCK_STREAM);
    r.logdw=service_socket(r.root,"logdw",SOCK_DGRAM);
    r.log=openat(r.dir,"data/guest.log",O_WRONLY|O_CREAT|O_TRUNC|O_CLOEXEC,0600);
    REQUIRE(!socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,r.pair[SM]));
    REQUIRE(r.dir>=0 && r.prop>=0 && r.logdw>=0 && r.log>=0 && managers(&r));
    for (int i=ALLOC;i<CHILDREN;++i) if (channel[i])
        REQUIRE(!socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,r.pair[i]));
    for (int i=ALLOC;i<CHILDREN;++i) REQUIRE(spawn(&r,i));
    pid_t peers[] = {r.child[SF],r.child[SCENE]};
    REQUIRE(send(r.pair[SM][0],peers,sizeof(peers),MSG_NOSIGNAL)==sizeof(peers));
    display=direct_open(window);
    REQUIRE(display && render(&r,display));
    ok=true;
done:
    if (!alive(&r)) ok=false;
    for (int i=0;i<CHILDREN;++i) if (r.child[i]>0) kill(r.child[i],SIGKILL);
    for (int i=0;i<CHILDREN;++i) {
        if (r.child[i]>0 && TEMP_FAILURE_RETRY(waitpid(r.child[i],NULL,0)) != r.child[i]) ok=false;
        for (int j=0;j<2;++j) if (r.pair[i][j]>=0) close(r.pair[i][j]);
    }
    if (r.logdw>=0) { logs(&r); close(r.logdw); }
    if (r.log>=0) close(r.log);
    if (r.dir>=0) close(r.dir);
    if (r.prop>=0) close(r.prop);
    if (r.root) (*env)->ReleaseStringUTFChars(env,root,r.root);
    local_render_close();
    for (unsigned i=0;i<WINDOW_COUNT;++i) if (r.windows[i]) AHardwareBuffer_release(r.windows[i]);
    direct_close(display);
    if (window) ANativeWindow_release(window);
    return ok;
}
