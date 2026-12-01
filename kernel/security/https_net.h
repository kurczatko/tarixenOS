#ifndef HTTPS_NET_H
#define HTTPS_NET_H

#include <include/printf/types.h>

int https_net_get(const char *host, uint16_t port, const char *path, char *response, uint32_t capacity);
const char *https_net_error_string(int error);

#endif
