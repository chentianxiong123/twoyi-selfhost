#ifndef AGENT_GUEST_BROKER_CLIENT_H
#define AGENT_GUEST_BROKER_CLIENT_H

#include <stddef.h>
#include <stdint.h>

int gb_connect(const char *socket_path);
int gb_register(int fd, const char *service_name);
int gb_lookup(int fd, const char *service_name, int32_t *handle);
int gb_call(int fd, int32_t handle, const void *data, uint32_t data_len,
            void *reply, uint32_t reply_capacity, uint32_t *reply_len);
int gb_serve_once(int fd, int (*handler)(const void *, uint32_t, void *,
                                         uint32_t, uint32_t *),
                  void *reply, uint32_t reply_capacity);

#endif
