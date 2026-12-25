// binder13/tools/uapi_check.c
// Compare the probe's hand-written binder ABI constants against the
// kernel UAPI header installed on the build host. Prints the same keys the
// probe prints in --consts mode; repro.sh diffs the two outputs.
// The kernel header lives at linux/android/binder.h in current Debian
// (older systems used linux/binder.h); try both.
#if __has_include(<linux/android/binder.h>)
#include <linux/android/binder.h>
#elif __has_include(<linux/binder.h>)
#include <linux/binder.h>
#else
#error "binder UAPI header not found; install linux-headers or libc6-dev"
#endif
#include <stdio.h>
int main(void) {
    printf("BINDER13_ABI WRITE_READ=0x%lx VERSION=0x%lx SETCTX=0x%lx "
           "SETCTX_EXT=0x%lx TRANSACTION=0x%lx REPLY=0x%lx BR_DEAD_BINDER=0x%lx\n",
           (unsigned long)BINDER_WRITE_READ, (unsigned long)BINDER_VERSION,
           (unsigned long)BINDER_SET_CONTEXT_MGR,
           (unsigned long)BINDER_SET_CONTEXT_MGR_EXT,
           (unsigned long)BC_TRANSACTION, (unsigned long)BR_REPLY,
           (unsigned long)BR_DEAD_BINDER);
    printf("BINDER13_ABI_SIZES wwr=%zu txn=%zu fbo=%zu ver=%zu\n",
           sizeof(struct binder_write_read), sizeof(struct binder_transaction_data),
           sizeof(struct flat_binder_object), sizeof(struct binder_version));
    return 0;
}
