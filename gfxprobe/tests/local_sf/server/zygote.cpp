// Rootless native specialization of real guest ART forks. Never changes Linux UID,
// capabilities, namespaces or SELinux domain. Only the exact SystemServer may fork.
#include "identity.h"
#include <android/log.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
extern "C" void __android_log_close();

namespace {
GuestIdentities *table;
GuestIdentity systemServer;
jclass zygoteClass;
jmethodID postFork, preApplication;
bool webViewZygote;

void reap(int) {
    int saved = errno, status;
    pid_t pid;
    while ((pid = waitpid(-1, &status, WNOHANG)) > 0) {
        for (auto &entry : table->entries)
            if (__atomic_load_n(&entry.pid, __ATOMIC_ACQUIRE) == pid)
                __atomic_store_n(&entry.pid, 0, __ATOMIC_RELEASE);
    }
    errno = saved;
}

jint forkApp(JNIEnv *env, jclass, jint uid, jint gid, jintArray, jint flags,
        jobjectArray, jint, jstring, jstring name, jintArray closeFds, jintArray,
        jboolean childZygote, jstring instruction, jstring, jboolean,
        jobjectArray, jobjectArray, jboolean, jboolean) {
    jint fds[2];
    if (!closeFds ||
            env->GetArrayLength(closeFds) != 2) return -1;
    env->GetIntArrayRegion(closeFds, 0, 2, fds);
    ucred peer;
    socklen_t size = sizeof(peer);
    if (getsockopt(fds[0], SOL_SOCKET, SO_PEERCRED, &peer, &size) || size != sizeof(peer) ||
            peer.uid != getuid() || peer.pid != systemServer.pid ||
            guest_process_start(peer.pid) != systemServer.start ||
            guest_identity_uid(table, peer.pid, -1) != 1000) return -1;
    const char *text = name ? env->GetStringUTFChars(name, nullptr) : nullptr;
    if (name && !text) return -1;
    // The platform resolver runs as system:ui. Admit only this system UID
    // specialization, requested by the original SystemServer, not other apps
    // that happen to share its guest UID. Linux credentials remain unchanged.
    bool webViewChild = !webViewZygote && childZygote && uid == 1053 && gid == 1053 &&
            text && !strcmp(text, "webview_zygote");
    bool accepted = webViewZygote
            ? !childZygote && uid == gid && uid >= 99000 && uid <= 99999
            : webViewChild || (!childZygote && ((uid >= 10000 && gid >= 10000) ||
                (uid == 1000 && gid == 1000 && text && !strcmp(text, "system:ui")) ||
                (uid == 1037 && gid == 1037 && text &&
                 !strcmp(text, "WebViewLoader-arm64-v8a"))));
    fprintf(stderr, "GuestZygote: fork request uid=%d gid=%d name=%s flags=%#x child=%d webview=%d\n",
            uid, gid, text ? text : "", flags, childZygote, webViewZygote);
    if (text) env->ReleaseStringUTFChars(name, text);
    if (!accepted) return -1;
    int gate[2];
    if (pipe2(gate, O_CLOEXEC)) return -1;
    sigset_t block, saved;
    sigemptyset(&block);
    sigaddset(&block, SIGCHLD);
    if (sigprocmask(SIG_BLOCK, &block, &saved)) { close(gate[0]); close(gate[1]); return -1; }
    __android_log_close();
    pid_t parent = getpid(), pid = fork();
    if (pid == 0) {
        close(gate[1]);
        char ready = 0;
        if (prctl(PR_SET_PDEATHSIG, SIGKILL) || getppid() != parent ||
                TEMP_FAILURE_RETRY(read(gate[0], &ready, 1)) != 1 || ready != 1) _exit(120);
        close(gate[0]);
        if (!webViewChild) signal(SIGCHLD, SIG_DFL);
        sigprocmask(SIG_SETMASK, &saved, nullptr);
        // Match the stock descriptor-detach contract before Java closes its sockets.
        int empty = open("/dev/null", O_RDWR | O_CLOEXEC);
        if (empty < 0) _exit(121);
        for (int fd : fds) if (fd >= 0 && dup2(empty, fd) < 0) _exit(121);
        close(empty);
        // Only the two fork servers may publish identities. Ordinary guest
        // children inherit a read-only view, including WebView renderers.
        if ((!webViewChild && mprotect(table, sizeof(*table), PROT_READ)) ||
                !initGuestIdentity(env, uid)) _exit(122);
        webViewZygote = webViewChild;
        if (!childZygote) env->CallStaticVoidMethod(zygoteClass, preApplication);
        // These bits belong to libc's optional tagging/zero-init/GWP-ASan policy,
        // not ART. Keep the inherited host allocator policy and pass ART its flags.
        flags &= ~((3 << 19) | (3 << 21) | (1 << 23));
        env->CallStaticVoidMethod(zygoteClass, postFork, flags, JNI_FALSE, childZygote, instruction);
        if (env->ExceptionCheck()) { env->ExceptionDescribe(); _exit(123); }
        fprintf(stderr, "GuestZygote: child pid=%d Linux uid=%u guest uid=%d\n", getpid(), getuid(), uid);
        return 0;
    }
    close(gate[0]);
    int slot = pid > 0 ? guest_identity_add(table, pid, uid, gid) : -1;
    char ready = slot >= 0 ? 1 : 0;
    bool sent = pid > 0 && TEMP_FAILURE_RETRY(write(gate[1], &ready, 1)) == 1 && ready;
    close(gate[1]);
    if (pid > 0 && !sent) kill(pid, SIGKILL);
    sigprocmask(SIG_SETMASK, &saved, nullptr);
    fprintf(stderr, "GuestZygote: fork result pid=%d slot=%d accepted=%d\n", pid, slot, sent);
    return sent ? pid : -1;
}
}

extern "C" JNIEXPORT jboolean JNICALL
Java_io_androidcontainer_server_GuestZygote_init(JNIEnv *env, jclass) {
    table = guestIdentities(true);
    if (!table) return false;
    // The launcher registers SystemServer before starting this zygote. Pin its
    // PID and kernel start time before any application (including system:ui)
    // can be forked; fail closed on an absent or ambiguous authority.
    for (const auto &entry : table->entries) {
        pid_t pid = __atomic_load_n(&entry.pid, __ATOMIC_ACQUIRE);
        if (pid <= 0 || entry.uid != 1000 || entry.gid != 1000) continue;
        if (systemServer.pid || !entry.start || entry.start != guest_process_start(pid)) return false;
        systemServer = entry;
    }
    if (!systemServer.pid) return false;
    fprintf(stderr, "GuestZygote: SystemServer pid=%d start=%llu\n",
            systemServer.pid, static_cast<unsigned long long>(systemServer.start));
    jclass type = env->FindClass("com/android/internal/os/Zygote");
    if (!type) return false;
    zygoteClass = static_cast<jclass>(env->NewGlobalRef(type));
    postFork = env->GetStaticMethodID(type, "callPostForkChildHooks", "(IZZLjava/lang/String;)V");
    preApplication = env->GetStaticMethodID(type, "nativePreApplicationInit", "()V");
    JNINativeMethod method = {"nativeForkAndSpecialize",
        "(II[II[[IILjava/lang/String;Ljava/lang/String;[I[IZLjava/lang/String;Ljava/lang/String;Z[Ljava/lang/String;[Ljava/lang/String;ZZ)I",
        reinterpret_cast<void *>(forkApp)};
    struct sigaction action = {};
    action.sa_handler = reap;
    action.sa_flags = SA_RESTART | SA_NOCLDSTOP;
    sigemptyset(&action.sa_mask);
    return postFork && preApplication && env->RegisterNatives(type, &method, 1) == JNI_OK &&
           !sigaction(SIGCHLD, &action, nullptr);
}
