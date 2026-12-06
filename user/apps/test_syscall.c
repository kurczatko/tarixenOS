#include <lib/syscall.h>

static void pokaz_blad(const char *message)
{
    syscall4(SYSCALL_TEKST_RYSUJ, 20U, 48U, (uint32_t)message, 0x00FF0000U);
    syscall1(SYSCALL_DRUKUJ, (uint32_t)message);
    syscall0(SYSCALL_EXIT);
    for (;;) syscall0(SYSCALL_PROCES_YIELD);
}

int main(void)
{
    static const char title[] = "test";
    static const char create_error[] = "TEST ELF: nie udalo sie utworzyc okna";
    static const char draw_error[] = "TEST ELF: okno zostalo zamkniete lub utracone";
    uint32_t handle = syscall5(SYSCALL_OKNO_STWORZ,
                               120U, 100U, 480U, 260U, (uint32_t)title);

    if (handle == 0xFFFFFFFFU) pokaz_blad(create_error);

    uint32_t state[5];
    while (syscall5(SYSCALL_OKNO_POBIERZ_STAN, handle,
                    (uint32_t)state, 0, 0, 0) != 0xFFFFFFFFU) {
        if (syscall1(SYSCALL_OKNO_RYSUJ, handle) == 0xFFFFFFFFU)
            pokaz_blad(draw_error);
        syscall0(SYSCALL_PROCES_YIELD);
    }

    syscall0(SYSCALL_EXIT);
    for (;;) syscall0(SYSCALL_PROCES_YIELD);
}
