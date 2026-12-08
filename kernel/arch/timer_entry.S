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