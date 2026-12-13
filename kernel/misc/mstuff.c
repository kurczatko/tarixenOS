/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#include <tarixen/mstuff.h>
#include <printf/types.h>

#define M_PAGE         4096u

#define M_MIN_SPLIT    16u
#define M_MAGIC        0x4B484541u 

#define M_ALIGN_UP(x, a)  (((x) + ((a) - 1)) & ~((a) - 1))

typedef struct m_block {
    uint32_t          size;    /* rozmiar payloadu */
    struct m_block   *next;
    struct m_block   *prev;
    uint32_t          magic;
    uint32_t          free;
} m_block_t;

#define M_HEAD_SIZE  M_ALIGN_UP(sizeof(m_block_t), M_ALIGN)

static struct {
    uintptr_t     base;
    uintptr_t     end;    /* pierwszy bajt niezmapowany */
    uintptr_t     max;    /* koniec zarezerwowanej przestrzeni wirtualnej */
    m_map_fn      map;
    m_block_t    *head;
    int           ready;
} m_heap;

static inline void m_lock(void)   { }
static inline void m_unlock(void) { }

static void m_memcpy_local(void *dst, const void *src, uint32_t n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    while (n--) *d++ = *s++;
}

static void m_memset_local(void *dst, int v, uint32_t n)
{
    uint8_t *d = (uint8_t *)dst;
    while (n--) *d++ = (uint8_t)v;
}

static inline int m_in_heap(uintptr_t a)
{
    return a >= m_heap.base && a < m_heap.end;
}

static inline m_block_t *m_hdr_of(void *p)
{
    return (m_block_t *)((uint8_t *)p - M_HEAD_SIZE);
}

/* Scala blok b z następnym (oba muszą być wolne) */
static void m_merge_next(m_block_t *b)
{
    m_block_t *n = b->next;
    b->size += M_HEAD_SIZE + n->size;
    b->next  = n->next;
    if (n->next) n->next->prev = b;
    n->magic = 0;
}

/* Dzieli blok, jeśli reszta jest wystarczająco duża */
static void m_split(m_block_t *b, uint32_t size)
{
    if (b->size < size + M_HEAD_SIZE + M_MIN_SPLIT) return;

    m_block_t *n = (m_block_t *)((uint8_t *)b + M_HEAD_SIZE + size);
    n->size  = b->size - size - M_HEAD_SIZE;
    n->free  = 1;
    n->magic = M_MAGIC;
    n->prev  = b;
    n->next  = b->next;
    if (b->next) b->next->prev = n;
    b->next = n;
    b->size = size;

    if (n->next && n->next->free) m_merge_next(n);
}

static void *m_take(m_block_t *b, uint32_t size)
{
    m_split(b, size);
    b->free = 0;
    return (uint8_t *)b + M_HEAD_SIZE;
}

/* Rozszerza heap o nowe strony na końcu. Zwraca wolny blok o rozmiarze >= size */
static m_block_t *m_grow(uint32_t size)
{
    uint32_t bytes = M_ALIGN_UP(M_HEAD_SIZE + size, M_PAGE);
    if (bytes > m_heap.max - m_heap.end) return 0;
    if (m_heap.map(m_heap.end, bytes) != 0) return 0;

    m_block_t *last = m_heap.head;
    while (last->next) last = last->next;

    m_block_t *b = (m_block_t *)m_heap.end;
    b->size  = bytes - M_HEAD_SIZE;
    b->free  = 1;
    b->magic = M_MAGIC;
    b->next  = 0;
    b->prev  = last;
    last->next = b;
    m_heap.end += bytes;

    if (last->free) {
        m_merge_next(last);
        return last;
    }
    return b;
}

static void *m_alloc_nolock(uint32_t size)
{
    if (!m_heap.ready) return 0;
    if (size == 0) size = 1;
    size = M_ALIGN_UP(size, M_ALIGN);

    for (m_block_t *b = m_heap.head; b; b = b->next)
        if (b->free && b->size >= size) return m_take(b, size);

    m_block_t *g = m_grow(size);
    return g ? m_take(g, size) : 0;
}

static void m_free_nolock(void *ptr)
{
    if (!ptr) return;
    uintptr_t a = (uintptr_t)ptr;
    if (a < m_heap.base + M_HEAD_SIZE || !m_in_heap(a)) return;

    m_block_t *b = m_hdr_of(ptr);
    if (b->magic != M_MAGIC || b->free) return;   /* zły wskaźnik / double free */

    b->free = 1;
    if (b->next && b->next->free) m_merge_next(b);
    if (b->prev && b->prev->free) m_merge_next(b->prev);
}

//api

int m_heap_init(uintptr_t base, uint32_t initial, uint32_t max, m_map_fn map)
{
    if (m_heap.ready || !map) return -1;
    if ((base & (M_PAGE - 1)) || (initial & (M_PAGE - 1))) return -1;
    if (initial < M_HEAD_SIZE + M_MIN_SPLIT || max < initial) return -1;
    if (map(base, initial) != 0) return -1;

    m_block_t *b = (m_block_t *)base;
    b->size  = initial - M_HEAD_SIZE;
    b->free  = 1;
    b->magic = M_MAGIC;
    b->next  = 0;
    b->prev  = 0;

    m_heap.base  = base;
    m_heap.end   = base + initial;
    m_heap.max   = base + max;
    m_heap.map   = map;
    m_heap.head  = b;
    m_heap.ready = 1;
    return 0;
}

void *m_malloc(uint32_t size)
{
    m_lock();
    void *p = m_alloc_nolock(size);
    m_unlock();
    return p;
}

void m_free(void *ptr)
{
    m_lock();
    m_free_nolock(ptr);
    m_unlock();
}

void *m_calloc(uint32_t count, uint32_t size)
{
    if (count && size > 0xFFFFFFFFu / count) return 0;
    uint32_t total = count * size;

    void *p = m_malloc(total);
    if (p) m_memset_local(p, 0, total);
    return p;
}

void *m_realloc(void *ptr, uint32_t size)
{
    if (!ptr) return m_malloc(size);
    if (size == 0) { m_free(ptr); return 0; }

    size = M_ALIGN_UP(size, M_ALIGN);
    m_lock();

    m_block_t *b = m_hdr_of(ptr);
    void *res;

    if (b->size >= size) {
        m_split(b, size);                       /* kurczenie / bez zmian */
        res = ptr;
    } else if (b->next && b->next->free &&
               b->size + M_HEAD_SIZE + b->next->size >= size) {
        m_merge_next(b);                        /* rozszerzenie w miejscu */
        m_split(b, size);
        res = ptr;
    } else {
        res = m_alloc_nolock(size);
        if (res) {
            m_memcpy_local(res, ptr, b->size);
            m_free_nolock(ptr);
        }
    }

    m_unlock();
    return res;
}