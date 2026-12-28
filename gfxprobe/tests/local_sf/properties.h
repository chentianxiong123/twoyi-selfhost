#pragma once
#include <stdbool.h>

// The system slice uses a single shared Bionic property area. One writer only.
#define GUEST_AREA_SIZE (128 * 1024)
void *guest_properties_open(int dir);
bool guest_property_request(void *mapping, int socket, unsigned *ready);
