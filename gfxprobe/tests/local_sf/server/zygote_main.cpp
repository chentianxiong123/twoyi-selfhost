// A small guest executable: use the image's ART in Zygote mode, with our entry.
#include <android_runtime/AndroidRuntime.h>
#include <binder/ProcessState.h>
#include <cstdio>
#include <cstring>

class GuestRuntime final : public android::AndroidRuntime {
public:
    GuestRuntime(char *args, size_t size) : AndroidRuntime(args, size) {}
    void onStarted() override {}
    // Invoked by the original ZygoteInit only after a real ART fork.
    void onZygoteInit() override { android::ProcessState::self()->startThreadPool(); }
};

int main(int argc, char **argv) {
    size_t size = argv[argc - 1] + strlen(argv[argc - 1]) + 1 - argv[0];
    GuestRuntime runtime(argv[0], size);
    runtime.addOption("-Xzygote");
    // Use existing boot code; JIT and on-start image dex2oat stay disabled.
    runtime.addOption("-Xusejit:false");
    runtime.addOption("-Xuseprofiledjit:false");
    runtime.addOption("-Xnoimage-dex2oat");
    runtime.addOption("-Xms8m");
    runtime.addOption("-Xmx128m");
    android::Vector<android::String8> args;
    runtime.start("io.androidcontainer.server.GuestZygote", args, true);
    fprintf(stderr, "GuestZygote: runtime returned");
    return 1;
}
