/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#include <kernel/memory/paging.h>

#define PAGE_4MB          0x00000080    /* bit PS w PDE (wymaga CR4.PSE) */
#define CR4_PSE           0x00000010
/* od 3 GiB w gore leza urzadzenia PCI: framebuffer i rejestry MMIO */
#define MMIO_REGION_START 0xC0000000u

__attribute__((aligned(4096))) static uint32_t page_directory[1024];
__attribute__((aligned(4096))) static uint32_t page_table_low[1024];
__attribute__((aligned(4096))) static uint32_t page_table_low2[1024];
__attribute__((aligned(4096))) static uint32_t page_table_low3[1024];
__attribute__((aligned(4096))) static uint32_t page_table_low4[1024];
__attribute__((aligned(4096))) static uint32_t page_table_kernel[28][1024];
__attribute__((aligned(4096))) static uint32_t page_table_elf[5][1024];
__attribute__((aligned(4096))) static uint32_t page_table_fb[1024];
static int paging_enabled;

#define FRAME_ALLOC_START 0x00200000
#define FRAME_ALLOC_END   0x01000000
#define FRAME_ALLOC_COUNT ((FRAME_ALLOC_END - FRAME_ALLOC_START) / PAGE_SIZE)
static uint32_t frame_alloc_bits[(FRAME_ALLOC_COUNT + 31) / 32];

static inline int frame_alloc_test(uint32_t i) {
    return (frame_alloc_bits[i >> 5] >> (i & 31)) & 1U;
}
static inline void frame_alloc_set(uint32_t i) {
    frame_alloc_bits[i >> 5] |= (1U << (i & 31));
}
static inline void frame_alloc_clear(uint32_t i) {
    frame_alloc_bits[i >> 5] &= ~(1U << (i & 31));
}

void *paging_alloc_frame(void) {
    uint32_t i = 0;
    while (i < FRAME_ALLOC_COUNT) {
        if (!frame_alloc_test(i)) {
            frame_alloc_set(i);
            return (void *)(FRAME_ALLOC_START + i * PAGE_SIZE);
        }
        i++;
    }
    return 0;
}

void paging_free_frame(void *addr) {
    uint32_t a = (uint32_t)addr;
    if (a < FRAME_ALLOC_START || a >= FRAME_ALLOC_END) return;
    if ((a & (PAGE_SIZE - 1)) != 0) return;
    uint32_t i = (a - FRAME_ALLOC_START) / PAGE_SIZE;
    frame_alloc_clear(i);
}

int paging_map_identity_range(uint32_t addr, uint32_t size)
{
    if (!paging_enabled) return -1;
    if (size == 0) return 0;

    uint64_t end = (uint64_t)addr + size;
    if (end > 0x100000000ULL) return -1;

    uint64_t page = (uint64_t)addr & ~(uint64_t)(PAGE_SIZE - 1);
    uint64_t page_end = (end + PAGE_SIZE - 1) & ~(uint64_t)(PAGE_SIZE - 1);
    while (page < page_end) {
        uint32_t vaddr = (uint32_t)page;
        uint32_t pde_index = vaddr >> 22;
        uint32_t pte_index = (vaddr >> 12) & 0x3FFU;
        uint32_t pde = page_directory[pde_index];
        uint32_t *table;

        if ((pde & PAGE_PRESENT) && (pde & PAGE_4MB)) {
            /* juz zamapowane identycznosciowo strona 4 MiB */
            page = (page | 0x3FFFFFu) + 1;
            continue;
        }

        if (!(pde & PAGE_PRESENT)) {
            table = (uint32_t *)paging_alloc_frame();
            if (!table) return -1;
            for (uint32_t i = 0; i < 1024; i++) table[i] = 0;
            page_directory[pde_index] = (uint32_t)table | PAGE_PRESENT | PAGE_READWRITE;
        } else {
            table = (uint32_t *)(pde & ~(PAGE_SIZE - 1));
        }

        uint32_t pte = table[pte_index];
        if (pte & PAGE_PRESENT) {
            if ((pte & ~(PAGE_SIZE - 1)) != vaddr) return -1;
        } else {
            table[pte_index] = vaddr | PAGE_PRESENT | PAGE_READWRITE;
        }
        __asm__ volatile ("invlpg (%0)" :: "r"(vaddr) : "memory");
        page += PAGE_SIZE;
    }

    return 0;
}

void map_page(uint32_t *table, uint32_t vaddr, uint32_t paddr, uint32_t flags)
{
    table[(vaddr / PAGE_SIZE) & 0x3FF] = (paddr & ~(PAGE_SIZE - 1)) | flags;
}

void paging_init(void)
{
    for (int i = 0; i < 1024; i++) {
        page_directory[i] = 0;
        page_table_low[i] = 0;
        page_table_low2[i] = 0;
        page_table_low3[i] = 0;
        page_table_low4[i] = 0;
        for (int p = 0; p < 28; p++) page_table_kernel[p][i] = 0;
        for (int p = 0; p < 5; p++) page_table_elf[p][i] = 0;
        page_table_fb[i] = 0;
    }

    for (uint32_t addr = 0; addr < 4u * 1024u * 1024u; addr += PAGE_SIZE) {
        uint32_t flags = PAGE_PRESENT | PAGE_READWRITE;
        map_page(page_table_low, addr, addr, flags);
    }

    for (uint32_t addr = 4u * 1024u * 1024u; addr < 8u * 1024u * 1024u; addr += PAGE_SIZE) {
        map_page(page_table_low2, addr, addr, PAGE_PRESENT | PAGE_READWRITE);
    }

    for (uint32_t addr = 8u * 1024u * 1024u; addr < 12u * 1024u * 1024u; addr += PAGE_SIZE) {
        map_page(page_table_low3, addr, addr, PAGE_PRESENT | PAGE_READWRITE);
    }

    for (uint32_t addr = 12u * 1024u * 1024u; addr < 16u * 1024u * 1024u; addr += PAGE_SIZE) {
        map_page(page_table_low4, addr, addr, PAGE_PRESENT | PAGE_READWRITE);
    }

    for (uint32_t addr = 16u * 1024u * 1024u; addr < 128u * 1024u * 1024u; addr += PAGE_SIZE) {
        uint32_t table = (addr >> 22) - 4U;
        map_page(page_table_kernel[table], addr, addr, PAGE_PRESENT | PAGE_READWRITE);
    }

    page_directory[0] = ((uint32_t)page_table_low | PAGE_PRESENT | PAGE_READWRITE);
    page_directory[1] = ((uint32_t)page_table_low2 | PAGE_PRESENT | PAGE_READWRITE);
    page_directory[2] = ((uint32_t)page_table_low3 | PAGE_PRESENT | PAGE_READWRITE);
    page_directory[3] = ((uint32_t)page_table_low4 | PAGE_PRESENT | PAGE_READWRITE);
    for (uint32_t i = 0; i < 28; i++)
        page_directory[4U + i] = ((uint32_t)page_table_kernel[i] | PAGE_PRESENT | PAGE_READWRITE);

    for (uint32_t i = 0; i < 5; i++)
        page_directory[248U + i] = ((uint32_t)page_table_elf[i] | PAGE_PRESENT | PAGE_READWRITE);

    page_directory[0xFD000000 >> 22] = ((uint32_t)page_table_fb | PAGE_PRESENT | PAGE_READWRITE);
    for (int i = 0; i < 1024; i++) {
        map_page(page_table_fb, 0xFD000000 + i * PAGE_SIZE, 0xFD000000 + i * PAGE_SIZE, PAGE_PRESENT | PAGE_READWRITE);
    }
    for (uint32_t i = MMIO_REGION_START >> 22; i < 1024; i++) {
        if (!(page_directory[i] & PAGE_PRESENT))
            page_directory[i] = (i << 22) | PAGE_PRESENT | PAGE_READWRITE | PAGE_4MB;
    }

    uint32_t cr4;
    asm volatile ("mov %%cr4, %0" : "=r"(cr4));
    cr4 |= CR4_PSE;
    asm volatile ("mov %0, %%cr4" :: "r"(cr4));

    asm volatile ("mov %0, %%cr3" :: "r"(page_directory));

    uint32_t cr0;
    asm volatile ("mov %%cr0, %0" : "=r"(cr0));
    cr0 |= 0x80000000;
    asm volatile ("mov %0, %%cr0" :: "r"(cr0));
    paging_enabled = 1;
}