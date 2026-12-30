// Independent guest resolver client. No guest Binder or Twoyi transport.
#pragma once
#include <netdb.h>
int container_getaddrinfo(const char *, const char *, const struct addrinfo *, struct addrinfo **);
void container_freeaddrinfo(struct addrinfo *);
