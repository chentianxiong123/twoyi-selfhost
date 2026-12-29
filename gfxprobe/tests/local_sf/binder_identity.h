// Credentials for the app-private compatibility Binder driver only.
#pragma once
#include "identities.h"

bool binder_identity_init();
int binder_guest_uid(pid_t pid, int fallback);
