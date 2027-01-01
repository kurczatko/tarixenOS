.section .text
.code32
.extern ne2000_irq_handler
.global ne2000_irq_entry

ne2000_irq_entry:
    pushal
    pushl %ds
    pushl %es
    pushl %fs
    pushl %gs
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs
    cld
    call ne2000_irq_handler
    popl %gs
    popl %fs
    popl %es
    popl %ds
    popal
    iret