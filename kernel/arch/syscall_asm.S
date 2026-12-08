/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

.section .text
.code32
.global syscall_asm_handler
.global kontekst_przywroc
.global userspace_uruchom
.extern biezace_rejestry
.extern syscall_handler
.extern syscall_wejscie
.extern syscall_wyjscie
.extern current_process

/* Uklad ramki po 11 pushach (esp wskazuje na gs):
 *   +0 gs  +4 fs  +8 es  +12 ds  +16 ebp  +20 edi  +24 esi
 *   +28 edx  +32 ecx  +36 ebx  +40 eax
 * Ta sama ramka jest uzywana przez timer_entry i przez przywracanie. */

syscall_asm_handler:
    pushl %eax
    pushl %ebx
    pushl %ecx
    pushl %edx
    pushl %esi
    pushl %edi
    pushl %ebp
    pushl %ds
    pushl %es
    pushl %fs
    pushl %gs

    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs

    /* argumenty dla syscall_handler: eax=numer, ebx, ecx, edx, esi, edi */
    movl 40(%esp), %eax
    movl %eax, biezace_rejestry + 0
    movl 36(%esp), %eax
    movl %eax, biezace_rejestry + 4
    movl 32(%esp), %eax
    movl %eax, biezace_rejestry + 8
    movl 28(%esp), %eax
    movl %eax, biezace_rejestry + 12
    movl 24(%esp), %eax
    movl %eax, biezace_rejestry + 16
    movl 20(%esp), %eax
    movl %eax, biezace_rejestry + 20

    /* zapisz ramke wywolujacego procesu (regs.esp), zwraca jego wskaznik */
    pushl %esp
    call syscall_wejscie
    addl $4, %esp
    movl %eax, %ebx                 /* ebx: callee-saved w cdecl, trzyma wywolujacego */

    call syscall_handler            /* moze zmienic current_process (yield, exit) */

    /* wynik trafia do ramki WYWOLUJACEGO, nie do biezacego procesu */
    pushl %eax
    pushl %ebx
    call syscall_wyjscie
    addl $8, %esp

    jmp kontekst_przywroc

/* Przywraca kontekst procesu biezacego (current_process). Wspolne dla
 * syscalla i timera. Zaklada, ze ramka procesu jest pod regs.esp. */
kontekst_przywroc:
    movl current_process, %edx
    testl %edx, %edx
    jz 2f

    /* regs.esp (offset 0) - stos jadra procesu z ramka */
    /* page_directory (offset 72) - musi zgadzac sie z proces.h (patrz static_assert) */
    movl 72(%edx), %eax
    movl %eax, %cr3
    movl (%edx), %esp

2:
    pop %gs
    pop %fs
    pop %es
    pop %ds
    pop %ebp
    pop %edi
    pop %esi
    pop %edx
    pop %ecx
    pop %ebx
    pop %eax
    iret

/* Pierwsze wejscie do procesu uzytkownika (ring 3).
 * Argumenty: eip, esp. Flagi 0x202 (IF=1), zeby zegar mogl wywlaszczyc proces. */
userspace_uruchom:
    movl 4(%esp), %ecx              /* eip */
    movl 8(%esp), %edx              /* esp uzytkownika */

    movw $0x23, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs

    pushl $0x23                     /* ss */
    pushl %edx                      /* esp */
    pushl $0x202                    /* eflags: IF=1 */
    pushl $0x1B                     /* cs */
    pushl %ecx                      /* eip */
    iret