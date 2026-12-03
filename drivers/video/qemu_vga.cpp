/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#include <drivers/video/qemu_vga.h>

#define QV_PCI_ADDR_PORT 0xCF8u
#define QV_PCI_DATA_PORT 0xCFCu

static inline void qv_outl(uint16_t port, uint32_t value)
{
    __asm__ volatile("outl %0, %1" : : "a"(value), "Nd"(port));
}

static inline uint32_t qv_inl(uint16_t port)
{
    uint32_t value;
    __asm__ volatile("inl %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static uint32_t qv_pci_addr(uint8_t bus, uint8_t slot, uint8_t fn, uint8_t off)
{
    return 0x80000000u | ((uint32_t)bus << 16) | ((uint32_t)(slot & 0x1Fu) << 11) |
           ((uint32_t)(fn & 0x07u) << 8) | ((uint32_t)off & 0xFCu);
}

static uint32_t qv_pci_read(uint8_t bus, uint8_t slot, uint8_t fn, uint8_t off)
{
    qv_outl(QV_PCI_ADDR_PORT, qv_pci_addr(bus, slot, fn, off));
    return qv_inl(QV_PCI_DATA_PORT);
}

static void qv_pci_write(uint8_t bus, uint8_t slot, uint8_t fn, uint8_t off, uint32_t value)
{
    qv_outl(QV_PCI_ADDR_PORT, qv_pci_addr(bus, slot, fn, off));
    qv_outl(QV_PCI_DATA_PORT, value);
}

#define QV_PCI_REG_CMD    0x04u
#define QV_PCI_REG_CLASS  0x08u
#define QV_PCI_REG_BAR0   0x10u   /* framebuffer (memory BAR) */
#define QV_PCI_REG_BAR2   0x18u   /* rejestry MMIO karty */
#define QV_PCI_CMD_MEM_BM 0x0006u /* memory space + bus master */
#define QV_CLASS_DISPLAY  0x03u

#ifndef QV_REG_2D_ARG0
#define QV_REG_2D_ARG0 0x20u
#define QV_REG_2D_ARG1 0x24u
#define QV_REG_2D_ARG2 0x28u
#endif

#define QV_STATUS_2D_BUSY 0x00000001u
#define QV_POLL_LIMIT     1000000u

/* ================================================================
 * Stan sterownika
 * ================================================================ */

static volatile uint8_t  *g_mmio = 0;
static volatile uint32_t *g_fb   = 0;
static uint8_t g_initialized = 0;

typedef struct {
    uint32_t opcode;
    uint32_t a0;
    uint32_t a1;
    uint32_t a2;
} qv_cmd_t;

static qv_cmd_t          g_cmd[QEMU_VGA_3D_MAX_CMDS];
static uint32_t          g_cmd_n = 0;
static qv3_vtx_attr_t    g_vtx[QEMU_VGA_3D_MAX_VTX];
static uint32_t          g_vtx_n = 0;
static uint16_t          g_idx[QEMU_VGA_3D_MAX_IDX];
static uint32_t          g_idx_n = 0;

/* Indeksy macierzy (zgodne z QEMU_VGA_3D_CMD_SET_MATRIX arg0). */
#define QV_MTX_PROJ  0u
#define QV_MTX_VIEW  1u
#define QV_MTX_MODEL 2u

/* ================================================================
 * Dostep do MMIO. Zakladamy tozsamosciowe mapowanie pamieci.
 * ================================================================ */

static void mmio_w32(uint32_t off, uint32_t value)
{
    *(volatile uint32_t *)(g_mmio + off) = value;
}

static uint32_t mmio_r32(uint32_t off)
{
    return *(volatile uint32_t *)(g_mmio + off);
}

/* Kopiuje bajty do pamieci urzadzenia. */
static void qv_copy_bytes(volatile uint8_t *dst, const void *src, uint32_t n)
{
    const uint8_t *s = (const uint8_t *)src;
    uint32_t i;
    for (i = 0; i < n; i++) dst[i] = s[i];
}

/* Bezpieczna reinterpretacja float -> bity (bez aliasingu unii). */
static uint32_t qv_float_bits(float f)
{
    uint32_t u = 0;
    const uint8_t *s = (const uint8_t *)&f;
    uint8_t *d = (uint8_t *)&u;
    uint32_t i;
    for (i = 0; i < sizeof(float); i++) d[i] = s[i];
    return u;
}

/* ================================================================
 * Wykrywanie karty i BAR-y.
 * ================================================================ */

/* Akceptujemy tylko wlasnego producenta. Standardowe VGA (1234:1111)
 * nie ma rejestrow 2D/3D, a jego BAR0 to framebuffer. */
static int qv_find_device(uint8_t *bus_out, uint8_t *slot_out, uint8_t *fn_out)
{
    uint32_t bus, slot, fn;

    for (bus = 0; bus < 256; bus++) {
        for (slot = 0; slot < 32; slot++) {
            for (fn = 0; fn < 8; fn++) {
                uint32_t id, cls;

                id = qv_pci_read((uint8_t)bus, (uint8_t)slot, (uint8_t)fn, 0x00);
                if ((id & 0xFFFFu) != QEMU_VGA_VENDOR_ID) continue;

                cls = qv_pci_read((uint8_t)bus, (uint8_t)slot, (uint8_t)fn, QV_PCI_REG_CLASS);
                if ((cls >> 24) != QV_CLASS_DISPLAY) continue;

                *bus_out = (uint8_t)bus;
                *slot_out = (uint8_t)slot;
                *fn_out = (uint8_t)fn;
                return 1;
            }
        }
    }
    return 0;
}

/* BAR pamieciowy 32-bitowy, niezerowy. */
static int qv_mem_bar_ok(uint32_t bar)
{
    if (bar & 0x1u) return 0;              /* BAR portowy */
    if ((bar & 0x6u) == 0x4u) return 0;    /* BAR 64-bit - nieobslugiwany */
    return (bar & 0xFFFFFFF0u) != 0;
}

/* ================================================================
 * Kolejki poleceń.
 * ================================================================ */

static void qv_reset_queues(void)
{
    g_cmd_n = 0;
    g_vtx_n = 0;
    g_idx_n = 0;
}

static int qv_wait_3d_idle(void)
{
    uint32_t t;
    for (t = 0; t < QV_POLL_LIMIT; t++) {
        if (mmio_r32(QEMU_VGA_REG_3D_STATUS) == QEMU_VGA_3D_STATUS_IDLE) return 1;
    }
    return 0;
}

static int qv_wait_2d_idle(void)
{
    uint32_t t;
    for (t = 0; t < QV_POLL_LIMIT; t++) {
        if (!(mmio_r32(QEMU_VGA_REG_STATUS) & QV_STATUS_2D_BUSY)) return 1;
    }
    return 0;
}

static void qv_flush(void);

/* Dodaje komende. Pelna kolejka jest oprozniana przez flush, zeby nie
 * gubic polecen. */
static void qv_cmd_push(uint32_t op, uint32_t a0, uint32_t a1, uint32_t a2)
{
    if (g_cmd_n >= QEMU_VGA_3D_MAX_CMDS) qv_flush();
    g_cmd[g_cmd_n].opcode = op;
    g_cmd[g_cmd_n].a0 = a0;
    g_cmd[g_cmd_n].a1 = a1;
    g_cmd[g_cmd_n].a2 = a2;
    g_cmd_n++;
}

/* Wysyla bufory wierzcholkow i indeksow do pamieci urzadzenia. */
static void qv_upload_geometry(void)
{
    volatile uint8_t  *vdst = (volatile uint8_t *)(uintptr_t)QEMU_VGA_3D_VTX_BUFFER_ADDR;
    volatile uint32_t *idst = (volatile uint32_t *)(uintptr_t)QEMU_VGA_3D_IDX_BUFFER_ADDR;
    uint32_t i;

    for (i = 0; i < g_vtx_n; i++) {
        qv_copy_bytes(vdst + (uint32_t)i * sizeof(qv3_vtx_attr_t),
                      &g_vtx[i], sizeof(qv3_vtx_attr_t));
    }
    for (i = 0; i < g_idx_n; i++) {
        idst[i] = (uint32_t)g_idx[i];
    }
}

/* Wykonuje kolejke. Parametry zawsze przed opcodem. */
static void qv_flush(void)
{
    uint32_t i;

    if (!g_initialized || g_cmd_n == 0) {
        qv_reset_queues();
        return;
    }
    if (!qv_wait_3d_idle()) {
        qv_reset_queues();
        return;
    }

    qv_upload_geometry();

    for (i = 0; i < g_cmd_n; i++) {
        const qv_cmd_t *c = &g_cmd[i];

        if (!qv_wait_3d_idle()) break;

        switch (c->opcode) {
        case QEMU_VGA_3D_CMD_CLEAR:
            mmio_w32(QEMU_VGA_REG_3D_CLEAR_COLOR, c->a0);
            mmio_w32(QEMU_VGA_REG_3D_CLEAR_DEPTH, c->a1);
            break;

        case QEMU_VGA_3D_CMD_DRAW_TRIANGLES:
            /* a0 = pierwszy indeks, a1 = liczba indeksow, a2 = typ prymitywu */
            mmio_w32(QEMU_VGA_REG_3D_VTX_BASE, QEMU_VGA_3D_VTX_BUFFER_ADDR);
            mmio_w32(QEMU_VGA_REG_3D_VTX_COUNT, g_vtx_n);
            mmio_w32(QEMU_VGA_REG_3D_IDX_BASE,
                     (uint32_t)QEMU_VGA_3D_IDX_BUFFER_ADDR + c->a0 * 4u);
            mmio_w32(QEMU_VGA_REG_3D_IDX_COUNT, c->a1);
            mmio_w32(QEMU_VGA_REG_3D_DRAW_PRIMITIVES, c->a2);
            break;

        default:
            break;
        }

        /* Wyzwolenie komendy jest ostatnim zapisem. */
        mmio_w32(QEMU_VGA_REG_3D_CMD, c->opcode);
    }

    qv_wait_3d_idle();
    qv_reset_queues();
}

/* ================================================================
 * 2D: wypelnianie i kopiowanie. Sprzet tylko gdy karta jest zainicjowana
 * i operacja sie udala; inaczej programowy fallback.
 * ================================================================ */

static void clip_rect(uint32_t x, uint32_t y, uint32_t *w, uint32_t *h)
{
    if (x >= QEMU_VGA_FB_WIDTH || y >= QEMU_VGA_FB_HEIGHT) {
        *w = 0;
        *h = 0;
        return;
    }
    if (*w > QEMU_VGA_FB_WIDTH - x)  *w = QEMU_VGA_FB_WIDTH - x;
    if (*h > QEMU_VGA_FB_HEIGHT - y) *h = QEMU_VGA_FB_HEIGHT - y;
}

/* Przycina blit tak, by zarowno zrodlo jak i cel miescily sie w ekranie. */
static void clip_blt(uint32_t dx, uint32_t dy, uint32_t sx, uint32_t sy,
                     uint32_t *w, uint32_t *h)
{
    uint32_t dw = *w;
    uint32_t dh = *h;

    if (dx >= QEMU_VGA_FB_WIDTH || dy >= QEMU_VGA_FB_HEIGHT ||
        sx >= QEMU_VGA_FB_WIDTH || sy >= QEMU_VGA_FB_HEIGHT) {
        *w = 0;
        *h = 0;
        return;
    }
    if (dw > QEMU_VGA_FB_WIDTH - dx)  dw = QEMU_VGA_FB_WIDTH - dx;
    if (dh > QEMU_VGA_FB_HEIGHT - dy) dh = QEMU_VGA_FB_HEIGHT - dy;
    if (dw > QEMU_VGA_FB_WIDTH - sx)  dw = QEMU_VGA_FB_WIDTH - sx;
    if (dh > QEMU_VGA_FB_HEIGHT - sy) dh = QEMU_VGA_FB_HEIGHT - sy;
    *w = dw;
    *h = dh;
}

static int hw_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color)
{
    if (!qv_wait_2d_idle()) return 0;
    mmio_w32(QV_REG_2D_ARG0, (y << 16) | (x & 0xFFFFu));
    mmio_w32(QV_REG_2D_ARG1, (h << 16) | (w & 0xFFFFu));
    mmio_w32(QV_REG_2D_ARG2, color);
    mmio_w32(QEMU_VGA_REG_2D_FILL, 1u);        /* wyzwolenie */
    return qv_wait_2d_idle();
}

static int hw_copy(uint32_t dx, uint32_t dy, uint32_t sx, uint32_t sy,
                   uint32_t w, uint32_t h)
{
    if (!qv_wait_2d_idle()) return 0;
    mmio_w32(QV_REG_2D_ARG0, (dy << 16) | (dx & 0xFFFFu));
    mmio_w32(QV_REG_2D_ARG1, (sy << 16) | (sx & 0xFFFFu));
    mmio_w32(QV_REG_2D_ARG2, (h << 16) | (w & 0xFFFFu));
    mmio_w32(QEMU_VGA_REG_2D_COPY, 1u);        /* wyzwolenie */
    return qv_wait_2d_idle();
}

static void sw_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color)
{
    uint32_t yy, xx;
    for (yy = y; yy < y + h; yy++) {
        for (xx = x; xx < x + w; xx++) {
            g_fb[yy * QEMU_VGA_FB_WIDTH + xx] = color;
        }
    }
}

/* Kopiuje w odpowiedniej kolejnosci, zeby nakladajace sie prostokaty
 * nie psuly danych. */
static void sw_copy(uint32_t dx, uint32_t dy, uint32_t sx, uint32_t sy,
                    uint32_t w, uint32_t h)
{
    int backwards = (dy > sy) || (dy == sy && dx > sx);
    uint32_t i, j;

    for (i = 0; i < h; i++) {
        uint32_t row = backwards ? (h - 1u - i) : i;
        for (j = 0; j < w; j++) {
            uint32_t col = backwards ? (w - 1u - j) : j;
            g_fb[(dy + row) * QEMU_VGA_FB_WIDTH + (dx + col)] =
                g_fb[(sy + row) * QEMU_VGA_FB_WIDTH + (sx + col)];
        }
    }
}

/* ================================================================
 * 3D: macierze i rysowanie.
 * ================================================================ */

static uint32_t qv_mtx_base(uint32_t mode)
{
    if (mode == QV_MTX_VIEW)  return QEMU_VGA_REG_3D_VIEW_MTX;
    if (mode == QV_MTX_MODEL) return QEMU_VGA_REG_3D_MODEL_MTX;
    return QEMU_VGA_REG_3D_PROJ_MTX;
}

static void qv_write_matrix(uint32_t base, const qv3_matrix_t *m)
{
    uint32_t r, c;
    for (r = 0; r < 4; r++) {
        for (c = 0; c < 4; c++) {
            mmio_w32(base + (r * 4u + c) * 4u, qv_float_bits(m->m[r][c]));
        }
    }
}

/* Buduje wierzcholek z danych uzytkownika. */
static qv3_vtx_attr_t qv_make_vertex(const qv3_vertex_t *v, const qv3_color_t *c)
{
    qv3_vtx_attr_t a;
    a.position[0] = v->x;
    a.position[1] = v->y;
    a.position[2] = v->z;
    a.position[3] = v->w;
    a.color[0] = c->r;
    a.color[1] = c->g;
    a.color[2] = c->b;
    a.color[3] = c->a;
    a.texcoord[0] = 0.0f;
    a.texcoord[1] = 0.0f;
    return a;
}

/* ================================================================
 * Interfejs publiczny.
 * ================================================================ */

extern "C" {

int qemu_vga_init(void)
{
    uint8_t bus, slot, fn;
    uint32_t cmd, bar0, bar2;

    if (g_initialized) return 1;
    if (!qv_find_device(&bus, &slot, &fn)) return 0;

    bar0 = qv_pci_read(bus, slot, fn, QV_PCI_REG_BAR0);
    bar2 = qv_pci_read(bus, slot, fn, QV_PCI_REG_BAR2);
    if (!qv_mem_bar_ok(bar0) || !qv_mem_bar_ok(bar2)) return 0;

    /* Zapis tylko dolnych 16 bitow polecenia. Gorne 16 bitow to statusy
     * RW1C: zapis zer ich nie rusza, a zapis jedynek by je wyczyscil. */
    cmd = qv_pci_read(bus, slot, fn, QV_PCI_REG_CMD);
    qv_pci_write(bus, slot, fn, QV_PCI_REG_CMD, (cmd & 0xFFFFu) | QV_PCI_CMD_MEM_BM);

    g_fb   = (volatile uint32_t *)(uintptr_t)(bar0 & 0xFFFFFFF0u);
    g_mmio = (volatile uint8_t  *)(uintptr_t)(bar2 & 0xFFFFFFF0u);

    qv_reset_queues();

    mmio_w32(QEMU_VGA_REG_CTRL, QEMU_VGA_CTRL_ENABLE);
    mmio_w32(QEMU_VGA_REG_MODE, QEMU_VGA_MODE_GRAPHICS);

    /* Weryfikacja: bit ENABLE powinien byc widoczny po zapisie. */
    if (!(mmio_r32(QEMU_VGA_REG_CTRL) & QEMU_VGA_CTRL_ENABLE)) {
        g_mmio = 0;
        g_fb = 0;
        return 0;
    }

    g_initialized = 1;
    return 1;
}

void qemu_vga_putpixel(uint32_t x, uint32_t y, uint32_t color)
{
    if (!g_fb) return;
    if (x >= QEMU_VGA_FB_WIDTH || y >= QEMU_VGA_FB_HEIGHT) return;
    g_fb[y * QEMU_VGA_FB_WIDTH + x] = color;
}

void qemu_vga_fillrect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color)
{
    if (!g_fb) return;
    clip_rect(x, y, &w, &h);
    if (w == 0 || h == 0) return;

    if (g_initialized && hw_fill(x, y, w, h, color)) return;
    sw_fill(x, y, w, h, color);
}

void qemu_vga_blt(uint32_t dst_x, uint32_t dst_y, uint32_t src_x, uint32_t src_y,
                  uint32_t w, uint32_t h)
{
    int overlap;

    if (!g_fb) return;
    clip_blt(dst_x, dst_y, src_x, src_y, &w, &h);
    if (w == 0 || h == 0) return;

    overlap = !(dst_x + w <= src_x || src_x + w <= dst_x ||
                dst_y + h <= src_y || src_y + h <= dst_y);

    /* Sprzetowa kopia tylko dla nienakladajacych sie prostokatow. */
    if (g_initialized && !overlap && hw_copy(dst_x, dst_y, src_x, src_y, w, h)) return;
    sw_copy(dst_x, dst_y, src_x, src_y, w, h);
}

void qemu_vga_line(uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1, uint32_t color)
{
    int x = (int)x0;
    int y = (int)y0;
    int ex = (int)x1;
    int ey = (int)y1;
    int dx, dy, sx, sy, err;

    if (!g_fb) return;

    dx = ex - x;
    dy = ey - y;
    sx = dx < 0 ? -1 : 1;
    sy = dy < 0 ? -1 : 1;
    if (dx < 0) dx = -dx;
    if (dy < 0) dy = -dy;
    err = dx - dy;

    for (;;) {
        if (x >= 0 && x < (int)QEMU_VGA_FB_WIDTH && y >= 0 && y < (int)QEMU_VGA_FB_HEIGHT) {
            g_fb[(uint32_t)y * QEMU_VGA_FB_WIDTH + (uint32_t)x] = color;
        }
        if (x == ex && y == ey) break;
        {
            int e2 = 2 * err;
            if (e2 > -dy) { err -= dy; x += sx; }
            if (e2 <  dx) { err += dx; y += sy; }
        }
    }
}

void *qemu_vga_get_fb(void)
{
    return (void *)g_fb;
}

uint32_t qemu_vga_get_width(void)
{
    return QEMU_VGA_FB_WIDTH;
}

uint32_t qemu_vga_get_height(void)
{
    return QEMU_VGA_FB_HEIGHT;
}

/* Ustawia macierz wybranego typu: 0 = projekcja, 1 = widok, 2 = model.
 * Najpierw oprozniamy kolejke, bo oczekujace rysunki uzywaja starej macierzy. */
void qemu_vga_3d_set_matrix_mode(uint32_t mode, qv3_matrix_t *matrix)
{
    if (!g_initialized || !matrix || mode > QV_MTX_MODEL) return;
    qv_flush();
    qv_write_matrix(qv_mtx_base(mode), matrix);
}

/* Zachowana sygnatura: ustawia macierz projekcji. */
void qemu_vga_3d_set_matrix(qv3_matrix_t *matrix)
{
    qemu_vga_3d_set_matrix_mode(QV_MTX_PROJ, matrix);
}

void qemu_vga_3d_clear(uint32_t color, float depth)
{
    if (!g_initialized) return;
    qv_cmd_push(QEMU_VGA_3D_CMD_CLEAR, color, qv_float_bits(depth), 0u);
}

/* Dodaje trojkat do bufora. Kolejne trojkaty sa laczone w jedno
 * wywolanie rysowania, zeby nie rysowac calego bufora wielokrotnie. */
void qemu_vga_3d_draw_triangle(qv3_vertex_t *v1, qv3_vertex_t *v2, qv3_vertex_t *v3,
                               qv3_color_t *c1, qv3_color_t *c2, qv3_color_t *c3)
{
    uint32_t first;
    uint32_t i0, i1, i2;

    if (!g_initialized) return;
    if (!v1 || !v2 || !v3 || !c1 || !c2 || !c3) return;

    if (g_vtx_n + 3u > QEMU_VGA_3D_MAX_VTX || g_idx_n + 3u > QEMU_VGA_3D_MAX_IDX) {
        qv_flush();
    }

    i0 = g_vtx_n;
    i1 = g_vtx_n + 1u;
    i2 = g_vtx_n + 2u;

    g_vtx[i0] = qv_make_vertex(v1, c1);
    g_vtx[i1] = qv_make_vertex(v2, c2);
    g_vtx[i2] = qv_make_vertex(v3, c3);
    g_vtx_n += 3u;

    first = g_idx_n;
    g_idx[g_idx_n++] = (uint16_t)i0;
    g_idx[g_idx_n++] = (uint16_t)i1;
    g_idx[g_idx_n++] = (uint16_t)i2;

    /* Laczenie z poprzednim rysowaniem, jesli ciaglosc indeksow. */
    if (g_cmd_n > 0 &&
        g_cmd[g_cmd_n - 1].opcode == QEMU_VGA_3D_CMD_DRAW_TRIANGLES &&
        g_cmd[g_cmd_n - 1].a0 + g_cmd[g_cmd_n - 1].a1 == first) {
        g_cmd[g_cmd_n - 1].a1 += 3u;
    } else {
        qv_cmd_push(QEMU_VGA_3D_CMD_DRAW_TRIANGLES, first, 3u, 1u);
    }
}

void qemu_vga_3d_flush(void)
{
    qv_flush();
}

void qemu_vga_3d_begin_scene(void)
{
    /* Porzucamy niedokonczona scene z poprzedniego begin/end. */
    qv_reset_queues();
}

void qemu_vga_3d_end_scene(void)
{
    qv_flush();
}

/* Bulk upload wierzcholkow. Nie rysuje sam z siebie. */
void qemu_vga_3d_vertex_buffer(const qv3_vtx_attr_t *vertices, uint32_t count)
{
    uint32_t i;
    if (!vertices || !g_initialized) return;
    qv_flush();
    if (count > QEMU_VGA_3D_MAX_VTX) count = QEMU_VGA_3D_MAX_VTX;
    for (i = 0; i < count; i++) g_vtx[i] = vertices[i];
    g_vtx_n = count;
}

/* Bulk upload indeksow. Nie rysuje sam z siebie. */
void qemu_vga_3d_index_buffer(const uint16_t *indices, uint32_t count)
{
    uint32_t i;
    if (!indices || !g_initialized) return;
    qv_flush();
    if (count > QEMU_VGA_3D_MAX_IDX) count = QEMU_VGA_3D_MAX_IDX;
    for (i = 0; i < count; i++) g_idx[i] = indices[i];
    g_idx_n = count;
}

/* Stan tekstury: zrzut kolejki i zapis bezposredni. Parametr slot jest
 * ignorowany, bo model urzadzenia ma jeden slot. */
void qemu_vga_3d_texture_bind(uint32_t slot, uint32_t tex_addr)
{
    (void)slot;
    if (!g_initialized) return;
    qv_flush();
    if (!qv_wait_3d_idle()) return;
    mmio_w32(QEMU_VGA_REG_3D_TEX_BASE, tex_addr);
}

void qemu_vga_3d_blend_enable(uint8_t enable)
{
    if (!g_initialized) return;
    qv_flush();
    if (!qv_wait_3d_idle()) return;
    mmio_w32(QEMU_VGA_REG_3D_BLEND_ENABLE, (uint32_t)(enable ? 1u : 0u));
}

void qemu_vga_3d_depth_test_enable(uint8_t enable)
{
    if (!g_initialized) return;
    qv_flush();
    if (!qv_wait_3d_idle()) return;
    mmio_w32(QEMU_VGA_REG_3D_DEPTH_TEST, (uint32_t)(enable ? 1u : 0u));
}

}