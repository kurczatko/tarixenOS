/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#include <kernel/security/panika.h>
#include <include/printf/kprint.h>

/* ====================================================================
 * Trampolina: tryb chroniony -> rzeczywisty -> int 10h (tryb 3) -> powrot.
 * BIOS karty sam ustawia 80x25 i laduje czcionke.
 * Kod jest kopiowany pod 0x8000 (po starcie to juz wolna pamiec po stage2),
 * dlatego wszystkie adresy licza sie wzgledem 0x8000.
 * ==================================================================== */
#define TRAMP_ADRES 0x8000u

__asm__ (
    ".pushsection .text\n"
    ".code32\n"
    "panika_tramp_start:\n"
    "    pushal\n"
    "    pushfl\n"
    "    cli\n"
    "    movl %esp, 0x8000 + tramp_esp - panika_tramp_start\n"
    "    sidt 0x8000 + tramp_idtr_stare - panika_tramp_start\n"
    "    lgdt 0x8000 + tramp_gdtr - panika_tramp_start\n"
    "    ljmp $0x18, $(0x8000 + tramp_pm16 - panika_tramp_start)\n"

    ".code16\n"
    "tramp_pm16:\n"                 /* 16-bitowy tryb chroniony */
    "    movw $0x20, %ax\n"
    "    movw %ax, %ds\n"
    "    movw %ax, %es\n"
    "    movw %ax, %fs\n"
    "    movw %ax, %gs\n"
    "    movw %ax, %ss\n"
    "    lidtl 0x8000 + tramp_idtr_bios - panika_tramp_start\n"
    "    movl %cr0, %eax\n"
    "    andl $0x7FFFFFFE, %eax\n"  /* PE=0, PG=0 */
    "    movl %eax, %cr0\n"
    "    ljmp $0x0000, $(0x8000 + tramp_rm - panika_tramp_start)\n"

    "tramp_rm:\n"                   /* tryb rzeczywisty */
    "    xorw %ax, %ax\n"
    "    movw %ax, %ds\n"
    "    movw %ax, %es\n"
    "    movw %ax, %fs\n"
    "    movw %ax, %gs\n"
    "    movw %ax, %ss\n"
    "    movw $0x7000, %sp\n"
    "    sti\n"
    "    movw $0x0003, %ax\n"       /* tryb tekstowy 80x25 */
    "    int $0x10\n"
    "    cli\n"
    "    xorw %ax, %ax\n"
    "    movw %ax, %ds\n"
    "    lgdtl 0x8000 + tramp_gdtr - panika_tramp_start\n"
    "    movl %cr0, %eax\n"
    "    orl $1, %eax\n"
    "    movl %eax, %cr0\n"
    "    ljmpl $0x08, $(0x8000 + tramp_pm32 - panika_tramp_start)\n"

    ".code32\n"
    "tramp_pm32:\n"
    "    movw $0x10, %ax\n"
    "    movw %ax, %ds\n"
    "    movw %ax, %es\n"
    "    movw %ax, %fs\n"
    "    movw %ax, %gs\n"
    "    movw %ax, %ss\n"
    "    movl 0x8000 + tramp_esp - panika_tramp_start, %esp\n"
    "    lidt 0x8000 + tramp_idtr_stare - panika_tramp_start\n"
    "    popfl\n"
    "    popal\n"
    "    ret\n"

    ".balign 8\n"
    "tramp_gdt:\n"
    "    .quad 0x0000000000000000\n"
    "    .quad 0x00CF9A000000FFFF\n"    /* 0x08 kod 32 */
    "    .quad 0x00CF92000000FFFF\n"    /* 0x10 dane 32 */
    "    .quad 0x00009A000000FFFF\n"    /* 0x18 kod 16 */
    "    .quad 0x000092000000FFFF\n"    /* 0x20 dane 16 */
    "tramp_gdtr:\n"
    "    .word 39\n"
    "    .long 0x8000 + tramp_gdt - panika_tramp_start\n"
    "tramp_idtr_bios:\n"
    "    .word 0x3FF\n"
    "    .long 0\n"
    "tramp_idtr_stare:\n"
    "    .word 0\n"
    "    .long 0\n"
    "tramp_esp:\n"
    "    .long 0\n"
    "panika_tramp_end:\n"
    ".popsection\n"
);

extern const uint8_t panika_tramp_start[];
extern const uint8_t panika_tramp_end[];

static inline void port_zapisz(uint16_t port, uint8_t wartosc)
{
    __asm__ __volatile__ ("outb %0, %1" : : "a"(wartosc), "Nd"(port));
}

/* PIC z powrotem na wektory BIOS-u (0x08 / 0x70), dziala tylko zegar (IRQ0) */
static void pic_jak_w_biosie(void)
{
    port_zapisz(0x20, 0x11); port_zapisz(0xA0, 0x11);
    port_zapisz(0x21, 0x08); port_zapisz(0xA1, 0x70);
    port_zapisz(0x21, 0x04); port_zapisz(0xA1, 0x02);
    port_zapisz(0x21, 0x01); port_zapisz(0xA1, 0x01);
    port_zapisz(0x21, 0xFE); port_zapisz(0xA1, 0xFF);
}

/* czy wektor int 10h nadal wskazuje w obszar ROM (nikt nie zamazal IVT) */
static int bios_video_sprawny(void)
{
    uint32_t wektor;
    __asm__ __volatile__ ("movl (%1), %0" : "=r"(wektor) : "r"(0x40u));
    uint32_t adres = ((wektor >> 16) << 4) + (wektor & 0xFFFFu);
    return adres >= 0xC0000u && adres < 0x100000u;
}

static int przelacz_na_tekst_vga(void)
{
    uint32_t cr0;

    /* wylacz stronicowanie*/
    __asm__ __volatile__ ("movl %%cr0, %0" : "=r"(cr0));
    cr0 &= 0x7FFFFFFFu;
    __asm__ __volatile__ ("movl %0, %%cr0" : : "r"(cr0) : "memory");

    if (!bios_video_sprawny()) return 0;

    volatile uint8_t *cel = (volatile uint8_t *)TRAMP_ADRES;
    uint32_t rozmiar = (uint32_t)(panika_tramp_end - panika_tramp_start);
    for (uint32_t i = 0; i < rozmiar; i++) cel[i] = panika_tramp_start[i];

    pic_jak_w_biosie();
    __asm__ __volatile__ ("call *%0" : : "r"(TRAMP_ADRES) : "memory", "cc");
    return 1;
}

/* ====================================================================
 * Wypisywanie w trybie tekstowym (bufor 0xB8000)
 * ==================================================================== */
#define VGA_KOLUMNY 80
#define VGA_WIERSZE 25
#define VGA_KOLOR   0x4F    /* bialy na czerwonym */

static int vga_x;
static int vga_y;

static void vga_komorka(int pozycja, char znak)
{
    volatile uint16_t *vga = (volatile uint16_t *)0xB8000;
    vga[pozycja] = (uint16_t)((VGA_KOLOR << 8) | (uint8_t)znak);
}

static void vga_wyczysc(void)
{
    for (int i = 0; i < VGA_KOLUMNY * VGA_WIERSZE; i++) vga_komorka(i, ' ');
    vga_x = 0;
    vga_y = 0;
    /* ukryj migajacy kursor */
    port_zapisz(0x3D4, 0x0A);
    port_zapisz(0x3D5, 0x20);
}

static void vga_pisz(const char *s)
{
    for (; *s; s++) {
        if (*s != '\n') {
            if (vga_y < VGA_WIERSZE) vga_komorka(vga_y * VGA_KOLUMNY + vga_x, *s);
            vga_x++;
        }
        if (*s == '\n' || vga_x >= VGA_KOLUMNY) {
            vga_x = 0;
            vga_y++;
        }
    }
}

static void szeregowy_pisz(const char *s)
{
    kprint("%s", s);
}

/* ====================================================================
 * Raport: jedna tresc, dwa wyjscia
 * ==================================================================== */
typedef void (*wyjscie_t)(const char *);

static void wypisz_hex(wyjscie_t out, uint32_t wartosc, int cyfry)
{
    static const char hex[] = "0123456789ABCDEF";
    char buf[11];
    buf[0] = '0';
    buf[1] = 'x';
    for (int i = 0; i < cyfry; i++)
        buf[2 + i] = hex[(wartosc >> ((cyfry - 1 - i) * 4)) & 0xF];
    buf[2 + cyfry] = '\0';
    out(buf);
}

static void wypisz_dec(wyjscie_t out, uint32_t wartosc)
{
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    do {
        buf[--i] = (char)('0' + wartosc % 10);
        wartosc /= 10;
    } while (wartosc);
    out(&buf[i]);
}

static void wypisz_rejestr(wyjscie_t out, const char *nazwa, uint32_t wartosc, int cyfry)
{
    out(" ");
    out(nazwa);
    out("=");
    wypisz_hex(out, wartosc, cyfry);
}

static void wypisz_rejestry(wyjscie_t out, const panika_rejestry_t *r)
{
    if (r->ma_wyjatek) {
        out(" wyjatek: ");
        wypisz_dec(out, (uint32_t)r->numer_wyjatku);
        out("  kod bledu: ");
        wypisz_hex(out, r->kod_bledu, 8);
        out("\n");
    }

    wypisz_rejestr(out, "EAX", r->eax, 8);
    wypisz_rejestr(out, "EBX", r->ebx, 8);
    wypisz_rejestr(out, "ECX", r->ecx, 8);
    wypisz_rejestr(out, "EDX", r->edx, 8);
    out("\n");

    wypisz_rejestr(out, "ESI", r->esi, 8);
    wypisz_rejestr(out, "EDI", r->edi, 8);
    wypisz_rejestr(out, "EBP", r->ebp, 8);
    wypisz_rejestr(out, "ESP", r->esp, 8);
    out("\n");

    wypisz_rejestr(out, "EIP", r->eip, 8);
    wypisz_rejestr(out, "EFLAGS", r->eflags, 8);
    out("\n");

    wypisz_rejestr(out, "CS", r->cs, 4);
    wypisz_rejestr(out, "DS", r->ds, 4);
    wypisz_rejestr(out, "ES", r->es, 4);
    wypisz_rejestr(out, "FS", r->fs, 4);
    wypisz_rejestr(out, "GS", r->gs, 4);
    wypisz_rejestr(out, "SS", r->ss, 4);
    out("\n");

    wypisz_rejestr(out, "CR0", r->cr0, 8);
    wypisz_rejestr(out, "CR2", r->cr2, 8);
    wypisz_rejestr(out, "CR3", r->cr3, 8);
    out("\n");
}

static void wypisz_raport(wyjscie_t out, const char *powod, const panika_rejestry_t *r)
{
    out(" !!!!!!!!!!!!!!!!!!!\n");
    out(" system sie popsul\n");
    out(" ");
    out(powod ? powod : "this is the end");
    out("\n ==================\n");
    if (r) {
        wypisz_rejestry(out, r);
        out(" ==================\n");
    }
    out(" jesli system sie popsul bo uzyles do tego komendy to ok\n");
    out(" jesli samo to wyslij to (skarge) na kurczatkojestslodkie@gmail.com\n");
}

static void zatrzymaj(void)
{
    for(;;) { /*200 IQ pętla ktorej nie powstydzilby sie nawet einstein*/
        __asm__ __volatile__ ("cli; hlt");
    }
}

void panika_z_rejestrami(const char *powod, const panika_rejestry_t *rejestry)
{
    static int juz_panikujemy;

    __asm__ __volatile__ ("cli");
    if (juz_panikujemy) zatrzymaj();   /* panika w panice */
    juz_panikujemy = 1;

    /* najpierw port szeregowy, bo przelaczanie ekranu moze sie nie udac */
    wypisz_raport(szeregowy_pisz, powod, rejestry);

    if (przelacz_na_tekst_vga()) {
        vga_wyczysc();
        wypisz_raport(vga_pisz, powod, rejestry);
    }

    zatrzymaj();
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