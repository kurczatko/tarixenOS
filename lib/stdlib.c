/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#include <lib/stdlib.h>
#include <lib/syscall.h>
#include <stdint.h>

struct malloc_block {
    uint32_t size;
    struct malloc_block *next;
};

static uint32_t heap_ptr;
static struct malloc_block *free_blocks;
static uint32_t rand_state = 1;

void *malloc(size_t size) {
    if (size == 0) size = 1;
    if (size > 0xFFFFFFF0U) return 0;
    size = (size + 7U) & ~7U;

    struct malloc_block **link = &free_blocks;
    while (*link) {
        if ((*link)->size >= size) {
            struct malloc_block *block = *link;
            *link = block->next;
            return block + 1;
        }
        link = &(*link)->next;
    }

    if (!heap_ptr) {
        heap_ptr = libc_syscall(SYSCALL_BRK, 0, 0, 0);
        if (heap_ptr == 0xFFFFFFFFU || heap_ptr == 0) return 0;
    }
    uint32_t old = heap_ptr;
    uint32_t total = (uint32_t)size + sizeof(struct malloc_block);
    uint32_t np = old + total;
    if (np < old || libc_syscall(SYSCALL_BRK, np, 0, 0) != np) return 0;
    heap_ptr = np;
    struct malloc_block *block = (struct malloc_block *)old;
    block->size = (uint32_t)size;
    block->next = 0;
    return block + 1;
}

void free(void *p) {
    if (!p) return;
    struct malloc_block *block = (struct malloc_block *)p - 1;
    block->next = free_blocks;
    free_blocks = block;
}
void exit(int code) { libc_syscall(SYSCALL_EXIT, (uint32_t)code, 0, 0); for (;;) { __asm__ volatile ("hlt"); } }
int atoi(const char *s) { int v = 0, neg = 0; while (*s == ' ' || *s == '\t') s++; if (*s == '-') { neg = 1; s++; } while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); s++; } return neg ? -v : v; }
unsigned int rand(void) { rand_state = rand_state * 1103515245u + 12345u; return (rand_state >> 16) & 0x7FFF; }
void srand(unsigned int seed) { rand_state = seed; }
