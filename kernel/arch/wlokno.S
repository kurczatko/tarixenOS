/* void wlokno_przelacz(void **zapisz_esp, void *nowy_esp) */
.section .text
.code32
.global wlokno_przelacz

wlokno_przelacz:
    pushl %ebp
    pushl %ebx
    pushl %esi
    pushl %edi
    movl 20(%esp), %eax
    movl 24(%esp), %edx
    movl %esp, (%eax)
    movl %edx, %esp
    popl %edi
    popl %esi
    popl %ebx
    popl %ebp
    ret