/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#include <kernel/apps/img_decode.h>

#define IMG_DIM_MAX          4096
#define IMG_PIXELS_LIMIT     (1920u * 1088u)
#define IMG_GIF_INDEX_PIXELS (1920u * 1080u)

/* Stan biezacego dekodowania (kernel jednowatkowy, wiec wystarcza zmienne modulu). */
static struct img_buffers *B;
static uint32_t *OUT;
static int OUT_MAX_W, OUT_MAX_H;
static int OUT_W_TMP, OUT_H_TMP;

/* ------------------------------------------------------------------ */
/*  Pomocnicze odczyty                                                */
/* ------------------------------------------------------------------ */

static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint32_t be16(const uint8_t *p) { return ((uint32_t)p[0] << 8) | p[1]; }

static uint32_t be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

static int tag_is(const uint8_t *t, const char *s)
{
    return t[0] == (uint8_t)s[0] && t[1] == (uint8_t)s[1] &&
           t[2] == (uint8_t)s[2] && t[3] == (uint8_t)s[3];
}

static int clamp255(int v) { return v < 0 ? 0 : (v > 255 ? 255 : v); }

/* ------------------------------------------------------------------ */
/*  Skalowanie                                                        */
/* ------------------------------------------------------------------ */

/* Wymiary po dopasowaniu proporcji do max_w x max_h. */
static void fit_dims(int sw, int sh, int max_w, int max_h, int *ow, int *oh)
{
    int tw = sw, th = sh;
    if (tw > max_w) { th = (int)((uint32_t)th * (uint32_t)max_w / (uint32_t)tw); tw = max_w; }
    if (th > max_h) { tw = (int)((uint32_t)tw * (uint32_t)max_h / (uint32_t)th); th = max_h; }
    if (tw < 1) tw = 1;
    if (th < 1) th = 1;
    *ow = tw;
    *oh = th;
}

/* Skalowanie uzrednianiem (dla obrazow nieruchomych). */
static void scale_box(const uint32_t *src, int sw, int sh, uint32_t *dst, int tw, int th)
{
    for (int y = 0; y < th; y++) {
        int sy0 = (int)((uint32_t)y * (uint32_t)sh / (uint32_t)th);
        int sy1 = (int)((uint32_t)(y + 1) * (uint32_t)sh / (uint32_t)th);
        if (sy1 <= sy0) sy1 = sy0 + 1;
        if (sy1 > sh) sy1 = sh;
        for (int x = 0; x < tw; x++) {
            int sx0 = (int)((uint32_t)x * (uint32_t)sw / (uint32_t)tw);
            int sx1 = (int)((uint32_t)(x + 1) * (uint32_t)sw / (uint32_t)tw);
            if (sx1 <= sx0) sx1 = sx0 + 1;
            if (sx1 > sw) sx1 = sw;
            uint32_t r = 0, g = 0, b = 0;
            for (int sy = sy0; sy < sy1; sy++) {
                for (int sx = sx0; sx < sx1; sx++) {
                    uint32_t c = src[(uint32_t)sy * (uint32_t)sw + (uint32_t)sx];
                    r += (c >> 16) & 0xFF;
                    g += (c >> 8) & 0xFF;
                    b += c & 0xFF;
                }
            }
            uint32_t n = (uint32_t)(sx1 - sx0) * (uint32_t)(sy1 - sy0);
            dst[(uint32_t)y * (uint32_t)tw + (uint32_t)x] = ((r / n) << 16) | ((g / n) << 8) | (b / n);
        }
    }
}

/* Skalowanie najblizszym sasiadem (dla klatek animacji: szybkie). */
static void scale_nearest(const uint32_t *src, int sw, int sh, uint32_t *dst, int tw, int th)
{
    for (int y = 0; y < th; y++) {
        uint32_t sy = ((uint32_t)(2 * y + 1) * (uint32_t)sh) / (uint32_t)(2 * th);
        if (sy >= (uint32_t)sh) sy = (uint32_t)sh - 1;
        for (int x = 0; x < tw; x++) {
            uint32_t sx = ((uint32_t)(2 * x + 1) * (uint32_t)sw) / (uint32_t)(2 * tw);
            if (sx >= (uint32_t)sw) sx = (uint32_t)sw - 1;
            dst[(uint32_t)y * (uint32_t)tw + (uint32_t)x] = src[sy * (uint32_t)sw + sx];
        }
    }
}

static void downscale_rgb(const uint32_t *src, int sw, int sh, int *ow, int *oh)
{
    fit_dims(sw, sh, OUT_MAX_W, OUT_MAX_H, ow, oh);
    scale_box(src, sw, sh, OUT, *ow, *oh);
}

/* ------------------------------------------------------------------ */
/*  BMP                                                               */
/* ------------------------------------------------------------------ */

static uint32_t bmp_pixel(const uint8_t *row, int x, uint16_t bpp, int rgb565,
                          const uint8_t *pal, uint32_t pal_n)
{
    if (bpp == 24) {
        const uint8_t *p = row + x * 3;
        return ((uint32_t)p[2] << 16) | ((uint32_t)p[1] << 8) | p[0];
    }
    if (bpp == 32) {
        const uint8_t *p = row + x * 4;
        return ((uint32_t)p[2] << 16) | ((uint32_t)p[1] << 8) | p[0];
    }
    if (bpp == 16) {
        uint32_t v = le16(row + x * 2), r, g, b;
        if (rgb565) {
            r = (v >> 11) & 0x1F; g = (v >> 5) & 0x3F; b = v & 0x1F;
            r = (r << 3) | (r >> 2); g = (g << 2) | (g >> 4); b = (b << 3) | (b >> 2);
        } else {
            r = (v >> 10) & 0x1F; g = (v >> 5) & 0x1F; b = v & 0x1F;
            r = (r << 3) | (r >> 2); g = (g << 3) | (g >> 2); b = (b << 3) | (b >> 2);
        }
        return (r << 16) | (g << 8) | b;
    }
    uint32_t idx = row[x];
    if (idx < pal_n) {
        const uint8_t *p = pal + idx * 4;
        return ((uint32_t)p[2] << 16) | ((uint32_t)p[1] << 8) | p[0];
    }
    return 0x00FFFFFF;
}

static int decode_bmp(const uint8_t *f, uint32_t size)
{
    if (size < 54 || f[0] != 'B' || f[1] != 'M') return 0;
    uint32_t data_off = le32(f + 10);
    uint32_t dib_size = le32(f + 14);
    if (dib_size < 40) return 0;

    int32_t width = (int32_t)le32(f + 18);
    int32_t height = (int32_t)le32(f + 22);
    uint16_t planes = le16(f + 26);
    uint16_t bpp = le16(f + 28);
    uint32_t compression = le32(f + 30);
    uint32_t colors_used = le32(f + 46);

    if (width <= 0 || height == 0 || planes != 1) return 0;
    int top_down = height < 0;
    int abs_h = top_down ? -height : height;
    if (width > IMG_DIM_MAX || abs_h > IMG_DIM_MAX) return 0;
    if (bpp != 8 && bpp != 16 && bpp != 24 && bpp != 32) return 0;
    if (compression != 0 && !(compression == 3 && (bpp == 16 || bpp == 32))) return 0;

    uint32_t row_stride = (((uint32_t)width * bpp + 31u) / 32u) * 4u;
    uint32_t data_bytes = row_stride * (uint32_t)abs_h;
    if (data_off >= size || data_bytes > size - data_off) return 0;

    const uint8_t *pal = 0;
    uint32_t pal_n = 0;
    if (bpp == 8) {
        pal_n = colors_used ? colors_used : 256;
        if (pal_n > 256) return 0;
        uint32_t pal_off = 14u + dib_size;
        if (pal_off + pal_n * 4u > size) return 0;
        pal = f + pal_off;
    }
    int rgb565 = (bpp == 16 && compression == 3);

    int tw = width, th = abs_h;
    if (tw > OUT_MAX_W) { th = (int)((uint32_t)th * (uint32_t)OUT_MAX_W / (uint32_t)tw); tw = OUT_MAX_W; }
    if (th > OUT_MAX_H) { tw = (int)((uint32_t)tw * (uint32_t)OUT_MAX_H / (uint32_t)th); th = OUT_MAX_H; }
    if (tw < 1) tw = 1;
    if (th < 1) th = 1;

    for (int y = 0; y < th; y++) {
        int sy0 = (int)((uint32_t)y * (uint32_t)abs_h / (uint32_t)th);
        int sy1 = (int)((uint32_t)(y + 1) * (uint32_t)abs_h / (uint32_t)th);
        if (sy1 <= sy0) sy1 = sy0 + 1;
        if (sy1 > abs_h) sy1 = abs_h;
        for (int x = 0; x < tw; x++) {
            int sx0 = (int)((uint32_t)x * (uint32_t)width / (uint32_t)tw);
            int sx1 = (int)((uint32_t)(x + 1) * (uint32_t)width / (uint32_t)tw);
            if (sx1 <= sx0) sx1 = sx0 + 1;
            if (sx1 > width) sx1 = width;
            uint32_t r = 0, g = 0, b = 0;
            for (int sy = sy0; sy < sy1; sy++) {
                int file_row = top_down ? sy : abs_h - 1 - sy;
                const uint8_t *row = f + data_off + (uint32_t)file_row * row_stride;
                for (int sx = sx0; sx < sx1; sx++) {
                    uint32_t c = bmp_pixel(row, sx, bpp, rgb565, pal, pal_n);
                    r += (c >> 16) & 0xFF;
                    g += (c >> 8) & 0xFF;
                    b += c & 0xFF;
                }
            }
            uint32_t n = (uint32_t)(sx1 - sx0) * (uint32_t)(sy1 - sy0);
            OUT[(uint32_t)y * (uint32_t)tw + (uint32_t)x] = ((r / n) << 16) | ((g / n) << 8) | (b / n);
        }
    }
    OUT_W_TMP = tw;
    OUT_H_TMP = th;
    return 1;
}

/* ------------------------------------------------------------------ */
/*  GIF: LZW wspolne dla klatki nieruchomej i animacji                */
/* ------------------------------------------------------------------ */

struct gif_reader {
    const uint8_t *p, *end;
    uint32_t block_left, bitbuf;
    int bitcnt, done;
};

static uint16_t gif_prefix[4096];
static uint8_t  gif_suffix[4096];
static uint8_t  gif_stack[4097];

static int gif_next_byte(struct gif_reader *r)
{
    if (r->done) return -1;
    while (r->block_left == 0) {
        if (r->p >= r->end) { r->done = 1; return -1; }
        r->block_left = *r->p++;
        if (r->block_left == 0) { r->done = 1; return -1; }
    }
    if (r->p >= r->end) { r->done = 1; return -1; }
    r->block_left--;
    return *r->p++;
}

static const uint8_t *gif_skip_blocks(const uint8_t *p, const uint8_t *end)
{
    while (p < end) {
        uint32_t n = *p++;
        if (n == 0) return p;
        if ((uint32_t)(end - p) < n) return 0;
        p += n;
    }
    return 0;
}

/* Po zakonczeniu gif_lzw() r->p wskazuje na pierwszy bajt PO bloku danych
 * obrazu (za bajtem terminujacym 0x00), czyli na kolejny blok GIF-a. */
static uint32_t gif_lzw(struct gif_reader *r, int min_code, uint8_t *out, uint32_t out_n)
{
    if (min_code < 2 || min_code > 8) return 0;
    uint32_t clear = 1u << min_code, eoi = clear + 1, next = clear + 2;
    int code_size = min_code + 1, prev = -1;
    uint8_t first = 0;
    uint32_t pos = 0;

    while (pos < out_n) {
        while (r->bitcnt < code_size) {
            int b = gif_next_byte(r);
            if (b < 0) return pos;
            r->bitbuf |= (uint32_t)b << r->bitcnt;
            r->bitcnt += 8;
        }
        uint32_t code = r->bitbuf & ((1u << code_size) - 1u);
        r->bitbuf >>= code_size;
        r->bitcnt -= code_size;

        if (code == clear) { code_size = min_code + 1; next = clear + 2; prev = -1; continue; }
        if (code == eoi) {
            /* Pomin pozostale bajty aktualnego podbloku i wszystkie kolejne
             * podbloki danych, az do bajtu 0 terminujacego blok obrazu. */
            if (r->block_left) r->p += r->block_left;
            r->block_left = 0;
            const uint8_t *after = gif_skip_blocks(r->p, r->end);
            if (after) r->p = after;
            r->done = 1;
            break;
        }

        if (prev < 0) {
            if (code >= clear) return pos;
            out[pos++] = (uint8_t)code;
            first = (uint8_t)code;
            prev = (int)code;
            continue;
        }
        int sp = 0;
        uint32_t cur = code;
        if (code >= next) {
            if (code > next) return pos;
            gif_stack[sp++] = first;
            cur = (uint32_t)prev;
        }
        while (cur >= clear) {
            if (sp >= 4096 || cur >= 4096) return pos;
            gif_stack[sp++] = gif_suffix[cur];
            cur = gif_prefix[cur];
        }
        first = (uint8_t)cur;
        gif_stack[sp++] = first;
        while (sp > 0 && pos < out_n) out[pos++] = gif_stack[--sp];

        if (next < 4096) {
            gif_prefix[next] = (uint16_t)prev;
            gif_suffix[next] = first;
            next++;
            if (next == (1u << code_size) && code_size < 12) code_size++;
        }
        prev = (int)code;
    }
    if (!r->done) {
        if (r->block_left) r->p += r->block_left;
        r->block_left = 0;
        const uint8_t *after = gif_skip_blocks(r->p, r->end);
        if (after) r->p = after;
        r->done = 1;
    }
    return pos;
}

static int gif_linear_row(int y, int h)
{
    int c1 = (h + 7) / 8, c2 = (h + 3) / 8, c3 = (h + 1) / 4;
    if ((y & 7) == 0) return y / 8;
    if ((y & 7) == 4) return c1 + y / 8;
    if ((y & 3) == 2) return c1 + c2 + y / 4;
    return c1 + c2 + c3 + y / 2;
}

/* Pierwsza klatka GIF (obraz nieruchomy), skalowana uzrednianiem. */
static int decode_gif(const uint8_t *f, uint32_t size)
{
    if (size < 13 || f[0] != 'G' || f[1] != 'I' || f[2] != 'F' || f[3] != '8' ||
        (f[4] != '7' && f[4] != '9') || f[5] != 'a') return 0;

    int screen_w = (int)le16(f + 6), screen_h = (int)le16(f + 8);
    uint8_t packed = f[10];
    const uint8_t *p = f + 13, *end = f + size;
    static uint32_t pal[256];
    for (int i = 0; i < 256; i++) pal[i] = 0;

    if (packed & 0x80) {
        uint32_t n = 2u << (packed & 7);
        if ((uint32_t)(end - p) < n * 3u) return 0;
        for (uint32_t i = 0; i < n; i++)
            pal[i] = ((uint32_t)p[i*3] << 16) | ((uint32_t)p[i*3+1] << 8) | p[i*3+2];
        p += n * 3u;
    }

    int transparent = -1;
    while (p < end) {
        uint8_t block = *p++;
        if (block == 0x3B) return 0;
        if (block == 0x21) {
            if (p >= end) return 0;
            uint8_t label = *p++;
            if (label == 0xF9 && (uint32_t)(end - p) >= 5 && p[0] == 4)
                transparent = (p[1] & 1) ? (int)p[4] : -1;
            p = gif_skip_blocks(p, end);
            if (!p) return 0;
            continue;
        }
        if (block != 0x2C) return 0;
        if ((uint32_t)(end - p) < 9) return 0;

        int left = (int)le16(p), top = (int)le16(p + 2);
        int iw = (int)le16(p + 4), ih = (int)le16(p + 6);
        uint8_t ipacked = p[8];
        p += 9;
        if (iw <= 0 || ih <= 0 || iw > IMG_DIM_MAX || ih > IMG_DIM_MAX) return 0;
        if ((uint32_t)iw * (uint32_t)ih > B->gif_index_max || (uint32_t)iw * (uint32_t)ih > IMG_GIF_INDEX_PIXELS) return 0;

        if (ipacked & 0x80) {
            uint32_t n = 2u << (ipacked & 7);
            if ((uint32_t)(end - p) < n * 3u) return 0;
            for (uint32_t i = 0; i < n; i++)
                pal[i] = ((uint32_t)p[i*3] << 16) | ((uint32_t)p[i*3+1] << 8) | p[i*3+2];
            p += n * 3u;
        }
        int interlaced = (ipacked & 0x40) != 0;
        if (p >= end) return 0;
        int min_code = *p++;

        struct gif_reader r = { p, end, 0, 0, 0, 0 };
        uint32_t total = (uint32_t)iw * (uint32_t)ih;
        uint32_t got = gif_lzw(&r, min_code, B->gif_index, total);
        p = r.p;
        if (got == 0) return 0;
        for (uint32_t i = got; i < total; i++) B->gif_index[i] = 0;

        int cw = screen_w, ch = screen_h;
        if (cw < left + iw) cw = left + iw;
        if (ch < top + ih) ch = top + ih;
        if (cw <= 0 || ch <= 0 || cw > IMG_DIM_MAX || ch > IMG_DIM_MAX) return 0;

        int tw, th;
        fit_dims(cw, ch, OUT_MAX_W, OUT_MAX_H, &tw, &th);

        for (int y = 0; y < th; y++) {
            int sy0 = (int)((uint32_t)y * (uint32_t)ch / (uint32_t)th);
            int sy1 = (int)((uint32_t)(y + 1) * (uint32_t)ch / (uint32_t)th);
            if (sy1 <= sy0) sy1 = sy0 + 1;
            if (sy1 > ch) sy1 = ch;
            for (int x = 0; x < tw; x++) {
                int sx0 = (int)((uint32_t)x * (uint32_t)cw / (uint32_t)tw);
                int sx1 = (int)((uint32_t)(x + 1) * (uint32_t)cw / (uint32_t)tw);
                if (sx1 <= sx0) sx1 = sx0 + 1;
                if (sx1 > cw) sx1 = cw;
                uint32_t rs = 0, gs = 0, bs = 0;
                for (int sy = sy0; sy < sy1; sy++) {
                    int fy = sy - top;
                    int in_row = fy >= 0 && fy < ih;
                    uint32_t row_off = 0;
                    if (in_row) {
                        int lin = interlaced ? gif_linear_row(fy, ih) : fy;
                        row_off = (uint32_t)lin * (uint32_t)iw;
                    }
                    for (int sx = sx0; sx < sx1; sx++) {
                        uint32_t c = 0x00FFFFFF;
                        int fx = sx - left;
                        if (in_row && fx >= 0 && fx < iw) {
                            uint32_t idx = B->gif_index[row_off + (uint32_t)fx];
                            if ((int)idx != transparent) c = pal[idx];
                        }
                        rs += (c >> 16) & 0xFF;
                        gs += (c >> 8) & 0xFF;
                        bs += c & 0xFF;
                    }
                }
                uint32_t n = (uint32_t)(sx1 - sx0) * (uint32_t)(sy1 - sy0);
                OUT[(uint32_t)y * (uint32_t)tw + (uint32_t)x] = ((rs / n) << 16) | ((gs / n) << 8) | (bs / n);
            }
        }
        OUT_W_TMP = tw;
        OUT_H_TMP = th;
        return 1;
    }
    return 0;
}

/* Animacja GIF: kazda klatka skladana na plotnie (B->work_rgb), z obsluga
 * disposal (2/3 = wyczysc prostokat klatki na bialo) i przezroczystosci.
 * Kazda klatka trafia do out jako skalowany do frame_w x frame_h obraz plotna. */
static int decode_gif_frames(const uint8_t *f, uint32_t size, uint32_t *out, uint32_t out_max_px,
                             int max_w, int max_h, int max_frames, uint16_t *delay_ms,
                             int *fw_out, int *fh_out, int *count_out)
{
    if (size < 13 || f[0] != 'G' || f[1] != 'I' || f[2] != 'F' || f[3] != '8' ||
        (f[4] != '7' && f[4] != '9') || f[5] != 'a') return 0;

    int cw = (int)le16(f + 6), ch = (int)le16(f + 8);
    if (cw <= 0 || ch <= 0 || cw > IMG_DIM_MAX || ch > IMG_DIM_MAX) return 0;
    if ((uint32_t)cw * (uint32_t)ch > B->work_rgb_max) return 0;

    int fw, fh;
    fit_dims(cw, ch, max_w, max_h, &fw, &fh);
    uint32_t frame_px = (uint32_t)fw * (uint32_t)fh;
    if (frame_px == 0) return 0;
    if (max_frames > (int)(out_max_px / frame_px)) max_frames = (int)(out_max_px / frame_px);
    if (max_frames > IMG_ANIM_MAX_FRAMES) max_frames = IMG_ANIM_MAX_FRAMES;
    if (max_frames < 1) return 0;

    uint32_t *canvas = B->work_rgb;
    for (uint32_t i = 0; i < (uint32_t)cw * (uint32_t)ch; i++) canvas[i] = 0x00FFFFFF;

    static uint32_t pal[256];
    for (int i = 0; i < 256; i++) pal[i] = 0;

    const uint8_t *p = f + 13, *end = f + size;
    uint8_t packed = f[10];
    if (packed & 0x80) {
        uint32_t n = 2u << (packed & 7);
        if ((uint32_t)(end - p) < n * 3u) return 0;
        for (uint32_t i = 0; i < n; i++)
            pal[i] = ((uint32_t)p[i*3] << 16) | ((uint32_t)p[i*3+1] << 8) | p[i*3+2];
        p += n * 3u;
    }

    int gce_disposal = 0, gce_transparent = -1, gce_delay = 0;
    int count = 0;
    int restore_pending = 0;
    uint32_t canvas_px = (uint32_t)cw * (uint32_t)ch;
    uint32_t *restore = (uint32_t *)B->work_a;
    if (canvas_px * 4u > B->work_a_max) restore = 0;
    while (p < end && count < max_frames) {
        if (restore_pending && restore) {
            for (uint32_t i = 0; i < canvas_px; i++) canvas[i] = restore[i];
            restore_pending = 0;
        }
        uint8_t block = *p++;
        if (block == 0x3B) break;
        if (block == 0x21) {
            if (p >= end) break;
            uint8_t label = *p++;
            if (label == 0xF9 && (uint32_t)(end - p) >= 5 && p[0] == 4) {
                gce_disposal = (p[1] >> 2) & 7;
                gce_transparent = (p[1] & 1) ? (int)p[4] : -1;
                gce_delay = (int)le16(p + 2);
            }
            p = gif_skip_blocks(p, end);
            if (!p) break;
            continue;
        }
        if (block != 0x2C) break;
        if ((uint32_t)(end - p) < 9) break;

        int left = (int)le16(p), top = (int)le16(p + 2);
        int iw = (int)le16(p + 4), ih = (int)le16(p + 6);
        uint8_t ipacked = p[8];
        p += 9;
        if (iw <= 0 || ih <= 0 || iw > IMG_DIM_MAX || ih > IMG_DIM_MAX) break;
        if ((uint32_t)iw * (uint32_t)ih > B->gif_index_max) break;

        if (ipacked & 0x80) {
            uint32_t n = 2u << (ipacked & 7);
            if ((uint32_t)(end - p) < n * 3u) break;
            for (uint32_t i = 0; i < n; i++)
                pal[i] = ((uint32_t)p[i*3] << 16) | ((uint32_t)p[i*3+1] << 8) | p[i*3+2];
            p += n * 3u;
        }
        int interlaced = (ipacked & 0x40) != 0;
        if (p >= end) break;
        int min_code = *p++;

        struct gif_reader r = { p, end, 0, 0, 0, 0 };
        uint32_t total = (uint32_t)iw * (uint32_t)ih;
        uint32_t got = gif_lzw(&r, min_code, B->gif_index, total);
        /* gif_lzw() juz przeskoczyl wszystkie podbloki danych obrazu, wiec
         * r.p wskazuje na nastepny blok (0x21 / 0x2C / 0x3B). Nie wolno
         * pomijac podblokow drugi raz - to wlasnie powodowalo, ze animowane
         * GIF-y mialy tylko pierwsza klatke. */
        p = r.p;
        for (uint32_t i = got; i < total; i++) B->gif_index[i] = 0;

        if (gce_disposal == 3 && restore) {
            for (uint32_t i = 0; i < canvas_px; i++) restore[i] = canvas[i];
            restore_pending = 1;
        }

        /* Zlozenie klatki na plotnie */
        for (int y = 0; y < ih; y++) {
            int cy = top + y;
            if (cy < 0 || cy >= ch) continue;
            int lin = interlaced ? gif_linear_row(y, ih) : y;
            for (int x = 0; x < iw; x++) {
                int cx = left + x;
                if (cx < 0 || cx >= cw) continue;
                uint32_t idx = B->gif_index[(uint32_t)lin * (uint32_t)iw + (uint32_t)x];
                if ((int)idx == gce_transparent) continue;
                canvas[(uint32_t)cy * (uint32_t)cw + (uint32_t)cx] = pal[idx];
            }
        }

        /* Wynik klatki: skalowanie plotna do stalego rozmiaru */
        scale_nearest(canvas, cw, ch, out + (uint32_t)count * frame_px, fw, fh);
        delay_ms[count] = (uint16_t)(gce_delay >= 2 ? gce_delay * 10 : 100);
        count++;

        /* Disposal 2: przywroc prostokat klatki do tla. Disposal 3: przywroc
         * stan plotna zapisany przed biezaca klatka. */
        if (gce_disposal == 2) {
            for (int y = 0; y < ih; y++) {
                int cy = top + y;
                if (cy < 0 || cy >= ch) continue;
                for (int x = 0; x < iw; x++) {
                    int cx = left + x;
                    if (cx < 0 || cx >= cw) continue;
                    canvas[(uint32_t)cy * (uint32_t)cw + (uint32_t)cx] = 0x00FFFFFF;
                }
            }
        }
        gce_disposal = 0;
        gce_transparent = -1;
        gce_delay = 0;
    }

    if (count < 1) return 0;
    *fw_out = fw;
    *fh_out = fh;
    *count_out = count;
    return 1;
}

/* ------------------------------------------------------------------ */
/*  PNG                                                               */
/* ------------------------------------------------------------------ */

struct png_info {
    uint32_t w, h;
    uint8_t depth, ctype, interlace;
    uint32_t pal[256];
    uint8_t pal_alpha[256];
    int pal_n, has_trns, trns_n;
    uint32_t trns[3];
};

struct zin {
    const uint8_t *file;
    uint32_t file_size, pos;
    const uint8_t *cur;
    uint32_t cur_left, bitbuf;
    int bitcnt;
    uint8_t *out;
    uint32_t out_cap, out_pos;
    int err;
};

struct zhuff {
    uint16_t count[16];
    uint16_t sym[320];
};

static struct png_info png_inf;
static struct zin zs;
static struct zhuff zh_lit, zh_dist, zh_len, zh_flit, zh_fdist;
static uint8_t zlens[320];

static const uint16_t zl_base[29] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
static const uint8_t  zl_ext[29]  = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
static const uint16_t zd_base[30] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
static const uint8_t  zd_ext[30]  = {0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13};
static const uint8_t  zcl_order[19] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};

static int zin_byte(struct zin *z)
{
    while (z->cur_left == 0) {
        if (z->pos + 8 > z->file_size) return -1;
        uint32_t len = be32(z->file + z->pos);
        const uint8_t *type = z->file + z->pos + 4;
        if (len > z->file_size - z->pos - 12) return -1;
        if (tag_is(type, "IDAT")) {
            z->cur = z->file + z->pos + 8;
            z->cur_left = len;
        } else if (tag_is(type, "IEND")) {
            return -1;
        }
        z->pos += 12 + len;
    }
    z->cur_left--;
    return *z->cur++;
}

static uint32_t zin_bits(struct zin *z, int n)
{
    while (z->bitcnt < n) {
        int c = zin_byte(z);
        if (c < 0) { z->err = 1; c = 0; }
        z->bitbuf |= (uint32_t)c << z->bitcnt;
        z->bitcnt += 8;
    }
    uint32_t v = z->bitbuf & ((1u << n) - 1u);
    z->bitbuf >>= n;
    z->bitcnt -= n;
    return v;
}

static int zhuff_build(struct zhuff *h, const uint8_t *len, int n)
{
    for (int l = 0; l < 16; l++) h->count[l] = 0;
    for (int s = 0; s < n; s++) h->count[len[s]]++;
    int left = 1;
    for (int l = 1; l < 16; l++) {
        left <<= 1;
        left -= h->count[l];
        if (left < 0) return -1;
    }
    uint16_t offs[16];
    offs[1] = 0;
    for (int l = 1; l < 15; l++) offs[l + 1] = (uint16_t)(offs[l] + h->count[l]);
    for (int s = 0; s < n; s++)
        if (len[s]) h->sym[offs[len[s]]++] = (uint16_t)s;
    return left;
}

static int zhuff_decode(struct zin *z, const struct zhuff *h)
{
    int code = 0, first = 0, index = 0;
    for (int len = 1; len <= 15; len++) {
        code |= (int)zin_bits(z, 1);
        int count = h->count[len];
        if (code - count < first) return h->sym[index + (code - first)];
        index += count;
        first = (first + count) << 1;
        code <<= 1;
    }
    return -1;
}

static int zin_codes(struct zin *z, const struct zhuff *lit, const struct zhuff *dist)
{
    for (;;) {
        int sym = zhuff_decode(z, lit);
        if (sym < 0 || z->err) return 0;
        if (sym < 256) {
            if (z->out_pos >= z->out_cap) return 0;
            z->out[z->out_pos++] = (uint8_t)sym;
        } else if (sym == 256) {
            return 1;
        } else {
            sym -= 257;
            if (sym >= 29) return 0;
            uint32_t len = zl_base[sym] + zin_bits(z, zl_ext[sym]);
            int ds = zhuff_decode(z, dist);
            if (ds < 0 || ds >= 30) return 0;
            uint32_t d = zd_base[ds] + zin_bits(z, zd_ext[ds]);
            if (d > z->out_pos || len > z->out_cap - z->out_pos) return 0;
            for (uint32_t i = 0; i < len; i++) {
                z->out[z->out_pos] = z->out[z->out_pos - d];
                z->out_pos++;
            }
        }
    }
}

static int zin_dynamic(struct zin *z)
{
    int nlen = (int)zin_bits(z, 5) + 257;
    int ndist = (int)zin_bits(z, 5) + 1;
    int ncode = (int)zin_bits(z, 4) + 4;
    if (nlen > 286 || ndist > 30) return 0;

    uint8_t cl[19];
    for (int i = 0; i < 19; i++) cl[i] = 0;
    for (int i = 0; i < ncode; i++) cl[zcl_order[i]] = (uint8_t)zin_bits(z, 3);
    if (zhuff_build(&zh_len, cl, 19) < 0) return 0;

    int total = nlen + ndist, idx = 0;
    while (idx < total) {
        int sym = zhuff_decode(z, &zh_len);
        if (sym < 0 || z->err) return 0;
        if (sym < 16) {
            zlens[idx++] = (uint8_t)sym;
        } else {
            uint8_t val = 0;
            int rep;
            if (sym == 16) {
                if (idx == 0) return 0;
                val = zlens[idx - 1];
                rep = 3 + (int)zin_bits(z, 2);
            } else if (sym == 17) {
                rep = 3 + (int)zin_bits(z, 3);
            } else {
                rep = 11 + (int)zin_bits(z, 7);
            }
            if (idx + rep > total) return 0;
            while (rep--) zlens[idx++] = val;
        }
    }
    if (zlens[256] == 0) return 0;
    if (zhuff_build(&zh_lit, zlens, nlen) < 0) return 0;
    if (zhuff_build(&zh_dist, zlens + nlen, ndist) < 0) return 0;
    return zin_codes(z, &zh_lit, &zh_dist);
}

static void zin_fixed_tables(void)
{
    uint8_t l[320];
    int i = 0;
    for (; i < 144; i++) l[i] = 8;
    for (; i < 256; i++) l[i] = 9;
    for (; i < 280; i++) l[i] = 7;
    for (; i < 288; i++) l[i] = 8;
    zhuff_build(&zh_flit, l, 288);
    for (i = 0; i < 30; i++) l[i] = 5;
    zhuff_build(&zh_fdist, l, 30);
}

static int zin_stored(struct zin *z)
{
    z->bitbuf = 0;
    z->bitcnt = 0;
    int l0 = zin_byte(z), l1 = zin_byte(z), n0 = zin_byte(z), n1 = zin_byte(z);
    if (l0 < 0 || l1 < 0 || n0 < 0 || n1 < 0) return 0;
    uint32_t len = (uint32_t)l0 | ((uint32_t)l1 << 8);
    uint32_t nlen = (uint32_t)n0 | ((uint32_t)n1 << 8);
    if ((len ^ 0xFFFFu) != nlen) return 0;
    if (len > z->out_cap - z->out_pos) return 0;
    for (uint32_t i = 0; i < len; i++) {
        int c = zin_byte(z);
        if (c < 0) return 0;
        z->out[z->out_pos++] = (uint8_t)c;
    }
    return 1;
}

static int zin_inflate(struct zin *z)
{
    int last;
    zin_fixed_tables();
    do {
        last = (int)zin_bits(z, 1);
        int type = (int)zin_bits(z, 2);
        int ok;
        if (type == 0) ok = zin_stored(z);
        else if (type == 1) ok = zin_codes(z, &zh_flit, &zh_fdist);
        else if (type == 2) ok = zin_dynamic(z);
        else ok = 0;
        if (!ok || z->err) return 0;
    } while (!last);
    return 1;
}

static int paeth(int a, int b, int c)
{
    int p = a + b - c;
    int pa = p > a ? p - a : a - p;
    int pb = p > b ? p - b : b - p;
    int pc = p > c ? p - c : c - p;
    if (pa <= pb && pa <= pc) return a;
    if (pb <= pc) return b;
    return c;
}

static void png_unfilter_row(uint8_t *dst, const uint8_t *src, const uint8_t *prev,
                             uint32_t rb, uint32_t fbpp, uint8_t type)
{
    for (uint32_t x = 0; x < rb; x++) {
        int a = x >= fbpp ? dst[x - fbpp] : 0;
        int b = prev ? prev[x] : 0;
        int c = (prev && x >= fbpp) ? prev[x - fbpp] : 0;
        int v;
        switch (type) {
            case 1: v = a; break;
            case 2: v = b; break;
            case 3: v = (a + b) >> 1; break;
            case 4: v = paeth(a, b, c); break;
            default: v = 0; break;
        }
        dst[x] = (uint8_t)(src[x] + v);
    }
}

static uint32_t png_sample(const uint8_t *row, uint32_t idx, int depth)
{
    if (depth == 8) return row[idx];
    if (depth == 16) return ((uint32_t)row[idx * 2] << 8) | row[idx * 2 + 1];
    uint32_t bit = idx * (uint32_t)depth;
    return ((uint32_t)row[bit >> 3] >> (8 - depth - (bit & 7))) & ((1u << depth) - 1u);
}

static uint32_t png_to8(uint32_t v, int depth)
{
    switch (depth) {
        case 1: return v ? 255u : 0u;
        case 2: return v * 85u;
        case 4: return v * 17u;
        case 16: return v >> 8;
        default: return v;
    }
}

static uint32_t png_pixel(const struct png_info *pi, const uint8_t *row, uint32_t i)
{
    uint32_t r = 0, g = 0, b = 0, a = 255;
    int d = pi->depth;
    switch (pi->ctype) {
    case 0: {
        uint32_t v = png_sample(row, i, d);
        r = g = b = png_to8(v, d);
        if (pi->has_trns && v == pi->trns[0]) a = 0;
        break; }
    case 2: {
        uint32_t vr = png_sample(row, i * 3, d), vg = png_sample(row, i * 3 + 1, d), vb = png_sample(row, i * 3 + 2, d);
        r = png_to8(vr, d); g = png_to8(vg, d); b = png_to8(vb, d);
        if (pi->has_trns && vr == pi->trns[0] && vg == pi->trns[1] && vb == pi->trns[2]) a = 0;
        break; }
    case 3: {
        uint32_t idx = png_sample(row, i, d);
        if (idx < (uint32_t)pi->pal_n) {
            uint32_t c = pi->pal[idx];
            r = (c >> 16) & 0xFF; g = (c >> 8) & 0xFF; b = c & 0xFF;
        }
        a = (pi->has_trns && idx < (uint32_t)pi->trns_n) ? pi->pal_alpha[idx] : 255u;
        break; }
    case 4: {
        uint32_t v = png_sample(row, i * 2, d);
        r = g = b = png_to8(v, d);
        a = png_to8(png_sample(row, i * 2 + 1, d), d);
        break; }
    default: {
        r = png_to8(png_sample(row, i * 4, d), d);
        g = png_to8(png_sample(row, i * 4 + 1, d), d);
        b = png_to8(png_sample(row, i * 4 + 2, d), d);
        a = png_to8(png_sample(row, i * 4 + 3, d), d);
        break; }
    }
    if (a < 255) {
        r = (r * a + 255u * (255u - a)) / 255u;
        g = (g * a + 255u * (255u - a)) / 255u;
        b = (b * a + 255u * (255u - a)) / 255u;
    }
    return (r << 16) | (g << 8) | b;
}

struct png_pass { uint32_t x0, y0, dx, dy, pw, ph; };

static void png_get_pass(uint32_t w, uint32_t h, int interlace, int ps, struct png_pass *q)
{
    static const uint8_t X0[7] = {0,4,0,2,0,1,0}, Y0[7] = {0,0,4,0,2,0,1};
    static const uint8_t DX[7] = {8,8,4,4,2,2,1}, DY[7] = {8,8,8,4,4,2,2};
    if (interlace) { q->x0 = X0[ps]; q->y0 = Y0[ps]; q->dx = DX[ps]; q->dy = DY[ps]; }
    else           { q->x0 = 0; q->y0 = 0; q->dx = 1; q->dy = 1; }
    q->pw = w > q->x0 ? (w - q->x0 + q->dx - 1) / q->dx : 0;
    q->ph = h > q->y0 ? (h - q->y0 + q->dy - 1) / q->dy : 0;
}

static int png_depth_ok(int ctype, int d)
{
    switch (ctype) {
        case 0: return d == 1 || d == 2 || d == 4 || d == 8 || d == 16;
        case 2: case 4: case 6: return d == 8 || d == 16;
        case 3: return d == 1 || d == 2 || d == 4 || d == 8;
        default: return 0;
    }
}

static int png_channels(int ctype)
{
    static const int ch[7] = {1, 0, 3, 1, 2, 0, 4};
    return (ctype >= 0 && ctype <= 6) ? ch[ctype] : 0;
}

static int decode_png(const uint8_t *f, uint32_t size)
{
    struct png_info *pi = &png_inf;
    int have_ihdr = 0;
    uint32_t p = 8;

    if (size < 33 || f[0] != 0x89 || f[1] != 'P' || f[2] != 'N' || f[3] != 'G') return 0;
    pi->has_trns = 0; pi->pal_n = 0; pi->trns_n = 0;

    while (p + 12 <= size) {
        uint32_t len = be32(f + p);
        const uint8_t *t = f + p + 4, *d = f + p + 8;
        if (len > size - p - 12) break;
        if (tag_is(t, "IDAT") || tag_is(t, "IEND")) break;
        if (tag_is(t, "IHDR") && len >= 13) {
            pi->w = be32(d); pi->h = be32(d + 4);
            pi->depth = d[8]; pi->ctype = d[9]; pi->interlace = d[12];
            have_ihdr = 1;
        } else if (tag_is(t, "PLTE")) {
            uint32_t n = len / 3;
            if (n > 256) n = 256;
            for (uint32_t i = 0; i < n; i++)
                pi->pal[i] = ((uint32_t)d[i*3] << 16) | ((uint32_t)d[i*3+1] << 8) | d[i*3+2];
            pi->pal_n = (int)n;
        } else if (tag_is(t, "tRNS")) {
            if (pi->ctype == 3) {
                uint32_t n = len > 256 ? 256 : len;
                for (uint32_t i = 0; i < n; i++) pi->pal_alpha[i] = d[i];
                pi->trns_n = (int)n;
                pi->has_trns = 1;
            } else if (pi->ctype == 0 && len >= 2) {
                pi->trns[0] = be16(d); 
                pi->has_trns = 1;
            } else if (pi->ctype == 2 && len >= 6) {
                pi->trns[0] = be16(d); pi->trns[1] = be16(d + 2); pi->trns[2] = be16(d + 4);
                pi->has_trns = 1;
            }
        }
        p += 12 + len;
    }
    if (!have_ihdr) return 0;

    uint32_t w = pi->w, h = pi->h;
    if (w == 0 || h == 0 || w > IMG_DIM_MAX || h > IMG_DIM_MAX) return 0;
    if (w * h > B->work_rgb_max || w * h > IMG_PIXELS_LIMIT) return 0;
    if (pi->interlace > 1) return 0;
    if (!png_depth_ok(pi->ctype, pi->depth)) return 0;
    if (pi->ctype == 3 && pi->pal_n == 0) return 0;

    int ch = png_channels(pi->ctype);
    uint32_t bpp_bits = (uint32_t)(ch * pi->depth);
    uint32_t fbpp = bpp_bits / 8;
    if (fbpp < 1) fbpp = 1;

    int passes = pi->interlace ? 7 : 1;
    struct png_pass pass;
    uint32_t total = 0;
    for (int ps = 0; ps < passes; ps++) {
        png_get_pass(w, h, pi->interlace, ps, &pass);
        if (pass.pw && pass.ph) total += pass.ph * (((pass.pw * bpp_bits) + 7) / 8 + 1);
    }
    if (total == 0 || total > B->work_a_max) return 0;

    zs.file = f; zs.file_size = size; zs.pos = 8;
    zs.cur = 0; zs.cur_left = 0; zs.bitbuf = 0; zs.bitcnt = 0;
    zs.out = B->work_a; zs.out_cap = total; zs.out_pos = 0; zs.err = 0;

    int c1 = zin_byte(&zs), c2 = zin_byte(&zs);
    if (c1 < 0 || c2 < 0 || (c1 & 15) != 8) return 0;

    zin_inflate(&zs);
    for (uint32_t i = zs.out_pos; i < total; i++) B->work_a[i] = 0;

    uint32_t in_off = 0, out_off = 0;
    for (int ps = 0; ps < passes; ps++) {
        png_get_pass(w, h, pi->interlace, ps, &pass);
        if (!pass.pw || !pass.ph) continue;
        uint32_t rb = (pass.pw * bpp_bits + 7) / 8;

        for (uint32_t j = 0; j < pass.ph; j++) {
            const uint8_t *src = B->work_a + in_off + j * (rb + 1);
            uint8_t ftype = src[0];
            uint8_t *dst = B->work_a + out_off + j * rb;
            const uint8_t *prev = j ? dst - rb : 0;
            png_unfilter_row(dst, src + 1, prev, rb, fbpp, ftype);
        }
        for (uint32_t j = 0; j < pass.ph; j++) {
            const uint8_t *row = B->work_a + out_off + j * rb;
            uint32_t y = pass.y0 + j * pass.dy;
            for (uint32_t i = 0; i < pass.pw; i++)
                B->work_rgb[y * w + (pass.x0 + i * pass.dx)] = png_pixel(pi, row, i);
        }
        in_off += pass.ph * (rb + 1);
        out_off += pass.ph * rb;
    }
    downscale_rgb(B->work_rgb, (int)w, (int)h, &OUT_W_TMP, &OUT_H_TMP);
    return 1;
}

/* ------------------------------------------------------------------ */
/*  JPEG                                                              */
/* ------------------------------------------------------------------ */

struct jpg_huff {
    int32_t maxcode[18], mincode[18], valptr[18];
    uint8_t vals[256];
};

struct jpg_comp {
    uint8_t id, h, v, tq, td, ta;
    int bpl, bpc, plane_w, pred;
    int16_t *coef;
    uint8_t *plane;
};

struct jpg_bits {
    const uint8_t *p, *end;
    uint32_t buf;
    int cnt, marker, err;
};

static struct jpg_huff jpg_dc[4], jpg_ac[4];
static uint16_t jpg_qt[4][64];
static struct jpg_comp jpg_c[3];
static struct jpg_bits jb;
static int jpg_w, jpg_h, jpg_ncomp, jpg_hmax, jpg_vmax, jpg_mcux, jpg_mcuy;
static int jpg_progressive, jpg_restart, jpg_have_frame, jpg_adobe, jpg_eobrun;
static int32_t jpg_K[8][8];

static const uint8_t jpg_zz[64] = {
     0,  1,  8, 16,  9,  2,  3, 10, 17, 24, 32, 25, 18, 11,  4,  5,
    12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13,  6,  7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63
};
static const int32_t jpg_ctab[9] = {4096, 4017, 3784, 3406, 2896, 2276, 1567, 799, 0};

static int32_t jpg_cos4096(int m)
{
    m &= 31;
    if (m > 16) m = 32 - m;
    if (m <= 8) return jpg_ctab[m];
    return -jpg_ctab[16 - m];
}

static void jpg_init(void)
{
    for (int i = 0; i < 4; i++) {
        for (int l = 0; l < 18; l++) { jpg_dc[i].maxcode[l] = -1; jpg_ac[i].maxcode[l] = -1; }
        for (int k = 0; k < 64; k++) jpg_qt[i][k] = 1;
    }
    jpg_restart = 0; jpg_adobe = -1; jpg_have_frame = 0;
    jpg_progressive = 0; jpg_eobrun = 0; jpg_ncomp = 0;
    for (int u = 0; u < 8; u++)
        for (int x = 0; x < 8; x++)
            jpg_K[u][x] = (((u == 0) ? 2896 : 4096) * jpg_cos4096((2 * x + 1) * u)) >> 13;
}

static void jpg_build_huff(struct jpg_huff *t, const uint8_t *bits, const uint8_t *vals, int nvals)
{
    int32_t code = 0;
    int k = 0;
    for (int l = 1; l <= 16; l++) {
        t->valptr[l] = k;
        t->mincode[l] = code;
        code += bits[l - 1];
        k += bits[l - 1];
        t->maxcode[l] = bits[l - 1] ? code - 1 : -1;
        code <<= 1;
    }
    for (int i = 0; i < nvals && i < 256; i++) t->vals[i] = vals[i];
}

static void jb_reset(const uint8_t *p, const uint8_t *end)
{
    jb.p = p; jb.end = end; jb.buf = 0; jb.cnt = 0; jb.marker = 0; jb.err = 0;
}

static int jb_bit(void)
{
    if (jb.cnt == 0) {
        uint32_t c = 0;
        if (!jb.marker) {
            if (jb.p >= jb.end) {
                jb.marker = 1;
            } else {
                c = *jb.p++;
                if (c == 0xFF) {
                    uint32_t n = jb.p < jb.end ? *jb.p : 0;
                    if (n == 0) jb.p++;
                    else { jb.p--; jb.marker = 1; c = 0; }
                }
            }
        }
        jb.buf = c;
        jb.cnt = 8;
    }
    jb.cnt--;
    return (int)((jb.buf >> jb.cnt) & 1);
}

static int jb_bits(int n)
{
    int v = 0;
    for (int i = 0; i < n; i++) v = (v << 1) | jb_bit();
    return v;
}

static int jb_extend(int v, int s)
{
    if (s == 0) return 0;
    if (v < (1 << (s - 1))) v -= (1 << s) - 1;
    return v;
}

static void jb_restart_marker(void)
{
    jb.cnt = 0;
    jb.marker = 0;
    const uint8_t *p = jb.p;
    while (p + 1 < jb.end) {
        if (p[0] == 0xFF && p[1] >= 0xD0 && p[1] <= 0xD7) { jb.p = p + 2; return; }
        if (p[0] == 0xFF && p[1] != 0 && p[1] != 0xFF) break;
        p++;
    }
    jb.p = p;
}

static void jpg_restart_now(void)
{
    jb_restart_marker();
    for (int i = 0; i < jpg_ncomp; i++) jpg_c[i].pred = 0;
    jpg_eobrun = 0;
}

static int jpg_hdec(const struct jpg_huff *t)
{
    int32_t code = jb_bit();
    int l = 1;
    while (l <= 16 && code > t->maxcode[l]) { code = (code << 1) | jb_bit(); l++; }
    if (l > 16) { jb.err = 1; return 0; }
    int32_t idx = t->valptr[l] + code - t->mincode[l];
    if (idx < 0 || idx > 255) { jb.err = 1; return 0; }
    return t->vals[idx];
}

static void jpg_block_seq(struct jpg_comp *c, int16_t *blk)
{
    int t = jpg_hdec(&jpg_dc[c->td]);
    if (t > 15) { jb.err = 1; return; }
    int diff = t ? jb_extend(jb_bits(t), t) : 0;
    c->pred += diff;
    blk[0] = (int16_t)c->pred;
    for (int k = 1; k < 64;) {
        int rs = jpg_hdec(&jpg_ac[c->ta]);
        int s = rs & 15, r = rs >> 4;
        if (s == 0) { if (r != 15) break; k += 16; continue; }
        k += r;
        if (k > 63) break;
        blk[jpg_zz[k]] = (int16_t)jb_extend(jb_bits(s), s);
        k++;
    }
}

static void jpg_dc_first(struct jpg_comp *c, int16_t *blk, int Al)
{
    int t = jpg_hdec(&jpg_dc[c->td]);
    if (t > 15) { jb.err = 1; return; }
    int diff = t ? jb_extend(jb_bits(t), t) : 0;
    c->pred += diff;
    blk[0] = (int16_t)(c->pred * (1 << Al));
}

static void jpg_ac_first(struct jpg_comp *c, int16_t *blk, int Ss, int Se, int Al)
{
    if (jpg_eobrun > 0) { jpg_eobrun--; return; }
    for (int k = Ss; k <= Se;) {
        int rs = jpg_hdec(&jpg_ac[c->ta]);
        int s = rs & 15, r = rs >> 4;
        if (s == 0) {
            if (r < 15) {
                jpg_eobrun = (1 << r) - 1;
                if (r) jpg_eobrun += jb_bits(r);
                break;
            }
            k += 16;
            continue;
        }
        k += r;
        if (k > 63) break;
        blk[jpg_zz[k]] = (int16_t)(jb_extend(jb_bits(s), s) * (1 << Al));
        k++;
    }
}

static void jpg_refine_coef(int16_t *q, int p1, int m1)
{
    if (*q != 0 && jb_bit() && (*q & p1) == 0) {
        *q = (int16_t)(*q >= 0 ? *q + p1 : *q + m1);
    }
}

static void jpg_ac_refine(struct jpg_comp *c, int16_t *blk, int Ss, int Se, int Al)
{
    int p1 = 1 << Al, m1 = -p1, k = Ss;
    if (jpg_eobrun == 0) {
        for (; k <= Se; k++) {
            int rs = jpg_hdec(&jpg_ac[c->ta]);
            int s = rs & 15, r = rs >> 4;
            if (s) {
                s = jb_bit() ? p1 : m1;
            } else if (r != 15) {
                jpg_eobrun = 1 << r;
                if (r) jpg_eobrun += jb_bits(r);
                break;
            }
            do {
                int16_t *q = &blk[jpg_zz[k]];
                if (*q != 0) jpg_refine_coef(q, p1, m1);
                else if (--r < 0) break;
                k++;
            } while (k <= Se);
            if (s && k <= Se) blk[jpg_zz[k]] = (int16_t)s;
        }
    }
    if (jpg_eobrun > 0) {
        for (; k <= Se; k++) jpg_refine_coef(&blk[jpg_zz[k]], p1, m1);
        jpg_eobrun--;
    }
}

static void jpg_block(struct jpg_comp *c, int16_t *blk, int Ss, int Se, int Ah, int Al)
{
    if (!jpg_progressive) jpg_block_seq(c, blk);
    else if (Ss == 0) {
        if (Ah == 0) jpg_dc_first(c, blk, Al);
        else if (jb_bit()) blk[0] |= (int16_t)(1 << Al);
    } else {
        if (Ah == 0) jpg_ac_first(c, blk, Ss, Se, Al);
        else jpg_ac_refine(c, blk, Ss, Se, Al);
    }
}

static void jpg_scan(const int *sc, int ns, int Ss, int Se, int Ah, int Al)
{
    for (int i = 0; i < jpg_ncomp; i++) jpg_c[i].pred = 0;
    jpg_eobrun = 0;

    if (ns == 1) {
        struct jpg_comp *c = &jpg_c[sc[0]];
        int cw = (jpg_w * c->h + jpg_hmax - 1) / jpg_hmax;
        int ch = (jpg_h * c->v + jpg_vmax - 1) / jpg_vmax;
        int bw = (cw + 7) / 8, bh = (ch + 7) / 8, total = bw * bh;
        for (int n = 0; n < total && !jb.err; n++) {
            if (jpg_restart && n > 0 && n % jpg_restart == 0) jpg_restart_now();
            int by = n / bw, bx = n - by * bw;
            jpg_block(c, c->coef + (by * c->bpl + bx) * 64, Ss, Se, Ah, Al);
        }
    } else {
        int total = jpg_mcux * jpg_mcuy;
        for (int n = 0; n < total && !jb.err; n++) {
            if (jpg_restart && n > 0 && n % jpg_restart == 0) jpg_restart_now();
            int my = n / jpg_mcux, mx = n - my * jpg_mcux;
            for (int i = 0; i < ns; i++) {
                struct jpg_comp *c = &jpg_c[sc[i]];
                for (int v = 0; v < c->v; v++)
                    for (int h = 0; h < c->h; h++)
                        jpg_block(c, c->coef + ((my * c->v + v) * c->bpl + (mx * c->h + h)) * 64, Ss, Se, Ah, Al);
            }
        }
    }
}

static void jpg_dqt(const uint8_t *d, const uint8_t *e)
{
    while (d < e) {
        int pq = d[0] >> 4, tq = d[0] & 3;
        d++;
        for (int k = 0; k < 64; k++) {
            uint16_t v;
            if (pq) { if (d + 2 > e) return; v = (uint16_t)be16(d); d += 2; }
            else    { if (d >= e) return; v = *d++; }
            jpg_qt[tq][jpg_zz[k]] = v;
        }
    }
}

static void jpg_dht(const uint8_t *d, const uint8_t *e)
{
    while (e - d >= 17) {
        int tc = d[0] >> 4, th = d[0] & 3, total = 0;
        const uint8_t *bits = d + 1;
        for (int i = 0; i < 16; i++) total += bits[i];
        if (total > 256 || e - d < 17 + total) return;
        jpg_build_huff(tc ? &jpg_ac[th] : &jpg_dc[th], bits, d + 17, total);
        d += 17 + total;
    }
}

static int jpg_sof(const uint8_t *d, const uint8_t *e, int progressive)
{
    if (e - d < 6 || d[0] != 8) return 0;
    int h = (int)be16(d + 1), w = (int)be16(d + 3), n = d[5];
    if (w <= 0 || h <= 0 || w > IMG_DIM_MAX || h > IMG_DIM_MAX) return 0;
    if ((uint32_t)w * (uint32_t)h > B->work_rgb_max || (uint32_t)w * (uint32_t)h > IMG_PIXELS_LIMIT) return 0;
    if ((n != 1 && n != 3) || e - d < 6 + 3 * n) return 0;

    jpg_w = w; jpg_h = h; jpg_ncomp = n; jpg_progressive = progressive;
    jpg_hmax = 1; jpg_vmax = 1;
    for (int i = 0; i < n; i++) {
        struct jpg_comp *c = &jpg_c[i];
        c->id = d[6 + 3 * i];
        c->h = d[7 + 3 * i] >> 4;
        c->v = d[7 + 3 * i] & 15;
        c->tq = d[8 + 3 * i] & 3;
        if (c->h < 1 || c->h > 4 || c->v < 1 || c->v > 4) return 0;
        if (c->h > jpg_hmax) jpg_hmax = c->h;
        if (c->v > jpg_vmax) jpg_vmax = c->v;
    }
    jpg_mcux = (w + 8 * jpg_hmax - 1) / (8 * jpg_hmax);
    jpg_mcuy = (h + 8 * jpg_vmax - 1) / (8 * jpg_vmax);

    uint32_t cused = 0, pused = 0;
    for (int i = 0; i < n; i++) {
        struct jpg_comp *c = &jpg_c[i];
        c->bpl = jpg_mcux * c->h;
        c->bpc = jpg_mcuy * c->v;
        uint32_t cb = (uint32_t)c->bpl * (uint32_t)c->bpc * 128u;
        if (cused + cb > B->work_a_max) return 0;
        c->coef = (int16_t *)(B->work_a + cused);
        cused += cb;
        uint32_t pb = (uint32_t)(c->bpl * 8) * (uint32_t)(c->bpc * 8);
        if (pused + pb > B->work_b_max) return 0;
        c->plane = B->work_b + pused;
        c->plane_w = c->bpl * 8;
        pused += pb;
    }
    int16_t *z = (int16_t *)B->work_a;
    for (uint32_t i = 0; i < cused / 2; i++) z[i] = 0;
    jpg_have_frame = 1;
    return 1;
}

static void jpg_idct(const int32_t *in, uint8_t *out, int stride)
{
    int32_t tmp[64];
    for (int v = 0; v < 8; v++)
        for (int x = 0; x < 8; x++) {
            int64_t s = 0;
            for (int u = 0; u < 8; u++) s += (int64_t)in[v * 8 + u] * jpg_K[u][x];
            tmp[v * 8 + x] = (int32_t)(s >> 12);
        }
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++) {
            int64_t s = 0;
            for (int v = 0; v < 8; v++) s += (int64_t)tmp[v * 8 + x] * jpg_K[v][y];
            out[y * stride + x] = (uint8_t)clamp255((int32_t)(s >> 12) + 128);
        }
}

static int jpg_sample(const struct jpg_comp *c, int x, int y)
{
    int cx = (x * c->h) / jpg_hmax;
    int cy = (y * c->v) / jpg_vmax;
    return c->plane[cy * c->plane_w + cx];
}

static void jpg_output(void)
{
    for (int i = 0; i < jpg_ncomp; i++) {
        struct jpg_comp *c = &jpg_c[i];
        int32_t in[64];
        for (int by = 0; by < c->bpc; by++)
            for (int bx = 0; bx < c->bpl; bx++) {
                const int16_t *blk = c->coef + (by * c->bpl + bx) * 64;
                for (int k = 0; k < 64; k++) in[k] = (int32_t)blk[k] * (int32_t)jpg_qt[c->tq][k];
                jpg_idct(in, c->plane + by * 8 * c->plane_w + bx * 8, c->plane_w);
            }
    }

    int W = jpg_w, H = jpg_h;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            int Y = jpg_sample(&jpg_c[0], x, y);
            int R, G, Bl;
            if (jpg_ncomp == 1) {
                R = G = Bl = Y;
            } else {
                int Cb = jpg_sample(&jpg_c[1], x, y), Cr = jpg_sample(&jpg_c[2], x, y);
                if (jpg_adobe == 0) {
                    R = Y; G = Cb; Bl = Cr;
                } else {
                    int cb = Cb - 128, cr = Cr - 128;
                    R  = Y + ((91881 * cr + 32768) >> 16);
                    G  = Y - ((22554 * cb + 46802 * cr + 32768) >> 16);
                    Bl = Y + ((116130 * cb + 32768) >> 16);
                }
            }
            B->work_rgb[(uint32_t)y * (uint32_t)W + (uint32_t)x] =
                ((uint32_t)clamp255(R) << 16) | ((uint32_t)clamp255(G) << 8) | (uint32_t)clamp255(Bl);
        }
    downscale_rgb(B->work_rgb, W, H, &OUT_W_TMP, &OUT_H_TMP);
}

static int decode_jpeg(const uint8_t *f, uint32_t size)
{
    if (size < 4 || f[0] != 0xFF || f[1] != 0xD8) return 0;
    jpg_init();

    uint32_t p = 2;
    while (p + 1 < size) {
        if (f[p] != 0xFF) { p++; continue; }
        while (p < size && f[p] == 0xFF) p++;
        if (p >= size) break;
        uint8_t m = f[p++];
        if (m == 0x00 || m == 0x01 || m == 0xD8 || (m >= 0xD0 && m <= 0xD7)) continue;
        if (m == 0xD9) break;
        if (p + 2 > size) break;
        uint32_t len = be16(f + p);
        if (len < 2 || p + len > size) break;
        const uint8_t *d = f + p + 2, *e = f + p + len;
        uint32_t next = p + len;

        switch (m) {
        case 0xC4: jpg_dht(d, e); break;
        case 0xC0: case 0xC1:
            if (!jpg_sof(d, e, 0)) return 0;
            break;
        case 0xC2:
            if (!jpg_sof(d, e, 1)) return 0;
            break;
        case 0xC3: case 0xC5: case 0xC6: case 0xC7:
        case 0xC9: case 0xCA: case 0xCB: case 0xCD: case 0xCE: case 0xCF:
            return 0;
        case 0xDB: jpg_dqt(d, e); break;
        case 0xDD: jpg_restart = (int)be16(d); break;
        case 0xEE:
            if (len >= 14 && d[0] == 'A' && d[1] == 'd' && d[2] == 'o' && d[3] == 'b' && d[4] == 'e')
                jpg_adobe = d[11];
            break;
        case 0xDA: {
            if (!jpg_have_frame || e - d < 1) return 0;
            int ns = d[0];
            if (ns < 1 || ns > 3 || e - d < 1 + 2 * ns + 3) return 0;
            int sc[3];
            for (int i = 0; i < ns; i++) {
                int cs = d[1 + 2 * i], found = -1;
                for (int j = 0; j < jpg_ncomp; j++) if (jpg_c[j].id == cs) found = j;
                if (found < 0) return 0;
                sc[i] = found;
                jpg_c[found].td = (uint8_t)((d[2 + 2 * i] >> 4) & 3);
                jpg_c[found].ta = (uint8_t)(d[2 + 2 * i] & 3);
            }
            const uint8_t *q = d + 1 + 2 * ns;
            int Ss = q[0], Se = q[1];
            if (Se > 63) Se = 63;
            int Ah = q[2] >> 4, Al = q[2] & 15;
            jb_reset(e, f + size);
            jpg_scan(sc, ns, Ss, Se, Ah, Al);
            next = (uint32_t)(jb.p - f);
            break; }
        default:
            break;
        }
        p = next;
    }
    if (!jpg_have_frame) return 0;
    jpg_output();
    return 1;
}

/* ------------------------------------------------------------------ */
/*  API publiczne                                                     */
/* ------------------------------------------------------------------ */

enum img_format img_detect(const uint8_t *data, uint32_t size)
{
    if (size >= 6 && data[0] == 'G' && data[1] == 'I' && data[2] == 'F') return IMG_FMT_GIF;
    if (size >= 8 && data[0] == 0x89 && data[1] == 'P' && data[2] == 'N' && data[3] == 'G') return IMG_FMT_PNG;
    if (size >= 3 && data[0] == 0xFF && data[1] == 0xD8 && data[2] == 0xFF) return IMG_FMT_JPEG;
    if (size >= 2 && data[0] == 'B' && data[1] == 'M') return IMG_FMT_BMP;
    return IMG_FMT_NONE;
}

int img_decode(const uint8_t *data, uint32_t size, struct img_buffers *buf,
               uint32_t *out, int max_w, int max_h, int *out_w, int *out_h)
{
    if (!data || !buf || !out || max_w < 1 || max_h < 1) return 0;
    B = buf;
    OUT = out;
    OUT_MAX_W = max_w;
    OUT_MAX_H = max_h;
    OUT_W_TMP = 0;
    OUT_H_TMP = 0;

    int ok = 0;
    switch (img_detect(data, size)) {
        case IMG_FMT_BMP:  ok = decode_bmp(data, size); break;
        case IMG_FMT_GIF:  ok = decode_gif(data, size); break;
        case IMG_FMT_PNG:  ok = decode_png(data, size); break;
        case IMG_FMT_JPEG: ok = decode_jpeg(data, size); break;
        default: ok = 0; break;
    }
    if (ok) {
        *out_w = OUT_W_TMP;
        *out_h = OUT_H_TMP;
    }
    return ok;
}

int img_decode_gif_frames(const uint8_t *data, uint32_t size, struct img_buffers *buf,
                          uint32_t *out, uint32_t out_max_px, int max_w, int max_h,
                          int max_frames, uint16_t *delay_ms,
                          int *frame_w, int *frame_h, int *frames)
{
    if (!data || !buf || !out || !delay_ms || !frame_w || !frame_h || !frames) return 0;
    if (img_detect(data, size) != IMG_FMT_GIF) return 0;
    if (max_w < 1 || max_h < 1) return 0;
    B = buf;
    OUT = out;
    return decode_gif_frames(data, size, out, out_max_px, max_w, max_h, max_frames,
                             delay_ms, frame_w, frame_h, frames);
}