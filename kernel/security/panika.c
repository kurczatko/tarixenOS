/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#include <kernel/security/panika.h>
#include <include/printf/kprint.h>

void panika(const char *powod)
{
    kprint(" !!!!!!!!!!!!!!!!!!!\n");
    kprint(" system sie popsul\n");
    kprint(" %s\n", powod ? powod : "this is the end");
    kprint(" ==================\n");
    kprint(" jesli system sie popsul bo uzyles do tego komendy to ok\n");
    kprint(" jesli samo to wyslij to (skarge) na kurczatkojestslodkie@gmail.com\n");
    __asm__ __volatile__ ("cli");
    for(;;) { /*200 IQ pętla ktorej nie powstydzilby sie nawet einstein*/
        __asm__ __volatile__ ("hlt");
    }
}