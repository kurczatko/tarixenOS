/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#include <kernel/apps/browser.h>
#include <kernel/security/tls_client.h>
#include <net/net.h>
#include <drivers/input/keyboard.h>
#include <graphics/okno.h>
#include <graphics/rysowanie.h>
#include <graphics/czcionka.h>
#include <kernel/apps/browser_css.h>
#include <kernel/apps/browser_js.h>
#include <kernel/core/proces.h>
#include <fs/system_plikow.h>

#define BROWSER_WIDTH 760
#define BROWSER_HEIGHT 570
#define BROWSER_RESPONSE_MAX 8192
#define BROWSER_PAGE_MAX 6000
#define BROWSER_LINKS_MAX 32
#define BROWSER_CSS_RULES 48
#define BROWSER_STYLE_DEPTH 32
#define BROWSER_FIELDS_MAX 16

#define BROWSER_TABS_MAX      8
#define BROWSER_TAB_BAR_H     34
#define BROWSER_TAB_AREA_W    692
#define BROWSER_TAB_MAX_W     170
#define BROWSER_TAB_PLUS_W    28
#define BROWSER_TITLE_MAX     64

#define FIELD_MARKER '\x02'
#define BULLET_MARKER '\x03'

struct browser_link {
    uint16_t start;
    uint16_t end;
    char url[256];
};

struct browser_css_rule {
    char selector[32];
    uint8_t selector_kind;
    struct browser_style style;
    uint8_t has_color;
};

struct browser_field {
    int x;
    int y;
    int width;
    int height;
    uint8_t type;
    uint8_t focused;
    char value[128];
    int cursor;
    char action[256];
    uint8_t method_get;
    uint32_t page_start;
    uint32_t page_width;
};

/* Karta przegladarki: zapamietuje ostatnia odpowiedz HTTP, z ktorej strona
 * jest odtwarzana przy przelaczeniu (bez ponownego pobierania z sieci).
 * Wyjatek: karta z obrazem BMP/GIF (is_image) - surowy plik jest zbyt duzy,
 * wiec przy powrocie do takiej karty obraz jest pobierany ponownie. */
struct browser_tab {
    char address[128];
    char title[BROWSER_TITLE_MAX];
    char response[BROWSER_RESPONSE_MAX];
    int response_length;
    int scroll_y;
    char status[64];
    uint8_t is_image;
};

struct okno browser_window;
static char address[128] = "http://motherfuckingwebsite.com";
static char response[BROWSER_RESPONSE_MAX];
static char page[BROWSER_PAGE_MAX];
static uint32_t page_colors[BROWSER_PAGE_MAX];
static uint32_t page_backgrounds[BROWSER_PAGE_MAX];
static uint8_t page_bold[BROWSER_PAGE_MAX];
static uint8_t page_rozmiar[BROWSER_PAGE_MAX];
static uint32_t page_line_y[BROWSER_PAGE_MAX];
static uint32_t page_line_height[BROWSER_PAGE_MAX];
static uint8_t page_align[BROWSER_PAGE_MAX];
static struct browser_link links[BROWSER_LINKS_MAX];
static uint8_t link_count;
static struct browser_css_rule css_rules[BROWSER_CSS_RULES];
static uint8_t css_rule_count;
static struct browser_field fields[BROWSER_FIELDS_MAX];
static uint8_t field_count;
static int focused_field;
static uint32_t page_background = 0x00FFFFFF;
static char status[64] = "Wpisz adres i nacisnij IDZ";
static uint8_t address_focused = 1;
static int address_cursor = 0;
uint8_t browser_opened;
static int page_scroll_y;
static uint8_t browser_use_https;
static char current_form_action[256];
static uint8_t current_form_method_get;

static char page_title[BROWSER_TITLE_MAX];
static struct browser_tab tabs[BROWSER_TABS_MAX];
static int tab_count = 1;
static int active_tab = 0;
static int browser_response_length;

static char js_elem_id[32][64];
static int js_elem_page[32];
static int js_elem_count;

static void browser_fetch(void);

static void js_note_element(const char *tag, const char *id, int page_index)
{
    if (!id || !id[0]) return;
    for (int i = 0; i < js_elem_count; i++) {
        if (js_elem_page[i] == page_index) return;
    }
    if (js_elem_count >= 32) return;
    int n = 0;
    while (id[n] && n < 63) { js_elem_id[js_elem_count][n] = id[n]; n++; }
    js_elem_id[js_elem_count][n] = 0;
    js_elem_page[js_elem_count] = page_index;
    js_elem_count++;
    js_register_element(tag, id, page_index);
}

static const char *js_find_id_by_page(int page_index)
{
    for (int i = 0; i < js_elem_count; i++) {
        if (js_elem_page[i] == page_index) return js_elem_id[i];
    }
    return 0;
}

static void copy_text(char *destination, uint32_t capacity, const char *source)
{
    uint32_t i = 0;
    if (!capacity) return;
    while (source[i] && i + 1 < capacity) { destination[i] = source[i]; i++; }
    destination[i] = 0;
}

static void copy_bytes(void *destination, const void *source, uint32_t count)
{
    uint8_t *d = (uint8_t *)destination;
    const uint8_t *s = (const uint8_t *)source;
    while (count--) *d++ = *s++;
}

static int starts_with(const char *text, const char *prefix)
{
    while (*prefix) if (*text++ != *prefix++) return 0;
    return 1;
}

static void set_status(const char *text)
{
    copy_text(status, sizeof(status), text);
}

void js_host_alert(const char *msg)
{
    copy_text(status, sizeof(status), msg);
    if (browser_opened && browser_window.otwarte) okno_narysuj(&browser_window);
}

void js_host_log(const char *msg)
{
    (void)msg;
}

static int lower_char(char c)
{
    return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
}

static int text_equal_nocase(const char *left, const char *right)
{
    while (*left && *right) {
        if (lower_char(*left++) != lower_char(*right++)) return 0;
    }
    return !*left && !*right;
}

static int slice_equal_nocase(const char *text, int start, int length, const char *word)
{
    int i = 0;
    while (i < length && word[i]) {
        if (lower_char(text[start + i]) != word[i]) return 0;
        i++;
    }
    return i == length && word[i] == 0;
}

static int slice_contains_word_nocase(const char *text, int start, int length, const char *word)
{
    int word_length = 0;
    while (word[word_length]) word_length++;
    for (int position = 0; position + word_length <= length; position++) {
        int before_ok = position == 0 || text[start + position - 1] == ' ' || text[start + position - 1] == '\t';
        int after_ok = position + word_length == length || text[start + position + word_length] == ' ' ||
                       text[start + position + word_length] == '\t';
        if (before_ok && after_ok && slice_equal_nocase(text, start + position, word_length, word)) return 1;
    }
    return 0;
}

static int hex_value(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    c = (char)lower_char(c);
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

static int parse_color_value(const char *value, int length, uint32_t *color)
{
    static const struct { const char *name; uint32_t color; } named[] = {
        {"black", 0x00000000}, {"white", 0x00FFFFFF}, {"red", 0x00FF0000},
        {"green", 0x00008000}, {"blue", 0x000000FF}, {"yellow", 0x00FFFF00},
        {"gray", 0x00808080}, {"grey", 0x00808080}, {"silver", 0x00C0C0C0},
        {"maroon", 0x00800000}, {"purple", 0x00800080}, {"teal", 0x00008080},
        {"navy", 0x00000080}, {"orange", 0x00FFA500}, {"lime", 0x0000FF00}
    };
    while (length > 0 && (value[0] == ' ' || value[0] == '\t' || value[0] == '\n')) { value++; length--; }
    while (length > 0 && (value[length - 1] == ' ' || value[length - 1] == '\t' || value[length - 1] == '\n')) length--;
    if (length == 4 && value[0] == '#') {
        int r = hex_value(value[1]), g = hex_value(value[2]), b = hex_value(value[3]);
        if (r < 0 || g < 0 || b < 0) return 0;
        *color = ((uint32_t)(r * 17) << 16) | ((uint32_t)(g * 17) << 8) | (uint32_t)(b * 17);
        return 1;
    }
    if (length == 7 && value[0] == '#') {
        uint32_t rgb = 0;
        for (int i = 1; i < 7; i++) {
            int digit = hex_value(value[i]);
            if (digit < 0) return 0;
            rgb = (rgb << 4) | (uint32_t)digit;
        }
        *color = rgb;
        return 1;
    }
    for (uint32_t i = 0; i < sizeof(named) / sizeof(named[0]); i++) {
        int name_length = 0;
        while (named[i].name[name_length]) name_length++;
        if (name_length != length) continue;
        int match = 1;
        for (int c = 0; c < length; c++) if (lower_char(value[c]) != named[i].name[c]) match = 0;
        if (match) { *color = named[i].color; return 1; }
    }
    return 0;
}

static void parse_style_declarations(const char *text, int start, int end,
                                     struct browser_style *style, uint8_t *has_color)
{
    int position = start;
    while (position < end) {
        while (position < end && (text[position] == ' ' || text[position] == '\t' ||
                                  text[position] == '\n' || text[position] == ';')) position++;
        int property_start = position;
        while (position < end && text[position] != ':' && text[position] != ';') position++;
        if (position >= end || text[position] != ':') {
            while (position < end && text[position] != ';') position++;
            continue;
        }
        int property_end = position++;
        while (property_end > property_start && text[property_end - 1] == ' ') property_end--;
        int value_start = position;
        while (position < end && text[position] != ';') position++;
        int value_end = position;
        uint32_t parsed_color;
        int property_length = property_end - property_start;
        if ((property_length == 5 && slice_equal_nocase(text, property_start, property_length, "color")) &&
            parse_color_value(text + value_start, value_end - value_start, &parsed_color)) {
            style->color = parsed_color;
            *has_color = 1;
        } else if (((property_length == 16 && slice_equal_nocase(text, property_start, property_length, "background-color")) ||
                (property_length == 10 && slice_equal_nocase(text, property_start, property_length, "background"))) &&
                   parse_color_value(text + value_start, value_end - value_start, &parsed_color)) {
            style->background = parsed_color;
            style->has_background = 1;
        } else if (property_length == 11 && slice_equal_nocase(text, property_start, property_length, "font-weight")) {
            int vw = value_end - value_start;
            int n = 0;
            int has_digits = 0;
            for (int v = value_start; v < value_end; v++) {
                char cc = text[v];
                if (cc >= '0' && cc <= '9') { n = n * 10 + (cc - '0'); has_digits = 1; }
            }
            if (has_digits) {
                if (n >= 600) style->bold = 1;
                else if (n <= 500) style->bold = 0;
            } else if (vw >= 4 && slice_equal_nocase(text, value_start, 4, "bold")) {
                style->bold = 1;
            } else if (vw >= 6 && slice_equal_nocase(text, value_start, 6, "normal")) {
                style->bold = 0;
            }
        } else if (property_length == 9 && slice_equal_nocase(text, property_start, property_length, "font-size")) {
            int n = 0;
            int has_digits = 0;
            for (int v = value_start; v < value_end; v++) {
                char cc = text[v];
                if (cc >= '0' && cc <= '9') { n = n * 10 + (cc - '0'); has_digits = 1; }
            }
            int vlen = value_end - value_start;
            if (has_digits) {
                if (n <= 10) style->rozmiar = 0;
                else if (n <= 14) style->rozmiar = 1;
                else style->rozmiar = 2;
            } else if (slice_equal_nocase(text, value_start, vlen, "xx-small") ||
                       slice_equal_nocase(text, value_start, vlen, "x-small")) {
                style->rozmiar = 0;
            } else if (slice_equal_nocase(text, value_start, vlen, "small") ||
                       slice_equal_nocase(text, value_start, vlen, "medium")) {
                style->rozmiar = 1;
            } else if (slice_equal_nocase(text, value_start, vlen, "large") ||
                       slice_equal_nocase(text, value_start, vlen, "x-large") ||
                       slice_equal_nocase(text, value_start, vlen, "xx-large")) {
                style->rozmiar = 2;
            }
        }
    }
}

static void parse_css_stylesheet(const char *text, int start, int end)
{
    int position = start;
    while (position < end && css_rule_count < BROWSER_CSS_RULES) {
        while (position < end && (text[position] == ' ' || text[position] == '\t' ||
                                  text[position] == '\n' || text[position] == '}')) position++;
        int selector_start = position;
        while (position < end && text[position] != '{') position++;
        if (position >= end) break;
        int selector_end = position++;
        while (selector_end > selector_start && text[selector_end - 1] == ' ') selector_end--;
        int name_start = selector_start;
        uint8_t selector_kind = 0;
        if (name_start < selector_end && text[name_start] == '.') { selector_kind = 1; name_start++; }
        else if (name_start < selector_end && text[name_start] == '#') { selector_kind = 2; name_start++; }
        int name_end = name_start;
        while (name_end < selector_end && text[name_end] != ' ' && text[name_end] != '.' &&
               text[name_end] != '#' && text[name_end] != ':' && text[name_end] != ',') name_end++;
        int name_length = name_end - name_start;
        int declarations_end = position;
        while (declarations_end < end && text[declarations_end] != '}') declarations_end++;
        if (name_length > 0 && name_length < (int)sizeof(css_rules[0].selector)) {
            struct browser_css_rule *rule = &css_rules[css_rule_count++];
            for (int i = 0; i < name_length; i++) rule->selector[i] = (char)lower_char(text[name_start + i]);
            rule->selector[name_length] = 0;
            rule->selector_kind = selector_kind;
            rule->style.color = 0x001E293B;
            rule->style.background = 0x00FFFFFF;
            rule->style.has_background = 0;
            rule->style.bold = 0;
            rule->style.rozmiar = 0;
            rule->has_color = 0;
            parse_style_declarations(text, position, declarations_end, &rule->style, &rule->has_color);
        }
        position = declarations_end < end ? declarations_end + 1 : end;
    }
}

static int append_page_character(char c, int *output, uint32_t color, uint32_t background,
                                 uint8_t bold, uint8_t rozmiar, uint8_t align, uint32_t line_y, uint32_t line_height)
{
    if (*output >= BROWSER_PAGE_MAX - 1) return 0;
    page[*output] = c;
    page_colors[*output] = color;
    page_backgrounds[*output] = background;
    page_bold[*output] = bold;
    page_rozmiar[*output] = rozmiar;
    page_align[*output] = align;
    page_line_y[*output] = line_y;
    page_line_height[*output] = line_height;
    (*output)++;
    return 1;
}

static int slice_match_nocase(const char *text, int start, int length, const char *word)
{
    return slice_equal_nocase(text, start, length, word);
}

static uint32_t wysokosc_linii_dla_rozmiaru(uint8_t rozmiar)
{
    if (rozmiar == 0) return 8;
    return 16;
}

static void create_field(uint8_t type, const char *value, int width, const char *action, uint8_t method_get, int page_start, uint32_t page_width)
{
    if (field_count >= BROWSER_FIELDS_MAX) return;
    struct browser_field *f = &fields[field_count++];
    f->x = 0; f->y = 0; f->width = width; f->height = 8;
    f->type = type; f->focused = 0; f->cursor = 0;
    f->page_start = (uint32_t)page_start;
    f->page_width = page_width;
    copy_text(f->action, sizeof(f->action), action ? action : current_form_action);
    f->method_get = method_get ? current_form_method_get : 1;
    copy_text(f->value, sizeof(f->value), value ? value : "");
    f->cursor = 0;
    while (f->value[f->cursor]) f->cursor++;
}

/* ------------------------------------------------------------------ */
/*  Obrazy BMP i GIF (do Full HD)                                     */
/* ------------------------------------------------------------------ */

/* Surowy plik obrazu: 1920x1080x32bpp BMP = 8,3 MB + naglowki.
 * Bufory umieszczone poza .bss (powyzej obszaru tapety 0x02000000-0x03200000),
 * zeby .bss nie przekraczalo 0x02000000 i nie kolidowalo ze stosem ani tapeta.
 *
 * Uklad pamieci (od 0x03400000):
 *   [raw 9 MB][pixels 740x460x4 = 1,3 MB][indeksy GIF 1920x1080 = 2 MB]
 * Koniec: ok. 0x04047000 (~64 MB) - ta pamiec musi byc dostepna. */
#define BROWSER_IMG_RAW_MAX      (9u * 1024u * 1024u)
/* Maksymalny rozmiar obrazu po przeskalowaniu (miesci sie w oknie). */
#define BROWSER_IMG_OUT_W        740
#define BROWSER_IMG_OUT_H        460
#define BROWSER_IMG_RAW_ADRES    0x03400000u
#define BROWSER_IMG_PIXELS_ADRES (BROWSER_IMG_RAW_ADRES + BROWSER_IMG_RAW_MAX)
#define BROWSER_GIF_INDEX_ADRES  (BROWSER_IMG_PIXELS_ADRES + (uint32_t)BROWSER_IMG_OUT_W * BROWSER_IMG_OUT_H * 4u)
#define BROWSER_GIF_INDEX_MAX    (1920u * 1080u)

static uint8_t  *const img_raw = (uint8_t *)BROWSER_IMG_RAW_ADRES;
static uint32_t *const browser_img_pixels = (uint32_t *)BROWSER_IMG_PIXELS_ADRES;
static uint8_t  *const gif_index = (uint8_t *)BROWSER_GIF_INDEX_ADRES;
static int browser_img_width = 0;
static int browser_img_height = 0;
static int is_image_page = 0;

static uint16_t bmp_u16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t bmp_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint32_t bmp_read_pixel(const uint8_t *row, int x, uint16_t bpp, int rgb565,
                               const uint8_t *pal, uint32_t pal_n)
{
    if (bpp == 24) {
        const uint8_t *p = row + x * 3;
        return ((uint32_t)p[2] << 16) | ((uint32_t)p[1] << 8) | (uint32_t)p[0];
    }
    if (bpp == 32) {
        const uint8_t *p = row + x * 4;
        return ((uint32_t)p[2] << 16) | ((uint32_t)p[1] << 8) | (uint32_t)p[0];
    }
    if (bpp == 16) {
        uint32_t v = bmp_u16(row + x * 2), r, g, b;
        if (rgb565) {
            r = (v >> 11) & 0x1F; g = (v >> 5) & 0x3F; b = v & 0x1F;
            r = (r << 3) | (r >> 2); g = (g << 2) | (g >> 4); b = (b << 3) | (b >> 2);
        } else {
            r = (v >> 10) & 0x1F; g = (v >> 5) & 0x1F; b = v & 0x1F;
            r = (r << 3) | (r >> 2); g = (g << 3) | (g >> 2); b = (b << 3) | (b >> 2);
        }
        return (r << 16) | (g << 8) | b;
    }
    {
        uint32_t idx = row[x];                  /* 8 bpp */
        if (idx < pal_n) {
            const uint8_t *p = pal + idx * 4;
            return ((uint32_t)p[2] << 16) | ((uint32_t)p[1] << 8) | (uint32_t)p[0];
        }
    }
    return 0x00FFFFFF;
}

/* Dekoduje BMP i skaluje go w dol (z zachowaniem proporcji) do max_w x max_h.
 * Kazdy piksel wyjsciowy to srednia z odpowiadajacego mu prostokata zrodla,
 * dzieki czemu Full HD zmniejszony do ~740 px nie ma aliasingu. */
static int parse_bmp_data(const uint8_t *f, uint32_t size, uint32_t *out,
                          int *out_w, int *out_h, int max_w, int max_h)
{
    if (size < 54 || f[0] != 'B' || f[1] != 'M') return 0;

    uint32_t data_off = bmp_u32(f + 10);
    uint32_t dib_size = bmp_u32(f + 14);
    if (dib_size < 40) return 0;

    int32_t width = (int32_t)bmp_u32(f + 18);
    int32_t height = (int32_t)bmp_u32(f + 22);
    uint16_t planes = bmp_u16(f + 26);
    uint16_t bpp = bmp_u16(f + 28);
    uint32_t compression = bmp_u32(f + 30);
    uint32_t colors_used = bmp_u32(f + 46);

    if (width <= 0 || height == 0 || planes != 1) return 0;
    int top_down = height < 0;
    int abs_h = top_down ? -height : height;
    if (width > 4096 || abs_h > 4096) return 0;

    if (bpp != 8 && bpp != 16 && bpp != 24 && bpp != 32) return 0;
    if (compression != 0 && !(compression == 3 && (bpp == 16 || bpp == 32))) return 0;

    uint32_t row_stride = (((uint32_t)width * bpp + 31u) / 32u) * 4u;
    uint32_t data_bytes = row_stride * (uint32_t)abs_h;
    if (data_off >= size || data_bytes > size - data_off) return 0;   /* plik niepelny */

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

    /* wspolna skala: bez powiekszania i bez znieksztalcen */
    int tw = width, th = abs_h;
    if (tw > max_w) { th = (int)((uint32_t)th * (uint32_t)max_w / (uint32_t)tw); tw = max_w; }
    if (th > max_h) { tw = (int)((uint32_t)tw * (uint32_t)max_h / (uint32_t)th); th = max_h; }
    if (tw < 1) tw = 1;
    if (th < 1) th = 1;
    *out_w = tw;
    *out_h = th;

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
                    uint32_t c = bmp_read_pixel(row, sx, bpp, rgb565, pal, pal_n);
                    r += (c >> 16) & 0xFF;
                    g += (c >> 8) & 0xFF;
                    b += c & 0xFF;
                }
            }
            uint32_t n = (uint32_t)(sx1 - sx0) * (uint32_t)(sy1 - sy0);
            out[(uint32_t)y * (uint32_t)tw + (uint32_t)x] =
                ((r / n) << 16) | ((g / n) << 8) | (b / n);
        }
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/*  GIF (pierwsza klatka, GIF87a/GIF89a, przeplot, przezroczystosc)   */
/* ------------------------------------------------------------------ */

struct gif_reader {
    const uint8_t *p;
    const uint8_t *end;
    uint32_t block_left;
    uint32_t bitbuf;
    int bitcnt;
    int done;
};

static uint16_t gif_prefix[4096];
static uint8_t  gif_suffix[4096];
static uint8_t  gif_stack[4097];

/* Kolejny bajt danych LZW z ciagu pod-blokow; -1 po terminatorze lub koncu pliku. */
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

/* Pomija ciag pod-blokow; zwraca wskaznik za terminatorem lub 0 przy bledzie. */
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

/* Dekompresja LZW do out[0..out_n). Zwraca liczbe zdekodowanych pikseli. */
static uint32_t gif_lzw_decode(struct gif_reader *r, int min_code, uint8_t *out, uint32_t out_n)
{
    if (min_code < 2 || min_code > 8) return 0;
    uint32_t clear = 1u << min_code;
    uint32_t eoi = clear + 1;
    uint32_t next = clear + 2;
    int code_size = min_code + 1;
    int prev = -1;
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

        if (code == clear) {
            code_size = min_code + 1;
            next = clear + 2;
            prev = -1;
            continue;
        }
        if (code == eoi) break;

        if (prev < 0) {
            if (code >= clear) return pos;      /* uszkodzony strumien */
            out[pos++] = (uint8_t)code;
            first = (uint8_t)code;
            prev = (int)code;
            continue;
        }

        int sp = 0;
        uint32_t cur = code;
        if (code >= next) {
            if (code > next) return pos;        /* uszkodzony strumien */
            gif_stack[sp++] = first;            /* przypadek KwKwK */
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
    return pos;
}

/* Wiersz zapisany liniowo w strumieniu dla wiersza y obrazu przeplatanego. */
static int gif_linear_row(int y, int h)
{
    int c1 = (h + 7) / 8;
    int c2 = (h + 3) / 8;
    int c3 = (h + 1) / 4;
    if ((y & 7) == 0) return y / 8;
    if ((y & 7) == 4) return c1 + y / 8;
    if ((y & 3) == 2) return c1 + c2 + y / 4;
    return c1 + c2 + c3 + y / 2;
}

/* Dekoduje pierwsza klatke GIF i skaluje ja (usrednianie) do max_w x max_h. */
static int parse_gif_data(const uint8_t *f, uint32_t size, uint32_t *out,
                          int *out_w, int *out_h, int max_w, int max_h)
{
    if (size < 13) return 0;
    if (!(f[0] == 'G' && f[1] == 'I' && f[2] == 'F' && f[3] == '8' &&
          (f[4] == '7' || f[4] == '9') && f[5] == 'a')) return 0;

    int screen_w = (int)bmp_u16(f + 6);
    int screen_h = (int)bmp_u16(f + 8);
    uint8_t packed = f[10];
    const uint8_t *p = f + 13;
    const uint8_t *end = f + size;
    uint32_t pal[256];
    for (int i = 0; i < 256; i++) pal[i] = 0;

    if (packed & 0x80) {
        uint32_t n = 2u << (packed & 7);
        if ((uint32_t)(end - p) < n * 3u) return 0;
        for (uint32_t i = 0; i < n; i++)
            pal[i] = ((uint32_t)p[i * 3] << 16) | ((uint32_t)p[i * 3 + 1] << 8) | (uint32_t)p[i * 3 + 2];
        p += n * 3u;
    }

    int transparent = -1;
    while (p < end) {
        uint8_t block = *p++;
        if (block == 0x3B) return 0;            /* koniec pliku bez obrazu */
        if (block == 0x21) {                    /* rozszerzenie */
            if (p >= end) return 0;
            uint8_t label = *p++;
            if (label == 0xF9 && (uint32_t)(end - p) >= 5 && p[0] == 4)
                transparent = (p[1] & 1) ? (int)p[4] : -1;
            p = gif_skip_blocks(p, end);
            if (!p) return 0;
            continue;
        }
        if (block != 0x2C) return 0;

        /* deskryptor obrazu */
        if ((uint32_t)(end - p) < 9) return 0;
        int left = (int)bmp_u16(p);
        int top = (int)bmp_u16(p + 2);
        int iw = (int)bmp_u16(p + 4);
        int ih = (int)bmp_u16(p + 6);
        uint8_t ipacked = p[8];
        p += 9;
        if (iw <= 0 || ih <= 0 || iw > 4096 || ih > 4096) return 0;
        if ((uint32_t)iw * (uint32_t)ih > BROWSER_GIF_INDEX_MAX) return 0;

        if (ipacked & 0x80) {
            uint32_t n = 2u << (ipacked & 7);
            if ((uint32_t)(end - p) < n * 3u) return 0;
            for (uint32_t i = 0; i < n; i++)
                pal[i] = ((uint32_t)p[i * 3] << 16) | ((uint32_t)p[i * 3 + 1] << 8) | (uint32_t)p[i * 3 + 2];
            p += n * 3u;
        }
        int interlaced = (ipacked & 0x40) != 0;

        if (p >= end) return 0;
        int min_code = *p++;
        struct gif_reader r;
        r.p = p; r.end = end; r.block_left = 0; r.bitbuf = 0; r.bitcnt = 0; r.done = 0;

        uint32_t total = (uint32_t)iw * (uint32_t)ih;
        uint32_t got = gif_lzw_decode(&r, min_code, gif_index, total);
        if (got == 0) return 0;
        for (uint32_t i = got; i < total; i++) gif_index[i] = 0;   /* obciety plik */

        /* plotno = ekran logiczny (rozszerzony, gdy klatka wystaje) */
        int cw = screen_w, ch = screen_h;
        if (cw < left + iw) cw = left + iw;
        if (ch < top + ih) ch = top + ih;
        if (cw <= 0 || ch <= 0 || cw > 4096 || ch > 4096) return 0;

        int tw = cw, th = ch;
        if (tw > max_w) { th = (int)((uint32_t)th * (uint32_t)max_w / (uint32_t)tw); tw = max_w; }
        if (th > max_h) { tw = (int)((uint32_t)tw * (uint32_t)max_h / (uint32_t)th); th = max_h; }
        if (tw < 1) tw = 1;
        if (th < 1) th = 1;
        *out_w = tw;
        *out_h = th;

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

                uint32_t r_sum = 0, g_sum = 0, b_sum = 0;
                for (int sy = sy0; sy < sy1; sy++) {
                    int fy = sy - top;
                    int in_row = fy >= 0 && fy < ih;
                    uint32_t row_off = 0;
                    if (in_row) {
                        int lin = interlaced ? gif_linear_row(fy, ih) : fy;
                        row_off = (uint32_t)lin * (uint32_t)iw;
                    }
                    for (int sx = sx0; sx < sx1; sx++) {
                        uint32_t c = 0x00FFFFFF;          /* tlo / przezroczystosc = biel */
                        int fx = sx - left;
                        if (in_row && fx >= 0 && fx < iw) {
                            uint32_t idx = gif_index[row_off + (uint32_t)fx];
                            if ((int)idx != transparent) c = pal[idx];
                        }
                        r_sum += (c >> 16) & 0xFF;
                        g_sum += (c >> 8) & 0xFF;
                        b_sum += c & 0xFF;
                    }
                }
                uint32_t n = (uint32_t)(sx1 - sx0) * (uint32_t)(sy1 - sy0);
                out[(uint32_t)y * (uint32_t)tw + (uint32_t)x] =
                    ((r_sum / n) << 16) | ((g_sum / n) << 8) | (b_sum / n);
            }
        }
        return 1;                                 /* tylko pierwsza klatka */
    }
    return 0;
}

static void page_from_response(int response_length)
{
    is_image_page = 0;
    int output = 0;
    int in_script = 0;
    int in_style = 0;
    int anchor_active = 0;
    int anchor_start = 0;
    int style_depth = 0;
    struct browser_style current_style = {0};
    current_style.color = 0x001E293B;
    current_style.background = 0x00FFFFFF;
    struct browser_style style_stack[BROWSER_STYLE_DEPTH];
    char tag_stack[BROWSER_STYLE_DEPTH][16];
    char anchor_url[256];

    page[0] = 0;
    page_title[0] = 0;
    css_init();
    js_init();
    js_elem_count = 0;
    link_count = 0;
    css_rule_count = 0;
    field_count = 0;
    focused_field = -1;
    page_background = 0x00FFFFFF;
    page_scroll_y = 0;
    current_form_action[0] = 0;
    current_form_method_get = 1;
    uint32_t current_line_y = 0;
    uint32_t current_line_height = 8;
    int char_x = 0;
    int body = 0;
    while (body + 3 < response_length) {
        if (response[body] == '\r' && response[body + 1] == '\n' &&
            response[body + 2] == '\r' && response[body + 3] == '\n') {
            body += 4;
            break;
        }
        body++;
    }
    if (body >= response_length) {
        copy_text(page, sizeof(page), response);
        for (int i = 0; page[i] && i < BROWSER_PAGE_MAX; i++) {
            page_colors[i] = current_style.color;
            page_backgrounds[i] = current_style.background;
            page_bold[i] = current_style.bold;
            page_rozmiar[i] = current_style.rozmiar;
            page_line_y[i] = current_line_y;
            page_line_height[i] = wysokosc_linii_dla_rozmiaru(current_style.rozmiar);
        }
        return;
    }

    for (int i = body; i < response_length && output + 2 < BROWSER_PAGE_MAX; i++) {
        char c = response[i];
        if (c == '<') {
            int tag_start = i + 1;
            int closing = response[tag_start] == '/';
            if (closing) tag_start++;
            if (!closing && tag_start + 2 < response_length &&
                response[tag_start] == '!' && response[tag_start + 1] == '-' && response[tag_start + 2] == '-') {
                int k = tag_start + 3;
                while (k + 2 < response_length &&
                       !(response[k] == '-' && response[k + 1] == '-' && response[k + 2] == '>')) k++;
                i = (k + 2 < response_length) ? k + 2 : response_length;
                continue;
            }
            int tag_end = tag_start;
            while (tag_end < response_length && response[tag_end] != '>') tag_end++;
            int name_end = tag_start;
            while (name_end < tag_end && response[name_end] != ' ' && response[name_end] != '\t' &&
                   response[name_end] != '/' && response[name_end] != '\n') name_end++;
            int name_length = name_end - tag_start;
            char tag[16];
            if (name_length >= (int)sizeof(tag)) name_length = sizeof(tag) - 1;
            for (int n = 0; n < name_length; n++) tag[n] = (char)lower_char(response[tag_start + n]);
            tag[name_length] = 0;

            if (text_equal_nocase(tag, "style")) {
                if (closing) in_style = 0;
                else {
                    int close_tag = tag_end + 1;
                    while (close_tag + 7 < response_length &&
                           !(response[close_tag] == '<' && response[close_tag + 1] == '/' &&
                             slice_equal_nocase(response, close_tag + 2, 5, "style"))) close_tag++;
                    parse_css_stylesheet(response, tag_end + 1, close_tag);
                    css_parse_stylesheet(response + tag_end + 1, close_tag - (tag_end + 1));
                    in_style = 1;
                }
                i = tag_end;
                continue;
            }
            if (in_style) { i = tag_end; continue; }

            /* <title>...</title>: tytul trafia do nazwy karty, nie do tresci strony */
            if (text_equal_nocase(tag, "title")) {
                if (!closing) {
                    int t_start = tag_end + 1;
                    int t_end = t_start;
                    while (t_end + 7 < response_length &&
                           !(response[t_end] == '<' && response[t_end + 1] == '/' &&
                             slice_equal_nocase(response, t_end + 2, 5, "title"))) t_end++;
                    int tn = 0;
                    int last_space = 1;
                    for (int k = t_start; k < t_end && tn < (int)sizeof(page_title) - 1; k++) {
                        unsigned char tc = (unsigned char)response[k];
                        if (tc == ' ' || tc == '\t' || tc == '\n' || tc == '\r') {
                            if (!last_space) { page_title[tn++] = ' '; last_space = 1; }
                        } else if (tc >= 32 && tc < 127) {
                            page_title[tn++] = (char)tc;
                            last_space = 0;
                        }
                    }
                    while (tn > 0 && page_title[tn - 1] == ' ') tn--;
                    page_title[tn] = 0;
                    int close_end = t_end;
                    while (close_end < response_length && response[close_end] != '>') close_end++;
                    i = close_end;
                } else {
                    i = tag_end;
                }
                continue;
            }

            if (text_equal_nocase(tag, "script")) {
                if (closing) { in_script = 0; i = tag_end; continue; }
                int s_start = tag_end + 1;
                int s_end = s_start;
                int found = 0;
                while (s_end + 8 <= response_length) {
                    if (response[s_end] == '<' && response[s_end + 1] == '/' &&
                        slice_equal_nocase(response, s_end + 2, 6, "script")) { found = 1; break; }
                    s_end++;
                }
                if (!found) { i = response_length; continue; }   /* niezamkniety skrypt */
                int js_len = s_end - s_start;
                if (js_len > 0 && js_len < 2048) {
                    static char js_buf[2048];
                    int jn = 0;
                    while (s_start < s_end && jn < 2047) js_buf[jn++] = response[s_start++];
                    js_buf[jn] = 0;
                    js_run(js_buf, jn);
                }
                int close_end = s_end;
                while (close_end < response_length && response[close_end] != '>') close_end++;
                i = close_end;      /* petla zrobi i++ i przejdzie za '>' */
                in_script = 0;      /* tekst po </script> nie jest juz gubiony */
                continue;
            }

            if (closing) {
                if (text_equal_nocase(tag, "a") && anchor_active) {
                    if (link_count < BROWSER_LINKS_MAX && output > anchor_start) {
                        links[link_count].start = (uint16_t)anchor_start;
                        links[link_count].end = (uint16_t)output;
                        copy_text(links[link_count].url, sizeof(links[link_count].url), anchor_url);
                        link_count++;
                    }
                    anchor_active = 0;
                }
                if (text_equal_nocase(tag, "form")) {
                    current_form_action[0] = 0;
                    current_form_method_get = 1;
                }
                for (int depth = style_depth - 1; depth >= 0; depth--) {
                    if (text_equal_nocase(tag_stack[depth], tag)) {
                        current_style = style_stack[depth];
                        style_depth = depth;
                        break;
                    }
                }
            } else {
                int block_tag = text_equal_nocase(tag, "br") || text_equal_nocase(tag, "p") ||
                                text_equal_nocase(tag, "div") || text_equal_nocase(tag, "li") ||
                                text_equal_nocase(tag, "h1") || text_equal_nocase(tag, "h2") ||
                                text_equal_nocase(tag, "h3") || text_equal_nocase(tag, "h4") ||
                                text_equal_nocase(tag, "h5") || text_equal_nocase(tag, "h6") ||
                                text_equal_nocase(tag, "tr") || text_equal_nocase(tag, "blockquote") ||
                                text_equal_nocase(tag, "pre") || text_equal_nocase(tag, "center");
                if (block_tag && output > 0 && page[output - 1] != '\n')
                    append_page_character('\n', &output, current_style.color, current_style.background, current_style.bold, current_style.rozmiar, current_style.text_align, current_line_y, current_line_height);
                if (text_equal_nocase(tag, "li"))
                    append_page_character(BULLET_MARKER, &output, current_style.color, current_style.background, current_style.bold, current_style.rozmiar, current_style.text_align, current_line_y, current_line_height);
                if (text_equal_nocase(tag, "hr")) {
                    append_page_character('\n', &output, current_style.color, current_style.background, current_style.bold, current_style.rozmiar, current_style.text_align, current_line_y, current_line_height);
                    current_line_y += current_line_height;
                    current_line_height = 8;
                    append_page_character('\x01', &output, current_style.color, current_style.background, current_style.bold, current_style.rozmiar, current_style.text_align, current_line_y, current_line_height);
                    append_page_character('\n', &output, current_style.color, current_style.background, current_style.bold, current_style.rozmiar, current_style.text_align, current_line_y, current_line_height);
                    current_line_y += current_line_height;
                    current_line_height = 8;
                }
                int skip_style = text_equal_nocase(tag, "br") || text_equal_nocase(tag, "hr") ||
                                 text_equal_nocase(tag, "img") || text_equal_nocase(tag, "meta") ||
                                 text_equal_nocase(tag, "link") || text_equal_nocase(tag, "input") ||
                                 text_equal_nocase(tag, "form") || text_equal_nocase(tag, "button") ||
                                 text_equal_nocase(tag, "textarea") || text_equal_nocase(tag, "select");
                if (style_depth < BROWSER_STYLE_DEPTH && !skip_style) {
                    style_stack[style_depth] = current_style;
                    copy_text(tag_stack[style_depth], sizeof(tag_stack[style_depth]), tag);
                    style_depth++;
                }
                int has_tag_color = 0;
                for (uint32_t rule_index = 0; rule_index < css_rule_count; rule_index++) {
                    if (css_rules[rule_index].selector_kind != 0 ||
                        !text_equal_nocase(css_rules[rule_index].selector, tag)) continue;
                    if (css_rules[rule_index].has_color) {
                        current_style.color = css_rules[rule_index].style.color;
                        has_tag_color = 1;
                    }
                    if (css_rules[rule_index].style.has_background) {
                        current_style.background = css_rules[rule_index].style.background;
                        current_style.has_background = 1;
                    }
                }
                if (text_equal_nocase(tag, "a") && !has_tag_color) current_style.color = 0x000000FF;
                if (text_equal_nocase(tag, "b") || text_equal_nocase(tag, "strong")) current_style.bold = 1;
                if (text_equal_nocase(tag, "h1") || text_equal_nocase(tag, "h2")) current_style.rozmiar = 2;
                else if (text_equal_nocase(tag, "h3")) current_style.rozmiar = 1;

                int class_start = -1, class_length = 0, id_start = -1, id_length = 0;
                char type_value[16] = {0};
                char val_value[128] = {0}; int val_length = 0;
                char action_value[256] = {0}; int action_length = 0;
                char method_value[16] = {0}; int method_length = 0;
                int attribute = name_end;
                while (attribute < tag_end) {
                    while (attribute < tag_end && (response[attribute] == ' ' || response[attribute] == '\t' || response[attribute] == '/')) attribute++;
                    int attribute_start = attribute;
                    while (attribute < tag_end && response[attribute] != '=' && response[attribute] != ' ' && response[attribute] != '\t') attribute++;
                    int attribute_length = attribute - attribute_start;
                    while (attribute < tag_end && (response[attribute] == ' ' || response[attribute] == '\t')) attribute++;
                    if (attribute >= tag_end || response[attribute] != '=') { while (attribute < tag_end && response[attribute] != ' ') attribute++; continue; }
                    attribute++;
                    while (attribute < tag_end && (response[attribute] == ' ' || response[attribute] == '\t')) attribute++;
                    if (attribute >= tag_end) continue;
                    int vs, ve;
                    if (response[attribute] == '\'' || response[attribute] == '"') {
                        char quote = response[attribute++];
                        vs = attribute;
                        while (attribute < tag_end && response[attribute] != quote) attribute++;
                        ve = attribute;
                        if (attribute < tag_end) attribute++;
                    } else {
                        vs = attribute;
                        while (attribute < tag_end && response[attribute] != ' ' &&
                               response[attribute] != '\t' && response[attribute] != '/') attribute++;
                        ve = attribute;
                    }
                    int val_len = ve - vs;
                    if (slice_match_nocase(response, attribute_start, attribute_length, "style")) {
                        uint8_t inline_color = 0;
                        parse_style_declarations(response, vs, ve, &current_style, &inline_color);
                    } else if (slice_match_nocase(response, attribute_start, attribute_length, "class")) {
                        class_start = vs; class_length = val_len;
                    } else if (slice_match_nocase(response, attribute_start, attribute_length, "id")) {
                        id_start = vs; id_length = val_len;
                    } else if (slice_match_nocase(response, attribute_start, attribute_length, "color") ||
                               slice_match_nocase(response, attribute_start, attribute_length, "bgcolor")) {
                        uint32_t color_value;
                        if (parse_color_value(response + vs, val_len, &color_value)) {
                            if (slice_match_nocase(response, attribute_start, attribute_length, "color")) current_style.color = color_value;
                            else { current_style.background = color_value; current_style.has_background = 1; }
                        }
                    } else if (slice_match_nocase(response, attribute_start, attribute_length, "href") &&
                               text_equal_nocase(tag, "a")) {
                        if (val_len > 0 && val_len < (int)sizeof(anchor_url)) {
                            for (int url_index = 0; url_index < val_len; url_index++) anchor_url[url_index] = response[vs + url_index];
                            anchor_url[val_len] = 0;
                            anchor_start = output;
                            anchor_active = 1;
                        }
                    } else if (slice_match_nocase(response, attribute_start, attribute_length, "action") &&
                               text_equal_nocase(tag, "form")) {
                        if (val_len > 0 && val_len < (int)sizeof(action_value)) {
                            for (int k = 0; k < val_len; k++) action_value[k] = response[vs + k];
                            action_value[val_len] = 0; action_length = val_len;
                        }
                    } else if (slice_match_nocase(response, attribute_start, attribute_length, "method") &&
                               text_equal_nocase(tag, "form")) {
                        if (val_len > 0 && val_len < (int)sizeof(method_value)) {
                            for (int k = 0; k < val_len; k++) method_value[k] = (char)lower_char(response[vs + k]);
                            method_value[val_len] = 0; method_length = val_len;
                        }
                    } else if (slice_match_nocase(response, attribute_start, attribute_length, "type") &&
                               (text_equal_nocase(tag, "input") || text_equal_nocase(tag, "button"))) {
                        if (val_len > 0 && val_len < (int)sizeof(type_value)) {
                            for (int k = 0; k < val_len; k++) type_value[k] = (char)lower_char(response[vs + k]);
                            type_value[val_len] = 0;
                        }
                    } else if (slice_match_nocase(response, attribute_start, attribute_length, "value") &&
                               (text_equal_nocase(tag, "input") || text_equal_nocase(tag, "button"))) {
                        if (val_len > 0 && val_len < (int)sizeof(val_value)) {
                            for (int k = 0; k < val_len; k++) val_value[k] = response[vs + k];
                            val_value[val_len] = 0; val_length = val_len;
                        }
                    }
                }
                if (id_start >= 0 && id_length > 0 && id_length < 64) {
                    char id_buf[64];
                    for (int k = 0; k < id_length; k++) id_buf[k] = response[id_start + k];
                    id_buf[id_length] = 0;
                    js_note_element(tag, id_buf, output);
                }
                if (text_equal_nocase(tag, "form") && !closing) {
                    if (action_length > 0) copy_text(current_form_action, sizeof(current_form_action), action_value);
                    else current_form_action[0] = 0;
                    current_form_method_get = (method_length > 0 && text_equal_nocase(method_value, "post")) ? 0 : 1;
                }
                if (text_equal_nocase(tag, "input") || text_equal_nocase(tag, "button")) {
                    uint8_t is_submit = text_equal_nocase(type_value, "submit") || text_equal_nocase(type_value, "button") ||
                                        text_equal_nocase(tag, "button");
                    if (is_submit) {
                        int btn_width = val_length > 0 ? val_length + 4 : 10;
                        if (btn_width > 30) btn_width = 30;
                        create_field(1, val_value, btn_width, action_value, current_form_method_get, output, (uint32_t)btn_width);
                        append_page_character(FIELD_MARKER, &output, current_style.color, current_style.background, current_style.bold, current_style.rozmiar, current_style.text_align, current_line_y, current_line_height);
                        for (int w = 1; w < btn_width; w++) {
                            if (output + 1 < BROWSER_PAGE_MAX) { page[output] = ' '; page_colors[output] = current_style.color; page_backgrounds[output] = current_style.background; page_bold[output] = current_style.bold; page_rozmiar[output] = current_style.rozmiar; page_line_y[output] = current_line_y; page_line_height[output] = current_line_height; output++; }
                        }
                    } else {
                        int txt_width = 20;
                        create_field(0, val_value, txt_width, action_value, current_form_method_get, output, (uint32_t)txt_width);
                        append_page_character(FIELD_MARKER, &output, current_style.color, current_style.background, current_style.bold, current_style.rozmiar, current_style.text_align, current_line_y, current_line_height);
                        for (int w = 1; w < txt_width; w++) {
                            if (output + 1 < BROWSER_PAGE_MAX) { page[output] = ' '; page_colors[output] = current_style.color; page_backgrounds[output] = current_style.background; page_bold[output] = current_style.bold; page_rozmiar[output] = current_style.rozmiar; page_line_y[output] = current_line_y; page_line_height[output] = current_line_height; output++; }
                        }
                    }
                }
                for (uint32_t rule_index = 0; rule_index < css_rule_count; rule_index++) {
                    struct browser_css_rule *rule = &css_rules[rule_index];
                    int matches = (rule->selector_kind == 1 && class_start >= 0 &&
                                   slice_contains_word_nocase(response, class_start, class_length, rule->selector)) ||
                                  (rule->selector_kind == 2 && id_start >= 0 &&
                                   slice_equal_nocase(response, id_start, id_length, rule->selector));
                    if (!matches) continue;
                    if (rule->has_color) current_style.color = rule->style.color;
                    if (rule->style.has_background) {
                        current_style.background = rule->style.background;
                        current_style.has_background = 1;
                    }
                }
                {
                    char class_buf[32] = {0};
                    char id_buf[64] = {0};
                    if (class_start >= 0 && class_length > 0 && class_length < 32) {
                        for (int k = 0; k < class_length; k++) class_buf[k] = response[class_start + k];
                        class_buf[class_length] = 0;
                    }
                    if (id_start >= 0 && id_length > 0 && id_length < 64) {
                        for (int k = 0; k < id_length; k++) id_buf[k] = response[id_start + k];
                        id_buf[id_length] = 0;
                    }
                    struct browser_style cs;
                    css_compute(tag, class_start >= 0 ? class_buf : 0, id_start >= 0 ? id_buf : 0, "", &cs);
                    if (cs.has_border_color) { current_style.border_color = cs.border_color; current_style.has_border_color = 1; }
                    if (cs.has_border_width) { current_style.border_width = cs.border_width; current_style.has_border_width = 1; }
                    if (cs.has_padding) { current_style.padding = cs.padding; current_style.has_padding = 1; }
                    if (cs.has_margin) { current_style.margin = cs.margin; current_style.has_margin = 1; }
                    if (cs.has_width) { current_style.width = cs.width; current_style.has_width = 1; }
                    if (cs.has_cursor) { copy_text(current_style.cursor, sizeof(current_style.cursor), cs.cursor); current_style.has_cursor = 1; }
                    current_style.text_align = cs.text_align;
                    current_style.display = cs.display;
                }
                if (text_equal_nocase(tag, "body") && current_style.has_background)
                    page_background = current_style.background;
            }
            i = tag_end;
            continue;
        }
        if (in_script || in_style) continue;
        if (c == '\r') continue;
        if (c == '&') {
            if (starts_with(&response[i], "&nbsp;")) { append_page_character(' ', &output, current_style.color, current_style.background, current_style.bold, current_style.rozmiar, current_style.text_align, current_line_y, current_line_height); current_line_height = current_line_height > wysokosc_linii_dla_rozmiaru(current_style.rozmiar) ? current_line_height : wysokosc_linii_dla_rozmiaru(current_style.rozmiar); i += 5; continue; }
            if (starts_with(&response[i], "&amp;")) { append_page_character('&', &output, current_style.color, current_style.background, current_style.bold, current_style.rozmiar, current_style.text_align, current_line_y, current_line_height); current_line_height = current_line_height > wysokosc_linii_dla_rozmiaru(current_style.rozmiar) ? current_line_height : wysokosc_linii_dla_rozmiaru(current_style.rozmiar); i += 4; continue; }
            if (starts_with(&response[i], "&lt;")) { append_page_character('<', &output, current_style.color, current_style.background, current_style.bold, current_style.rozmiar, current_style.text_align, current_line_y, current_line_height); current_line_height = current_line_height > wysokosc_linii_dla_rozmiaru(current_style.rozmiar) ? current_line_height : wysokosc_linii_dla_rozmiaru(current_style.rozmiar); i += 3; continue; }
            if (starts_with(&response[i], "&gt;")) { append_page_character('>', &output, current_style.color, current_style.background, current_style.bold, current_style.rozmiar, current_style.text_align, current_line_y, current_line_height); current_line_height = current_line_height > wysokosc_linii_dla_rozmiaru(current_style.rozmiar) ? current_line_height : wysokosc_linii_dla_rozmiaru(current_style.rozmiar); i += 3; continue; }
            if (starts_with(&response[i], "&quot;")) { append_page_character('"', &output, current_style.color, current_style.background, current_style.bold, current_style.rozmiar, current_style.text_align, current_line_y, current_line_height); current_line_height = current_line_height > wysokosc_linii_dla_rozmiaru(current_style.rozmiar) ? current_line_height : wysokosc_linii_dla_rozmiaru(current_style.rozmiar); i += 5; continue; }
        }
        if (c == '\n') {
            if (output > 0 && page[output - 1] != '\n') append_page_character('\n', &output, current_style.color, current_style.background, current_style.bold, current_style.rozmiar, current_style.text_align, current_line_y, current_line_height);
            current_line_y += current_line_height;
            current_line_height = 8;
            char_x = 0;
        } else if ((unsigned char)c >= 32) {
            int cw = znak_szerokosc(current_style.rozmiar);
            if (char_x + cw > 84 * 8) {
                if (output > 0 && page[output - 1] != '\n') append_page_character('\n', &output, current_style.color, current_style.background, current_style.bold, current_style.rozmiar, current_style.text_align, current_line_y, current_line_height);
                current_line_y += current_line_height;
                current_line_height = 8;
                char_x = 0;
            }
            append_page_character(c, &output, current_style.color, current_style.background, current_style.bold, current_style.rozmiar, current_style.text_align, current_line_y, current_line_height);
            current_line_height = current_line_height > wysokosc_linii_dla_rozmiaru(current_style.rozmiar) ? current_line_height : wysokosc_linii_dla_rozmiaru(current_style.rozmiar);
            char_x += cw;
        }
    }
    while (output > 0 && page[output - 1] == '\n') output--;
    page[output] = 0;
}

static int copy_resolved_link(const char *link_url)
{
    const char *base;
    uint32_t output = 0;
    uint32_t host_length = 0;
    uint16_t port = 0;

    if (starts_with(link_url, "https://")) {
        copy_text(address, sizeof(address), link_url);
        return 1;
    }
    if (starts_with(link_url, "http://")) {
        copy_text(address, sizeof(address), link_url);
        return 1;
    }

    base = address;
    browser_use_https = starts_with(base, "https://");
    if (browser_use_https) base += 8;
    else if (starts_with(base, "http://")) base += 7;
    while (base[host_length] && base[host_length] != '/' && base[host_length] != ':' && host_length < 96)
        host_length++;
    if (!host_length || host_length + 10 >= sizeof(address)) return 0;

    const char *after_host = base + host_length;
    port = browser_use_https ? 443 : 80;
    if (*after_host == ':') {
        after_host++;
        uint32_t port_value = 0;
        while (*after_host >= '0' && *after_host <= '9') {
            port_value = port_value * 10 + (uint32_t)(*after_host - '0');
            after_host++;
        }
        if (port_value > 0 && port_value <= 65535) port = (uint16_t)port_value;
    }

    copy_text(address, sizeof(address), browser_use_https ? "https://" : "http://");
    output = browser_use_https ? 8 : 7;
    for (uint32_t i = 0; i < host_length; i++) address[output++] = base[i];
    if (port != (browser_use_https ? 443 : 80)) {
        address[output++] = ':';
        char port_buf[6];
        int pn = 0;
        uint32_t pv = port;
        if (pv == 0) port_buf[pn++] = '0';
        while (pv) { port_buf[pn++] = (char)('0' + pv % 10); pv /= 10; }
        for (int k = pn - 1; k >= 0; k--) address[output++] = port_buf[k];
    }
    if (link_url[0] == '/') {
        while (*link_url && output + 1 < sizeof(address)) address[output++] = *link_url++;
    } else {
        uint32_t base_length = 0;
        while (base[base_length] && base[base_length] != '#' && base_length < 120) base_length++;
        while (base_length && base[base_length - 1] != '/') base_length--;
        for (uint32_t i = host_length; i < base_length && output + 1 < sizeof(address); i++)
            address[output++] = base[i];
        if (output == (browser_use_https ? 8 : 7) + host_length ||
            (output > (browser_use_https ? 8 : 7) + host_length && address[output - 1] != '/'))
            address[output++] = '/';
        while (*link_url && output + 1 < sizeof(address)) address[output++] = *link_url++;
    }
    address[output] = 0;
    address_cursor = 0;
    return 1;
}

static int extract_host_path(char *host, uint32_t host_capacity, char *path, uint32_t path_capacity, uint16_t *port)
{
    const char *cursor = address;
    uint32_t host_length = 0;
    uint32_t path_length = 0;
    browser_use_https = 0;
    if (starts_with(cursor, "http://")) { cursor += 7; }
    else if (starts_with(cursor, "https://")) { cursor += 8; browser_use_https = 1; }
    else return 0;

    while (cursor[host_length] && cursor[host_length] != '/' && cursor[host_length] != ':' &&
           host_length + 1 < host_capacity) {
        host[host_length] = cursor[host_length];
        host_length++;
    }
    host[host_length] = 0;

    *port = browser_use_https ? 443 : 80;

    const char *after_host = cursor + host_length;
    if (*after_host == ':') {
        after_host++;
        uint32_t port_value = 0;
        while (*after_host >= '0' && *after_host <= '9') {
            port_value = port_value * 10 + (uint32_t)(*after_host - '0');
            after_host++;
        }
        if (port_value > 0 && port_value <= 65535) {
            *port = (uint16_t)port_value;
        }
    }

    if (!host_length) return 0;
    cursor = after_host;
    if (!*cursor) cursor = "/";
    while (cursor[path_length] && path_length + 1 < path_capacity) {
        path[path_length] = cursor[path_length];
        path_length++;
    }
    path[path_length] = 0;
    return 1;
}

static int response_location_is_https(void)
{
    for (int i = 0; response[i] && i + 9 < BROWSER_RESPONSE_MAX; i++) {
        if ((response[i] == 'L' || response[i] == 'l') &&
            starts_with(&response[i], "Location: https://")) return 1;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/*  Rysowanie zaokraglonych prostokatow (promien 4 px)                */
/* ------------------------------------------------------------------ */

static void draw_round_rect(int x, int y, int w, int h, uint32_t color, int round_bottom)
{
    static const int inset[4] = {3, 2, 1, 1};
    if (w < 10 || h < 10) { rysuj_prostokat(x, y, w, h, color); return; }
    for (int i = 0; i < 4; i++) {
        rysuj_prostokat(x + inset[i], y + i, w - 2 * inset[i], 1, color);
        int bi = round_bottom ? inset[i] : 0;
        rysuj_prostokat(x + bi, y + h - 1 - i, w - 2 * bi, 1, color);
    }
    rysuj_prostokat(x, y + 4, w, h - 8, color);
}

/* ------------------------------------------------------------------ */
/*  Karty                                                             */
/* ------------------------------------------------------------------ */

static int browser_tab_width(void)
{
    int w = (BROWSER_TAB_AREA_W - BROWSER_TAB_PLUS_W - 4) / tab_count;
    return w > BROWSER_TAB_MAX_W ? BROWSER_TAB_MAX_W : w;
}

/* Nazwa karty: <title> strony, a gdy go nie ma - host z adresu, a dla pustej karty "Nowa karta". */
static void tab_title(int index, char *out, int max_chars)
{
    char tmp[BROWSER_TITLE_MAX + 4];
    const char *source = tabs[index].title;
    int len = 0;

    if (!source[0]) {
        source = tabs[index].address;
        if (starts_with(source, "https://")) source += 8;
        else if (starts_with(source, "http://")) source += 7;
        if (starts_with(source, "www.")) source += 4;
        if (!source[0]) source = "Nowa karta";
        while (source[len] && source[len] != '/' && source[len] != ':' && len < BROWSER_TITLE_MAX - 1) {
            tmp[len] = source[len];
            len++;
        }
    } else {
        while (source[len] && len < BROWSER_TITLE_MAX - 1) { tmp[len] = source[len]; len++; }
    }
    tmp[len] = 0;
    if (max_chars < 4) max_chars = 4;
    if (max_chars > BROWSER_TITLE_MAX - 1) max_chars = BROWSER_TITLE_MAX - 1;
    if (len > max_chars) {
        tmp[max_chars - 2] = '.';
        tmp[max_chars - 1] = '.';
        tmp[max_chars] = 0;
    }
    copy_text(out, BROWSER_TITLE_MAX, tmp);
}

static void tab_save_current(void)
{
    struct browser_tab *t = &tabs[active_tab];
    copy_text(t->address, sizeof(t->address), address);
    copy_text(t->title, sizeof(t->title), page_title);
    copy_bytes(t->response, response, BROWSER_RESPONSE_MAX);
    t->response_length = browser_response_length;
    t->scroll_y = page_scroll_y;
    t->is_image = is_image_page ? 1 : 0;
    copy_text(t->status, sizeof(t->status), status);
}

static void tab_clear_page(void)
{
    css_init();
    js_init();
    js_elem_count = 0;
    page[0] = 0;
    page_title[0] = 0;
    link_count = 0;
    css_rule_count = 0;
    field_count = 0;
    focused_field = -1;
    page_background = 0x00FFFFFF;
    page_scroll_y = 0;
    is_image_page = 0;
}

static void tab_load(int index)
{
    struct browser_tab *t = &tabs[index];
    copy_text(address, sizeof(address), t->address);
    address_cursor = 0;

    if (t->is_image) {
        /* surowego obrazu nie trzymamy w kartach - pobierz go ponownie */
        browser_response_length = 0;
        tab_clear_page();
        address_focused = 0;
        browser_fetch();   /* sam zapisze karte i odswiezy okno */
        return;
    }

    copy_bytes(response, t->response, BROWSER_RESPONSE_MAX);
    browser_response_length = t->response_length;
    if (browser_response_length > 0) {
        page_from_response(browser_response_length);
        page_scroll_y = t->scroll_y;
    } else {
        tab_clear_page();
    }
    copy_text(status, sizeof(status), t->status);   /* po parsowaniu - JS mogl zmienic status */
    address_focused = address[0] ? 0 : 1;
}

static void tab_switch(int index)
{
    if (index < 0 || index >= tab_count || index == active_tab) return;
    tab_save_current();
    active_tab = index;
    tab_load(index);
}

static void tab_new(void)
{
    if (tab_count >= BROWSER_TABS_MAX) { set_status("Maksymalna liczba kart"); return; }
    tab_save_current();
    active_tab = tab_count++;
    struct browser_tab *t = &tabs[active_tab];
    if (active_tab == 1) {
        copy_text(t->address, sizeof(t->address), "http://www.mathematik.net/homepage/mupad-24Bit.bmp");
    } else {
        t->address[0] = 0;
    }
    t->title[0] = 0;
    t->response[0] = 0;
    t->response_length = 0;
    t->scroll_y = 0;
    t->is_image = 0;
    copy_text(t->status, sizeof(t->status), "Wpisz adres i nacisnij IDZ");
    tab_load(active_tab);
}

static void tab_close(int index)
{
    if (tab_count <= 1 || index < 0 || index >= tab_count) return;
    tab_save_current();
    for (int k = index; k < tab_count - 1; k++)
        copy_bytes(&tabs[k], &tabs[k + 1], sizeof(tabs[0]));
    tab_count--;
    if (index < active_tab) {
        active_tab--;
    } else if (index == active_tab) {
        if (active_tab >= tab_count) active_tab = tab_count - 1;
        tab_load(active_tab);
    }
}

static void browser_tab_click(int x)
{
    int w = browser_tab_width();
    int rel = x - 8;
    if (rel < 0) return;
    int idx = rel / w;
    if (idx < tab_count) {
        int in_tab = rel - idx * w;
        if (tab_count > 1 && in_tab >= w - 24) tab_close(idx);
        else tab_switch(idx);
    } else if (rel >= tab_count * w && rel < tab_count * w + BROWSER_TAB_PLUS_W + 2) {
        tab_new();
    }
    okno_narysuj(&browser_window);
}

/* ------------------------------------------------------------------ */
/*  Pobieranie stron i obrazow                                        */
/* ------------------------------------------------------------------ */

/* Czy sciezka z adresu konczy sie na .bmp lub .gif (ignorujac ?query i #fragment).
 * Sluzy tylko do wyboru duzego bufora; format jest potem rozpoznawany po naglowku pliku. */
static int path_is_image(const char *path)
{
    int n = 0;
    while (path[n] && path[n] != '?' && path[n] != '#') n++;
    if (n < 4 || path[n - 4] != '.') return 0;
    char a = (char)lower_char(path[n - 3]);
    char b = (char)lower_char(path[n - 2]);
    char c = (char)lower_char(path[n - 1]);
    return (a == 'b' && b == 'm' && c == 'p') || (a == 'g' && b == 'i' && c == 'f');
}

/* Dekoduje odpowiedz HTTP z BMP lub GIF do browser_img_pixels i czyści stan strony.
 * Zwraca 0 (blad), 1 (BMP) albo 2 (GIF). */
static int browser_show_image(const uint8_t *buf, int length)
{
    int body = 0, found = 0;
    while (body + 3 < length) {
        if (buf[body] == '\r' && buf[body + 1] == '\n' &&
            buf[body + 2] == '\r' && buf[body + 3] == '\n') {
            body += 4;
            found = 1;
            break;
        }
        body++;
    }
    if (!found) body = 0;

    tab_clear_page();      /* zeruje linki, pola, JS, tytul, scroll i is_image_page */
    if (body >= length) return 0;

    const uint8_t *data = buf + body;
    uint32_t data_len = (uint32_t)(length - body);

    if (data_len >= 6 && data[0] == 'G' && data[1] == 'I' && data[2] == 'F') {
        if (!parse_gif_data(data, data_len, browser_img_pixels,
                            &browser_img_width, &browser_img_height,
                            BROWSER_IMG_OUT_W, BROWSER_IMG_OUT_H))
            return 0;
        is_image_page = 1;
        return 2;
    }
    if (!parse_bmp_data(data, data_len, browser_img_pixels,
                        &browser_img_width, &browser_img_height,
                        BROWSER_IMG_OUT_W, BROWSER_IMG_OUT_H))
        return 0;
    is_image_page = 1;
    return 1;
}

static void browser_fetch(void)
{
    char host[96];
    char path[256];
    uint16_t port = 0;
    int parsed = extract_host_path(host, sizeof(host), path, sizeof(path), &port);
    int length;
    int stored = 0;
    if (parsed == 0) { set_status("Nieprawidlowy adres"); okno_narysuj(&browser_window); return; }
    if (!net_ready()) { net_init(); if (!net_ready()) { set_status("Brak sieci: sterownik/DHCP niedostepne"); okno_narysuj(&browser_window); return; } }

    int want_img = path_is_image(path);
    char *buf = want_img ? (char *)img_raw : response;
    uint32_t cap = want_img ? (uint32_t)BROWSER_IMG_RAW_MAX : (uint32_t)sizeof(response);

    set_status(want_img ? "Pobieranie obrazu... czekaj" : "Laczenie... czekaj");
    okno_narysuj(&browser_window);

    if (browser_use_https) {
        length = tls13_https_get(host, port, path, buf, cap);
    } else {
        length = net_http_get(host, port, path, buf, cap);
    }
    if (length < 0) {
        if (browser_use_https) {
            if (length == -1) set_status("TLS: polaczenie TCP nieudane");
            else if (length == -2) set_status("TLS: blad wysylania ClientHello");
            else if (length == -3) set_status("TLS: blad odczytu ServerHello");
            else if (length == -4) set_status("TLS: blad parsowania ServerHello");
            else if (length == -5) set_status("TLS: blad wyprowadzania kluczy handshake");
            else if (length == -6) set_status("TLS: blad odczytu wiadomosci handshake");
            else if (length == -7) set_status("TLS: blad deszyfrowania handshake");
            else if (length == -8) set_status("TLS: blad wyprowadzania kluczy aplikacji");
            else if (length == -9) set_status("TLS: blad wysylania Finished");
            else if (length == -10) set_status("TLS: zadanie HTTP zbyt dlugie");
            else if (length == -11) set_status("TLS: blad wysylania zadania HTTP");
            else set_status("TLS: nieznany blad");
        } else {
            if (length == -2) set_status("Blad DNS");
            else if (length == -3) set_status("Nie mozna znalezc bramy ARP");
            else if (length == -4) set_status("Polaczenie TCP nieudane");
            else set_status("Blad pobierania strony");
        }
        page[0] = 0;
        page_title[0] = 0;
        is_image_page = 0;
    } else if (want_img) {
        int kind = 0;
        if (starts_with(buf, "HTTP/1.1 30") || starts_with(buf, "HTTP/1.0 30")) {
            set_status("Przekierowanie; otworz nowy adres recznie");
            tab_clear_page();
        } else if ((kind = browser_show_image((const uint8_t *)buf, length)) != 0) {
            set_status(kind == 2 ? "Obraz GIF (pierwsza klatka)" : "Obraz BMP");
        } else {
            /* ludzie uzywajacy gif w 2026 to dinozaury*/
            int n = length < (int)sizeof(response) ? length : (int)sizeof(response);
            copy_bytes(response, img_raw, (uint32_t)n);
            if (n < (int)sizeof(response)) response[n] = 0;
            page_from_response(n);
            stored = n;
            set_status("Obraz nieprawidlowy, niepelny lub nieobslugiwany");
        }
    } else if (response_location_is_https() && !browser_use_https) {
        set_status("Strona przekierowuje do HTTPS");
        page_from_response(length);
    } else if (starts_with(response, "HTTP/1.0 301") || starts_with(response, "HTTP/1.1 301") ||
               starts_with(response, "HTTP/1.0 302") || starts_with(response, "HTTP/1.1 302")) {
        set_status("Przekierowanie HTTP; otworz nowy adres recznie");
        page_from_response(length);
    } else {
        set_status("Pobrano odpowiedz");
        page_from_response(length);
    }
    if (!want_img && length > 0) stored = length;
    browser_response_length = stored;
    tab_save_current();
    okno_narysuj(&browser_window);
}

static void browser_submit_form(struct browser_field *f)
{
    char url[512];
    uint32_t u = 0;
    int first = 1;
    const char *action = f->action[0] ? f->action : address;
    char resolved[256];

    if (starts_with(action, "http://") || starts_with(action, "https://")) {
        copy_text(resolved, sizeof(resolved), action);
    } else if (action[0] == '/') {
        const char *base = address;
        uint32_t host_length = 0;
        uint16_t port = 0;
        browser_use_https = starts_with(base, "https://");
        if (browser_use_https) base += 8;
        else if (starts_with(base, "http://")) base += 7;
        while (base[host_length] && base[host_length] != '/' && base[host_length] != ':' && host_length < 96) host_length++;
        const char *after_host = base + host_length;
        port = browser_use_https ? 443 : 80;
        if (*after_host == ':') {
            after_host++;
            uint32_t port_value = 0;
            while (*after_host >= '0' && *after_host <= '9') {
                port_value = port_value * 10 + (uint32_t)(*after_host - '0');
                after_host++;
            }
            if (port_value > 0 && port_value <= 65535) port = (uint16_t)port_value;
        }
        copy_text(resolved, sizeof(resolved), browser_use_https ? "https://" : "http://");
        u = browser_use_https ? 8 : 7;
        for (uint32_t i = 0; i < host_length; i++) resolved[u++] = base[i];
        if (port != (browser_use_https ? 443 : 80)) {
            resolved[u++] = ':';
            char port_buf[6];
            int pn = 0;
            uint32_t pv = port;
            if (pv == 0) port_buf[pn++] = '0';
            while (pv) { port_buf[pn++] = (char)('0' + pv % 10); pv /= 10; }
            for (int k = pn - 1; k >= 0; k--) resolved[u++] = port_buf[k];
        }
        resolved[u] = 0;
        copy_text(resolved + u, sizeof(resolved) - u, action);
    } else {
        copy_text(resolved, sizeof(resolved), address);
    }

    if (f->method_get) {
        uint32_t rlen = 0;
        while (resolved[rlen]) rlen++;
        copy_bytes(url, resolved, rlen < sizeof(url) ? rlen : (uint32_t)sizeof(url) - 1);
        if (rlen >= sizeof(url)) rlen = sizeof(url) - 1;
        url[rlen] = 0;
        if (rlen + 1 < sizeof(url)) { url[rlen++] = '?'; url[rlen] = 0; }
        for (uint32_t fi = 0; fi < field_count; fi++) {
            struct browser_field *ff = &fields[fi];
            if (ff->type != 0) continue;
            char encoded[256];
            uint32_t e = 0;
            for (uint32_t k = 0; ff->value[k] && e + 1 < sizeof(encoded); k++) {
                char ch = ff->value[k];
                if (ch == ' ') encoded[e++] = '+';
                else encoded[e++] = ch;
            }
            encoded[e] = 0;
            if (!first && rlen + 1 < sizeof(url)) url[rlen++] = '&';
            first = 0;
            const char *name = "pole";
            uint32_t nlen = 0;
            while (name[nlen] && rlen + 1 < sizeof(url)) url[rlen++] = name[nlen++];
            if (rlen + 1 < sizeof(url)) url[rlen++] = '=';
            uint32_t ellen = 0;
            while (encoded[ellen] && rlen + 1 < sizeof(url)) url[rlen++] = encoded[ellen++];
            url[rlen] = 0;
        }
        copy_text(address, sizeof(address), url);
    } else {
        copy_text(address, sizeof(address), resolved);
    }
    address_focused = 0;
    browser_fetch();
}

static void browser_draw(int x, int y, int width, int height)
{
    uint32_t scroll_y = page_scroll_y;

    /* --- pasek kart --- */
    {
        int tw = browser_tab_width();
        int cw0 = znak_szerokosc(0);
        if (cw0 <= 0) cw0 = 8;
        rysuj_prostokat(x, y, width, BROWSER_TAB_BAR_H, 0x00E2E8F0);
        for (int ti = 0; ti < tab_count; ti++) {
            int tx = x + ti * tw;
            int act = (ti == active_tab);
            char title[BROWSER_TITLE_MAX];
            tab_title(ti, title, (tw - (tab_count > 1 ? 40 : 22)) / cw0);
            if (act) {
                draw_round_rect(tx, y + 4, tw - 2, BROWSER_TAB_BAR_H - 4, 0x003B82F6, 0);   /* akcent */
                draw_round_rect(tx, y + 6, tw - 2, BROWSER_TAB_BAR_H - 6, 0x00FFFFFF, 0);
            } else {
                draw_round_rect(tx, y + 8, tw - 2, BROWSER_TAB_BAR_H - 8, 0x00CBD5E1, 0);
            }
            rysuj_tekst_chicago(tx + 10, y + (act ? 15 : 17), title, act ? 0x000F172A : 0x00475569);
            if (tab_count > 1)
                rysuj_tekst_chicago(tx + tw - 20, y + (act ? 15 : 17), "x", act ? 0x00EF4444 : 0x0064748B);
        }
        if (tab_count < BROWSER_TABS_MAX) {
            int px = x + tab_count * tw + 2;
            draw_round_rect(px, y + 8, BROWSER_TAB_PLUS_W - 4, 22, 0x00CBD5E1, 1);
            rysuj_tekst_chicago(px + 8, y + 16, "+", 0x00334155);
        }
    }
    y += BROWSER_TAB_BAR_H;          /* reszta okna zaczyna sie pod paskiem kart */
    height -= BROWSER_TAB_BAR_H;

    draw_round_rect(x, y, 610, 24, address_focused ? 0x00FFF4CC : 0x00FFFFFF, 1);
    /* oblicz przesuniecie tekstu aby kursor byl widoczny */
    int addr_scroll_x = 0;
    if (address_focused) {
        int addr_len = 0;
        while (address[addr_len]) addr_len++;
        int visible_chars = 74;
        if (addr_len > visible_chars) {
            int start_char = address_cursor - visible_chars + 1;
            if (start_char < 0) start_char = 0;
            if (start_char > addr_len - visible_chars) start_char = addr_len - visible_chars;
            addr_scroll_x = -start_char * 8;
        }
    }
    rysuj_tekst_chicago(x + 8 + addr_scroll_x, y + 8, address, 0x00000000);
    /* kursor w polu adresu */
    if (address_focused) {
        int cursor_x = x + 8 + address_cursor * 8 + addr_scroll_x;
        if (cursor_x >= x + 8 && cursor_x <= x + 600) {
            rysuj_prostokat(cursor_x, y + 8, 2, 12, 0x00000000);
        }
    }
    draw_round_rect(x + 620, y, 72, 24, 0x00334155, 1);
    rysuj_tekst_chicago(x + 636, y + 8, "IDZ", 0x00FFFFFF);
    rysuj_tekst_chicago(x, y + 30, status, 0x00000000);
    rysuj_prostokat(x, y + 48, width, height - 48, page_background);

    if (is_image_page) {
        int img_x = x + (width - browser_img_width) / 2;
        int img_y = y + 48 + (height - 48 - browser_img_height) / 2;
        if (img_x < x + 4) img_x = x + 4;
        if (img_y < y + 48) img_y = y + 48;
        for (int iy = 0; iy < browser_img_height; iy++) {
            int py = img_y + iy;
            if (py >= y + height - 4) break;
            for (int ix = 0; ix < browser_img_width; ix++) {
                int px = img_x + ix;
                if (px >= x + width - 4) break;
                uint32_t col = browser_img_pixels[iy * browser_img_width + ix];
                rysuj_piksel(px, py, col);
            }
        }
        return;
    }

#define MAX_DRAW_LINES 512
    int line_x_offset[MAX_DRAW_LINES];
    int line_count = 0;

    int idx = 0;
    while (page[idx]) {
        int line_start = idx;
        int char_x = 0;
        uint8_t align = 0;
        int line_w = 0;
        while (page[idx]) {
            char c = page[idx];
            if (c == '\n') { idx++; break; }
            if (char_x >= 84 * 8) break;
            if (idx == line_start) align = page_align[idx];
            int cw;
            if (c == FIELD_MARKER) {
                int fw = 20;
                for (uint32_t fi = 0; fi < field_count; fi++) {
                    if (fields[fi].page_start == (uint32_t)idx) {
                        fw = fields[fi].page_width > 0 ? (int)fields[fi].page_width : 20;
                        if (fw > 40) fw = 40;
                        break;
                    }
                }
                cw = fw * 8;
            } else if (c == BULLET_MARKER) {
                cw = 8;
            } else if (c == '\x01') {
                cw = 84 * 8 - char_x;
                if (cw < 0) cw = 0;
            } else {
                cw = znak_szerokosc(page_rozmiar[idx]);
            }
            line_w += cw;
            char_x += cw;
            idx++;
        }
        int offset = 0;
        if (align == 1) offset = (84 * 8 - line_w) / 2;
        else if (align == 2) offset = 84 * 8 - line_w;
        if (line_count < MAX_DRAW_LINES) {
            line_x_offset[line_count] = offset;
            line_count++;
        }
    }

    int char_x = 0;
    int current_line = 0;
    for (int i = 0; page[i]; i++) {
        char c = page[i];
        if (c == '\n') {
            char_x = 0;
            current_line++;
            continue;
        }
        if (char_x >= 84 * 8) {
            char_x = 0;
            current_line++;
            i--;
            continue;
        }
        if (page_line_y[i] + page_line_height[i] <= scroll_y) {
            if (c == FIELD_MARKER) {
                int fw = 20;
                for (uint32_t fi = 0; fi < field_count; fi++) {
                    if (fields[fi].page_start == (uint32_t)i) {
                        fw = fields[fi].page_width > 0 ? (int)fields[fi].page_width : 20;
                        if (fw > 40) fw = 40;
                        break;
                    }
                }
                char_x += fw * 8;
            } else if (c == BULLET_MARKER) {
                char_x += 8;
            } else if (c == '\x01') {
                char_x = 84 * 8;
            } else {
                char_x += znak_szerokosc(page_rozmiar[i]);
            }
            continue;
        }
        int line_offset = 0;
        if (current_line < line_count) line_offset = line_x_offset[current_line];
        int character_x = x + 4 + char_x + line_offset;
        int character_y = y + 56 + (int)(page_line_y[i] - scroll_y);
        if (character_y + (int)page_line_height[i] > y + height - 8) break;
        if (c == FIELD_MARKER) {
            struct browser_field *f = (struct browser_field *)0;
            for (uint32_t fi = 0; fi < field_count; fi++) {
                if (fields[fi].page_start == (uint32_t)i) { f = &fields[fi]; break; }
            }
            if (f) {
                int fw = f->page_width > 0 ? (int)f->page_width : 20;
                if (fw > 40) fw = 40;
                int box_x = character_x - 2;
                int box_y = character_y - 2;
                int box_w = fw * 8 + 4;
                int box_h = 10;
                rysuj_prostokat(box_x, box_y, box_w, box_h, f->focused ? 0x003B82F6 : 0x00FFFFFF);
                rysuj_prostokat(box_x + 1, box_y + 1, box_w - 2, box_h - 2, 0x00000000);
                rysuj_prostokat(box_x + 2, box_y + 2, box_w - 4, box_h - 4, 0x00FFFFFF);
                rysuj_tekst_chicago(box_x + 4, box_y + 2, f->value, 0x00000000);
                if (f->focused) {
                    int cx = box_x + 4 + f->cursor * 8;
                    if (cx > box_x + box_w - 8) cx = box_x + box_w - 8;
                    rysuj_prostokat(cx, box_y + 3, 2, 6, 0x00000000);
                }
                f->x = box_x; f->y = box_y; f->width = box_w; f->height = box_h;
                char_x += fw * 8;
                continue;
            }
            char_x += 8;
            continue;
        }
        if (c == BULLET_MARKER) {
            rysuj_prostokat(character_x, character_y + 3, 2, 2, page_colors[i]);
            char_x += 8;
            continue;
        }
        if (page[i] == '\x01') {
            rysuj_prostokat(x + 4 + line_offset, character_y + 3, 84 * 8, 1, page_colors[i]);
            char_x = 84 * 8;
            continue;
        }
        if (page_backgrounds[i] != page_background)
            rysuj_prostokat(character_x, character_y, znak_szerokosc(page_rozmiar[i]), page_line_height[i], page_backgrounds[i]);
        rysuj_znak_styl(character_x, character_y, c, page_colors[i], page_rozmiar[i], page_bold[i] ? 1 : 0);
        char_x += znak_szerokosc(page_rozmiar[i]);
    }
#undef MAX_DRAW_LINES
}

static int browser_field_at(int x, int y)
{
    for (uint32_t fi = 0; fi < field_count; fi++) {
        struct browser_field *f = &fields[fi];
        if (x >= f->x && x < f->x + f->width && y >= f->y && y < f->y + f->height) return (int)fi;
    }
    return -1;
}

static int browser_link_at(int x, int y)
{
    int char_x = 0;
    uint32_t target_y = (uint32_t)(page_scroll_y + (y - 86 - BROWSER_TAB_BAR_H));
    int target_px = x - 12;
    int page_index = -1;

    if (x < 12 || y < 86 + BROWSER_TAB_BAR_H || target_px < 0) return -1;
    for (int i = 0; page[i]; i++) {
        if (page[i] == '\n') {
            char_x = 0;
            continue;
        }
        if (char_x >= 84 * 8) {
            char_x = 0;
            continue;
        }
        if (page_line_y[i] <= target_y && target_y < page_line_y[i] + page_line_height[i]) {
            if (page[i] != FIELD_MARKER && page[i] != '\x01') {
                int w = znak_szerokosc(page_rozmiar[i]);
                if (target_px < char_x + w) {
                    page_index = i;
                    break;
                }
            }
        }
        if (page[i] == FIELD_MARKER) {
                int fw = 20;
                for (uint32_t fi = 0; fi < field_count; fi++) {
                    if (fields[fi].page_start == (uint32_t)i) {
                        fw = fields[fi].page_width > 0 ? (int)fields[fi].page_width : 20;
                        if (fw > 40) fw = 40;
                        break;
                    }
                }
                char_x += fw * 8;
            } else if (page[i] == BULLET_MARKER) {
                char_x += 8;
            } else {
                char_x += znak_szerokosc(page_rozmiar[i]);
            }
    }
    if (page_index < 0) return -1;
    for (uint32_t link = 0; link < link_count; link++)
        if (page_index >= links[link].start && page_index < links[link].end) return (int)link;
    return -1;
}

void browser_scroll_wheel(int delta)
{
    int total_height = 0;
    if (!browser_opened || !browser_window.otwarte || !okno_czy_aktywne(&browser_window) || !delta) return;
    for (int i = 0; page[i]; i++) {
        int bottom = page_line_y[i] + page_line_height[i];
        if (bottom > total_height) total_height = bottom;
    }
    int visible_height = BROWSER_HEIGHT - 64 - BROWSER_TAB_BAR_H;
    page_scroll_y -= delta * 24;
    if (page_scroll_y < 0) page_scroll_y = 0;
    if (page_scroll_y > total_height - visible_height)
        page_scroll_y = total_height > visible_height ? total_height - visible_height : 0;
    okno_narysuj(&browser_window);
}

static void browser_click(int x, int y)
{
    if (y >= 30 && y < 30 + BROWSER_TAB_BAR_H) {
        browser_tab_click(x);
        return;
    }

    if (y >= 30 + BROWSER_TAB_BAR_H && y < 58 + BROWSER_TAB_BAR_H) {
        if (x >= 628 && x < 700) {
            address_focused = 1;
            focused_field = -1;
            for (uint32_t fi = 0; fi < field_count; fi++) fields[fi].focused = 0;
            browser_fetch();
        } else if (x >= 8 && x < 618) {
            address_focused = 1;
            focused_field = -1;
            for (uint32_t fi = 0; fi < field_count; fi++) fields[fi].focused = 0;
        }
        okno_narysuj(&browser_window);
        return;
    }

    int field = browser_field_at(x, y);
    if (field >= 0) {
        address_focused = 0;
        for (uint32_t fi = 0; fi < field_count; fi++) fields[fi].focused = 0;
        focused_field = field;
        fields[field].focused = 1;
        okno_narysuj(&browser_window);
        {
            const char *jid = js_find_id_by_page(fields[field].page_start);
            if (jid) js_dispatch_click(jid);
        }
        if (fields[field].type == 1) {
            browser_submit_form(&fields[field]);
        }
        return;
    }

    int link = browser_link_at(x, y);
    if (link >= 0) {
        const char *jid = js_find_id_by_page(links[link].start);
        if (jid) js_dispatch_click(jid);
        if (!copy_resolved_link(links[link].url)) {
            set_status("Nieprawidlowy adres linku");
            okno_narysuj(&browser_window);
            return;
        }
        address_focused = 0;
        focused_field = -1;
        for (uint32_t fi = 0; fi < field_count; fi++) fields[fi].focused = 0;
        browser_fetch();
    }
}

void browser_open(void)
{
    if (browser_opened && browser_window.otwarte) {
        okno_ustaw_aktywne(&browser_window);
        okno_narysuj(&browser_window);
        return;
    }
    css_init();
    js_init();
    browser_opened = 1;
    address_focused = 1;
    focused_field = -1;
    for (uint32_t fi = 0; fi < field_count; fi++) fields[fi].focused = 0;
    if (!net_ready()) { net_init(); if (!net_ready()) set_status("Brak sieci: sterownik/DHCP niedostepne"); else set_status("Wpisz adres i nacisnij IDZ"); }
    okno_stworz(&browser_window, 120, 80, BROWSER_WIDTH, BROWSER_HEIGHT,
                "PRZEGLADARKA HTTP/HTTPS", browser_draw);
    proces_rejestruj_okno("WWW", &browser_window);
    okno_ustaw_obsluge_klikniecia(&browser_window, browser_click);
}

void browser_handle_keyboard_znak(char character)
{
    if (!browser_opened || !browser_window.otwarte || !okno_czy_aktywne(&browser_window)) return;

    /* klawisz Tab przelacza na nastepna karte */
    if (character == '\t') {
        if (tab_count > 1) {
            tab_switch((active_tab + 1) % tab_count);
            okno_narysuj(&browser_window);
        }
        return;
    }

    if (focused_field >= 0) {
        struct browser_field *f = &fields[focused_field];
        if (character == '\b') {
            if (f->cursor > 0) {
                f->cursor--;
                f->value[f->cursor] = 0;
            }
        } else if (character == '\n' || character == '\r') {
            browser_submit_form(f);
            return;
        } else if (character >= 32 && character <= 126 && f->cursor + 1 < (int)sizeof(f->value)) {
            f->value[f->cursor++] = character;
            f->value[f->cursor] = 0;
        }
        okno_narysuj(&browser_window);
        return;
    }

    if (!address_focused) return;
    uint32_t length = 0;
    while (address[length]) length++;
    if (address_cursor < 0) address_cursor = 0;
    if (address_cursor > (int)length) address_cursor = (int)length;
    if (character == KEYBOARD_LEFT) {
        if (address_cursor > 0) address_cursor--;
    } else if (character == KEYBOARD_RIGHT) {
        if (address_cursor < (int)length) address_cursor++;
    } else if (character == KEYBOARD_HOME) {
        address_cursor = 0;
    } else if (character == KEYBOARD_END) {
        address_cursor = (int)length;
    } else if (character == KEYBOARD_DEL) {
        if (address_cursor < (int)length) {
            for (uint32_t i = address_cursor; i < length; i++) address[i] = address[i + 1];
            address[length] = 0;
        }
    } else if (character == '\b') {
        if (address_cursor > 0) {
            for (int i = address_cursor - 1; i < (int)length - 1; i++) address[i] = address[i + 1];
            address[length - 1] = 0;
            address_cursor--;
        }
    } else if (character == '\n' || character == '\r') {
        address_focused = 0;
        focused_field = -1;
        for (uint32_t fi = 0; fi < field_count; fi++) fields[fi].focused = 0;
        browser_fetch();
        return;
    } else if (character >= 32 && character <= 126 && length + 1 < sizeof(address)) {
        for (int i = (int)length; i > address_cursor; i--) address[i] = address[i - 1];
        address[address_cursor] = character;
        address[length + 1] = 0;
        address_cursor++;
    }
    okno_narysuj(&browser_window);
}