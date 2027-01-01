#ifndef PAGING_H
#define PAGING_H

#include <include/printf/types.h>

#define PAGE_SIZE       4096
#define PAGE_PRESENT    0x00000001
#define PAGE_READWRITE  0x00000002
#define PAGE_USER       0x00000004

#define USER_MEM_START  0x04000000
#define USER_MEM_END    0x06000000
#define USER_HEAP_END   0x05F00000
#define USER_STACK_TOP  0x05FFF000

void paging_init(void);
void map_page(uint32_t *table, uint32_t vaddr, uint32_t paddr, uint32_t flags);
void *paging_alloc_frame(void);
void paging_free_frame(void *addr);
#ifdef __cplusplus
extern "C" {
#endif
int paging_map_identity_range(uint32_t addr, uint32_t size);
#ifdef __cplusplus
}
#endif

#endif
