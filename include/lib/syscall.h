#ifndef LIBC_SYSCALL_H
#define LIBC_SYSCALL_H
#include <lib/types.h>

#define SYSCALL_TAPETA_ZMIEN 0
#define SYSCALL_TAPETA_POBIERZ 1
#define SYSCALL_EKRAN_CZYSC 2
#define SYSCALL_EKRAN_PIKSEL 3
#define SYSCALL_EKRAN_PROSTOKAT 4
#define SYSCALL_TEKST_RYSUJ 5
#define SYSCALL_OKNO_STWORZ 6
#define SYSCALL_OKNO_RYSUJ 7
#define SYSCALL_MYSZ_POZYCJA 8
#define SYSCALL_DRUKUJ 9
#define SYSCALL_WRITE_CONSOLE 20
#define SYSCALL_EXIT 21
#define SYSCALL_BRK 22
#define SYSCALL_OPEN 23
#define SYSCALL_READ 24
#define SYSCALL_CLOSE 25
#define SYSCALL_WRITE_FILE 26

#define SYSCALL_PROCES_STWORZ 27
#define SYSCALL_PROCES_ZAKONCZ 28
#define SYSCALL_PROCES_YIELD 29
#define SYSCALL_PROCES_POBIERZ_PID 30

#define SYSCALL_FS_LIST 31
#define SYSCALL_FS_CD 32
#define SYSCALL_FS_PWD 33
#define SYSCALL_FS_RESET_DIR 34
#define SYSCALL_OKNO_ZAMKNIJ 35
#define SYSCALL_OKNO_PIKSEL 36
#define SYSCALL_OKNO_PROSTOKAT 37
#define SYSCALL_OKNO_TEKST 38
#define SYSCALL_OKNO_KLIK 39
#define SYSCALL_OKNO_RUCH 40
#define SYSCALL_KLAWIATURA_GETCHAR 41
#define SYSCALL_PROCES_URUCHOM_ELF 42
#define SYSCALL_OKNO_POBIERZ_STAN 44

#define SYSCALL_TIMER_TICKS 45
#define SYSCALL_CLOCK_GET 46
#define SYSCALL_MOUSE_BUTTONS 47
#define SYSCALL_MOUSE_LEFT 48
#define SYSCALL_KEYBOARD_CTRL 49
#define SYSCALL_KEYBOARD_ALT 50
#define SYSCALL_KEYBOARD_SHIFT 51
#define SYSCALL_KEYBOARD_WINDOWS 52
#define SYSCALL_KEYBOARD_DISCARD 53
#define SYSCALL_SCREEN_SIZE 54
#define SYSCALL_OKNO_MINIMALIZUJ 55
#define SYSCALL_OKNO_RESTORE 56
#define SYSCALL_OKNO_MAXIMALIZUJ 57
#define SYSCALL_OKNO_CZY_AKTYWNE 58
#define SYSCALL_OKNO_USTAW_AKTYWNE 59
#define SYSCALL_PROCESS_SLEEP 60
#define SYSCALL_PROCESS_STATS 61
#define SYSCALL_PROCESS_SET_PRIORITY 62
#define SYSCALL_FS_SIZE 63
#define SYSCALL_FS_CREATE_FILE 64
#define SYSCALL_FS_CREATE_DIR 65
#define SYSCALL_FS_DELETE 66
#define SYSCALL_FS_WRITE 67
#define SYSCALL_RANDOM 68
#define SYSCALL_RANDOM_BYTES 69
#define SYSCALL_SCREEN_REFRESH 70
#define SYSCALL_OKNO_GEOMETRIA 71

static inline uint32_t syscall0(uint32_t num) {
    uint32_t ret;
    __asm__ volatile ("int $0x80" : "=a"(ret) : "a"(num) : "memory");
    return ret;
}

static inline uint32_t syscall1(uint32_t num, uint32_t arg1) {
    uint32_t ret;
    __asm__ volatile ("int $0x80" : "=a"(ret) : "a"(num), "b"(arg1) : "memory");
    return ret;
}

static inline uint32_t syscall2(uint32_t num, uint32_t arg1, uint32_t arg2) {
    uint32_t ret;
    __asm__ volatile ("int $0x80" : "=a"(ret) : "a"(num), "b"(arg1), "c"(arg2) : "memory");
    return ret;
}

static inline uint32_t syscall3(uint32_t num, uint32_t arg1, uint32_t arg2, uint32_t arg3) {
    uint32_t ret;
    __asm__ volatile ("int $0x80" : "=a"(ret) : "a"(num), "b"(arg1), "c"(arg2), "d"(arg3) : "memory");
    return ret;
}

static inline uint32_t syscall4(uint32_t num, uint32_t arg1, uint32_t arg2, uint32_t arg3, uint32_t arg4) {
    uint32_t ret;
    __asm__ volatile ("int $0x80" : "=a"(ret) : "a"(num), "b"(arg1), "c"(arg2), "d"(arg3), "S"(arg4) : "memory");
    return ret;
}

static inline uint32_t syscall5(uint32_t num, uint32_t arg1, uint32_t arg2, uint32_t arg3, uint32_t arg4, uint32_t arg5) {
    uint32_t ret;
    __asm__ volatile ("int $0x80" : "=a"(ret) : "a"(num), "b"(arg1), "c"(arg2), "d"(arg3), "S"(arg4), "D"(arg5) : "memory");
    return ret;
}

// Aliases for backward compatibility
static inline uint32_t libc_syscall(uint32_t n, uint32_t a1, uint32_t a2, uint32_t a3) {
    return syscall3(n, a1, a2, a3);
}

static inline uint32_t libc_syscall3(uint32_t n, uint32_t a1, uint32_t a2, uint32_t a3) {
    return syscall3(n, a1, a2, a3);
}

static inline uint32_t libc_syscall4(uint32_t n, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4) {
    return syscall4(n, a1, a2, a3, a4);
}

static inline uint32_t libc_syscall5(uint32_t n, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4, uint32_t a5) {
    return syscall5(n, a1, a2, a3, a4, a5);
}

static inline char klawiatura_getchar(int *ctrl) {
    uint32_t ret = syscall1(SYSCALL_KLAWIATURA_GETCHAR, 0);
    if (ctrl) *ctrl = (ret >> 8) & 0xFF;
    return (char)(ret & 0xFF);
}

static inline int proces_uruchom_elf(const char *path) {
    return (int)syscall1(SYSCALL_PROCES_URUCHOM_ELF, (uint32_t)path);
}

static inline int proces_zaladuj_elf(const char *path) {
    return (int)syscall1(SYSCALL_PROCES_URUCHOM_ELF, (uint32_t)path);
}

static inline void proces_yield(void) {
    syscall0(SYSCALL_PROCES_YIELD);
}

#endif
