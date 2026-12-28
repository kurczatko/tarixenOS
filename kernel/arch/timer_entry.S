/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

.section .text
.code32
.extern timer_handler
.extern proces_bootstrap_bind
.extern current_process
.extern kontekst_przywroc
.global timer_entry

timer_entry:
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

    /* zapisz esp przerwanego procesu; reszta stanu jest juz na stosie */
    movl current_process, %edx
    testl %edx, %edx
    jz 1f
    movl %esp, (%edx)                /* regs.esp */
1:
    cmpl $0, current_process
    jne 3f
    pushl %esp
    call proces_bootstrap_bind
    addl $4, %esp
3:
    call timer_handler               /* moze zmienic current_process */

    movb $0x20, %al
    outb %al, $0x20                  /* EOI */

    jmp kontekst_przywroc

.extern schedule_cpu_wrapper
.global kontekst_przelacz_recznie

/* Wywolywane z C (yield, sleep, block, exit).
 * Buduje na stosie ramke identyczna jak przerwanie + 11 pushy,
 * zapisuje ESP do current_process->regs.esp, wywoluje scheduler
 * i skacze do kontekst_przywroc. */
kontekst_przelacz_recznie:
    /* Najpierw zamieniamy stos tak, jakby przyszlo przerwanie:
     * na stosie mamy teraz [ret_addr], a chcemy miec [eip, cs, eflags] dla iret */
    popl %eax                        /* adres powrotu do funkcji C */
    pushfl                           /* eflags */
    pushl $0x08                      /* cs (GDT_RING0_CODE) */
    pushl %eax                       /* eip */

    /* Teraz te same 11 pushy co w timer_entry */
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

    /* Zapisz ESP bieżącego procesu do current_process->regs.esp */
    movl current_process, %edx
    testl %edx, %edx
    jz 1f
    movl %esp, (%edx)
1:
    call schedule_cpu_wrapper
    jmp kontekst_przywroc
