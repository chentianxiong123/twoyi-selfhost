// Standalone ART entry: do not start app_process's Binder thread pool.
#include <android_runtime/AndroidRuntime.h>
#include <cstring>

class SmokeRuntime final : public android::AndroidRuntime {
public:
    SmokeRuntime(char *args, size_t size) : AndroidRuntime(args, size) {}
    void onStarted() override {}
};

int main(int argc, char **argv) {
    SmokeRuntime runtime(argv[0], strlen(argv[0]) + 1);
    for (int i = 1; i < argc; ++i) runtime.addOption(argv[i]);
    android::Vector<android::String8> args;
    runtime.start("io.androidcontainer.tests.ArtSmoke", args, true);
    return 0;
}
