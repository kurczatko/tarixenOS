/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#include <stdint.h>
#include <kernel/sys/zasilanie.h>

static inline void zas_outb(uint16_t port, uint8_t v)
{
    __asm__ volatile("outb %0, %1" : : "a"(v), "Nd"(port));
}

static inline uint8_t zas_inb(uint16_t port)
{
    uint8_t v;
    __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

void system_restartuj(void)
{
    struct {
        uint16_t limit;
        uint32_t base;
    } __attribute__((packed)) pusta_idt = {0, 0};

    __asm__ volatile("cli" : : : "memory");

    /* czekaj, az kontroler klawiatury oproznia bufor wejsciowy */
    for (int i = 0; i < 100000; i++) {
        if (!(zas_inb(0x64) & 2)) break;
    }

    zas_outb(0x64, 0xFE);                 /* reset przez kontroler klawiatury */
    for (volatile int i = 0; i < 1000000; i++) { }

    /* awaryjnie: pusta IDT i breakpoint = triple fault */
    __asm__ volatile("lidt %0; int3" : : "m"(pusta_idt));
    for (;;) __asm__ volatile("hlt");
}