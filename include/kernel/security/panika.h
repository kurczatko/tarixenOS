#ifndef PANIKA_H
#define PANIKA_H

#include <include/printf/types.h>

typedef struct {
    uint32_t eax;
    uint32_t ebx;
    uint32_t ecx;
    uint32_t edx;
    uint32_t esi;
    uint32_t edi;
    uint32_t ebp;
    uint32_t esp;
    uint32_t eip;
    uint32_t eflags;
    uint32_t cs;
    uint32_t ds;
    uint32_t es;
    uint32_t fs;
    uint32_t gs;
    uint32_t ss;
    uint32_t cr0;
    uint32_t cr2;
    uint32_t cr3;
    uint32_t numer_wyjatku;
    uint32_t kod_bledu;
    uint8_t  ma_wyjatek;
} panika_rejestry_t;

void panika(const char *powod);
void panika_z_rejestrami(const char *powod, const panika_rejestry_t *rejestry);

#endif
