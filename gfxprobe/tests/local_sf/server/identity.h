#pragma once
#include "../identities.h"
#include <jni.h>
bool initGuestIdentity(JNIEnv *, jint uid);
GuestIdentities *guestIdentities(bool writable);
