/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#include <kernel/security/panika.h>
#include <include/printf/kprint.h>

static void formatuj_hex(char *buf, uint32_t wartosc, int cyfry)
{
    static const char hex[] = "0123456789ABCDEF";
    buf[0] = '0';
    buf[1] = 'x';
    for (int i = 0; i < cyfry; i++) {
        uint32_t przesuniecie = (uint32_t)((cyfry - 1 - i) * 4);
        buf[2 + i] = hex[(wartosc >> przesuniecie) & 0xF];
    }
    buf[2 + cyfry] = '\0';
}

static void wypisz_rejestr32(const char *nazwa, uint32_t wartosc)
{
    char buf[11];
    formatuj_hex(buf, wartosc, 8);
    kprint("%s=%s", nazwa, buf);
}

static void wypisz_rejestr16(const char *nazwa, uint32_t wartosc)
{
    char buf[7];
    formatuj_hex(buf, wartosc & 0xFFFFu, 4);
    kprint("%s=%s", nazwa, buf);
}

static void wypisz_rejestry(const panika_rejestry_t *r)
{
    if (!r) return;

    if (r->ma_wyjatek) {
        char err_buf[11];
        formatuj_hex(err_buf, r->kod_bledu, 8);
        kprint(" wyjatek: %d  kod bledu: %s\n", (int)r->numer_wyjatku, err_buf);
    }

    kprint(" ");
    wypisz_rejestr32("EAX", r->eax); kprint(" ");
    wypisz_rejestr32("EBX", r->ebx); kprint(" ");
    wypisz_rejestr32("ECX", r->ecx); kprint(" ");
    wypisz_rejestr32("EDX", r->edx); kprint("\n");

    kprint(" ");
    wypisz_rejestr32("ESI", r->esi); kprint(" ");
    wypisz_rejestr32("EDI", r->edi); kprint(" ");
    wypisz_rejestr32("EBP", r->ebp); kprint(" ");
    wypisz_rejestr32("ESP", r->esp); kprint("\n");

    kprint(" ");
    wypisz_rejestr32("EIP", r->eip); kprint(" ");
    wypisz_rejestr32("EFLAGS", r->eflags); kprint("\n");

    kprint(" ");
    wypisz_rejestr16("CS", r->cs); kprint(" ");
    wypisz_rejestr16("DS", r->ds); kprint(" ");
    wypisz_rejestr16("ES", r->es); kprint(" ");
    wypisz_rejestr16("FS", r->fs); kprint(" ");
    wypisz_rejestr16("GS", r->gs); kprint(" ");
    wypisz_rejestr16("SS", r->ss); kprint("\n");

    kprint(" ");
    wypisz_rejestr32("CR0", r->cr0); kprint(" ");
    wypisz_rejestr32("CR2", r->cr2); kprint(" ");
    wypisz_rejestr32("CR3", r->cr3); kprint("\n");
}

void panika_z_rejestrami(const char *powod, const panika_rejestry_t *rejestry)
{
    __asm__ __volatile__ ("cli");
    kprint(" !!!!!!!!!!!!!!!!!!!\n");
    kprint(" system sie popsul\n");
    kprint(" %s\n", powod ? powod : "this is the end");
    kprint(" ==================\n");
    if (rejestry) {
        wypisz_rejestry(rejestry);
        kprint(" ==================\n");
    }
    kprint(" jesli system sie popsul bo uzyles do tego komendy to ok\n");
    kprint(" jesli samo to wyslij to (skarge) na kurczatkojestslodkie@gmail.com\n");
    for(;;) { /*200 IQ pętla ktorej nie powstydzilby sie nawet einstein*/
        __asm__ __volatile__ ("hlt");
    }
}

void panika(const char *powod)
{
    panika_rejestry_t r;

    __asm__ __volatile__ (
        "movl %%eax, %0\n\t"
        "movl %%ebx, %1\n\t"
        "movl %%ecx, %2\n\t"
        "movl %%edx, %3\n\t"
        "movl %%esi, %4\n\t"
        "movl %%edi, %5\n\t"
        "movl %%ebp, %6\n\t"
        "movl %%esp, %7\n\t"
        : "=m"(r.eax), "=m"(r.ebx), "=m"(r.ecx), "=m"(r.edx),
          "=m"(r.esi), "=m"(r.edi), "=m"(r.ebp), "=m"(r.esp)
        :
        : "memory"
    );

    __asm__ __volatile__ (
        "pushfl\n\t"
        "popl %0\n\t"
        "call 1f\n\t"
        "1: popl %1\n\t"
        : "=r"(r.eflags), "=r"(r.eip)
    );

    uint16_t cs = 0, ds = 0, es = 0, fs = 0, gs = 0, ss = 0;
    __asm__ __volatile__ ("movw %%cs, %0" : "=r"(cs));
    __asm__ __volatile__ ("movw %%ds, %0" : "=r"(ds));
    __asm__ __volatile__ ("movw %%es, %0" : "=r"(es));
    __asm__ __volatile__ ("movw %%fs, %0" : "=r"(fs));
    __asm__ __volatile__ ("movw %%gs, %0" : "=r"(gs));
    __asm__ __volatile__ ("movw %%ss, %0" : "=r"(ss));
    r.cs = cs;
    r.ds = ds;
    r.es = es;
    r.fs = fs;
    r.gs = gs;
    r.ss = ss;

    __asm__ __volatile__ ("movl %%cr0, %0" : "=r"(r.cr0));
    __asm__ __volatile__ ("movl %%cr2, %0" : "=r"(r.cr2));
    __asm__ __volatile__ ("movl %%cr3, %0" : "=r"(r.cr3));

    r.numer_wyjatku = 0;
    r.kod_bledu = 0;
    r.ma_wyjatek = 0;

    panika_z_rejestrami(powod, &r);
}
