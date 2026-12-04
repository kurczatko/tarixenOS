#ifndef RANDOM_H
#define RANDOM_H

#include <include/printf/types.h>

uint32_t random(void);
int random_secure_bytes(uint8_t *output, uint32_t length);

#endif