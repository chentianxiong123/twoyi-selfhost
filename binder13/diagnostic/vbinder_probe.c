/* Android 13 guest only. Exercise the image's own libbinder_ndk transport. */
#include <android/binder_ibinder.h>
#include <android/binder_parcel.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/system_properties.h>
#include <unistd.h>

static const char service[] = "selfhost.vbinder.echo";
static int logfd;
static atomic_bool dead;
#define LOG(...) dprintf(logfd, __VA_ARGS__)
#define CHECK(call) do { binder_status_t rc = (call); if (rc) { \
    LOG("%d " #call " failed=%d\n", getpid(), rc); return 1; } } while (0)

static void *create(void *data) { return data; }
static void destroy(void *data) { (void)data; }
static void died(void *cookie) { (void)cookie; atomic_store(&dead, true); }

static binder_status_t transact(AIBinder *binder, transaction_code_t code,
                                const AParcel *in, AParcel *out) {
    (void)binder;
    if (code == FIRST_CALL_TRANSACTION + 1) {
        LOG("server pid=%d exit requested\n", getpid());
        _exit(0);
    }
    if (code != FIRST_CALL_TRANSACTION) return STATUS_UNKNOWN_TRANSACTION;
    int32_t value;
    binder_status_t rc = AParcel_readInt32(in, &value);
    if (rc) return rc;
    LOG("server pid=%d received=%d\n", getpid(), value);
    rc = AParcel_writeInt32(out, getpid());
    return rc ? rc : AParcel_writeInt32(out, value ^ 0x513);
}

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    logfd = open("/capture/vbinder", O_CREAT | O_APPEND | O_WRONLY, 0600);
    if (logfd < 0) return 1;
    LOG("%s pid=%d started\n", argv[1], getpid());
    char ready[PROP_VALUE_MAX] = {0};
    for (int n = 0; n < 250; n++) {
        __system_property_get("servicemanager.ready", ready);
        if (!strcmp(ready, "true")) break;
        usleep(20000);
    }
    if (strcmp(ready, "true")) { LOG("ready timeout\n"); return 1; }
    // Platform exports are present in the image, outside the app NDK stubs.
    void (*start)(void) = dlsym(RTLD_DEFAULT, "ABinderProcess_startThreadPool");
    binder_status_t (*add)(AIBinder *, const char *) = dlsym(RTLD_DEFAULT, "AServiceManager_addService");
    AIBinder *(*lookup)(const char *) = dlsym(RTLD_DEFAULT, "AServiceManager_checkService");
    AIBinder_Class *cls = AIBinder_Class_define(service, create, destroy, transact);
    if (!start || !add || !lookup || !cls) { LOG("missing binder API\n"); return 1; }
    start();
    if (!strcmp(argv[1], "server")) {
        AIBinder *local = AIBinder_new(cls, NULL);
        if (!local) return 1;
        CHECK(add(local, service));
        LOG("server pid=%d registered %s\n", getpid(), service);
        for (;;) pause();
    }
    AIBinder *remote = NULL;
    for (int n = 0; n < 150 && !(remote = lookup(service)); n++) usleep(20000);
    if (!remote || !AIBinder_isRemote(remote) || !AIBinder_associateClass(remote, cls)) {
        LOG("remote lookup failed\n"); return 1;
    }
    AIBinder_DeathRecipient *recipient = AIBinder_DeathRecipient_new(died);
    if (!recipient) return 1;
    CHECK(AIBinder_linkToDeath(remote, recipient, NULL));
    AParcel *in = NULL, *out = NULL;
    int32_t nonce = getpid() ^ 0x123456, pid, answer;
    CHECK(AIBinder_prepareTransaction(remote, &in));
    CHECK(AParcel_writeInt32(in, nonce));
    CHECK(AIBinder_transact(remote, FIRST_CALL_TRANSACTION, &in, &out, 0));
    CHECK(AParcel_readInt32(out, &pid));
    CHECK(AParcel_readInt32(out, &answer));
    AParcel_delete(out);
    out = NULL;
    LOG("client pid=%d remote=%d sent=%d reply=%d\n", getpid(), pid, nonce, answer);
    if (pid <= 0 || pid == getpid() || answer != (nonce ^ 0x513) || atomic_load(&dead)) return 1;
    CHECK(AIBinder_prepareTransaction(remote, &in));
    CHECK(AIBinder_transact(remote, FIRST_CALL_TRANSACTION + 1, &in, &out, FLAG_ONEWAY));
    for (int n = 0; n < 150 && !atomic_load(&dead); n++) usleep(20000);
    if (!atomic_load(&dead)) { LOG("death timeout\n"); return 1; }
    LOG("client pid=%d death callback received PASS\n", getpid());
    return 0;
}
