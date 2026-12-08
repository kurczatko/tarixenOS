/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#include <lib/stddef.h>
#include <kernel/core/proces.h>

extern struct proces *current_process;

/* Ramka syscalla: eax jest w slocie 10 (offset 40 / 4). Patrz syscall_entry.S. */
#define RAMKA_SLOT_EAX 10

/* Wolane z asm na poczatku syscalla. Zapisuje wskaznik ramki w procesie
 * wywolujacym i zwraca ten proces (do wpisania wyniku na koncu). */
struct proces *syscall_wejscie(uint32_t *ramka)
{
    struct proces *p = current_process;
    if (p) p->regs.esp = (uint32_t)ramka;
    return p;
}

/* Wolane z asm po handlerze. Wynik idzie do ramki wywolujacego, nawet
 * jesli w miedzyczasie zmienil sie current_process (yield / exit). */
void syscall_wyjscie(struct proces *wywolujacy, uint32_t wynik)
{
    if (!wywolujacy || wywolujacy->regs.esp == 0) return;
    ((uint32_t *)wywolujacy->regs.esp)[RAMKA_SLOT_EAX] = wynik;
}

/* Sprawdzenie zalozen asm: regs na poczatku, page_directory pod offsetem 72. */
_Static_assert(offsetof(struct proces, regs) == 0, "asm zaklada regs na poczatku procesu");
_Static_assert(offsetof(struct proces, page_directory) == 72, "zmien offset 72 w syscall_entry.S");