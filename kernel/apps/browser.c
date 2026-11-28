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
 * Wyjatek: karta z obrazem (is_image) - surowy plik jest zbyt duzy,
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
/*  Bufory obrazow                                                    */
/* ------------------------------------------------------------------ */

/* Surowy plik obrazu (BMP/GIF/PNG/JPEG): do 9 MB.
 * Uklad pamieci (od 0x03400000):
 *   [raw 9 MB][pixels 740x460x4 = 1,3 MB][indeksy GIF 1920x1080 = 2 MB]
 * Bufory robocze dekoderow PNG/JPEG (od 0x04100000, poza powyzszym):
 *   A: 17 MB - PNG: strumien po inflate; JPEG: wspolczynniki DCT (int16)
 *   B:  7 MB - JPEG: plany probek Y/Cb/Cr
 *   C:  8,4 MB - pelny obraz RGB 0x00RRGGBB przed skalowaniem
 * Koniec ok. 0x06100000 (~97 MB) - QEMU powinien miec co najmniej -m 128. */
#define BROWSER_IMG_RAW_MAX      (9u * 1024u * 1024u)
#define BROWSER_IMG_OUT_W        740
#define BROWSER_IMG_OUT_H        460
#define BROWSER_IMG_RAW_ADRES    0x03400000u
#define BROWSER_IMG_PIXELS_ADRES (BROWSER_IMG_RAW_ADRES + BROWSER_IMG_RAW_MAX)
#define BROWSER_GIF_INDEX_ADRES  (BROWSER_IMG_PIXELS_ADRES + (uint32_t)BROWSER_IMG_OUT_W * BROWSER_IMG_OUT_H * 4u)
#define BROWSER_GIF_INDEX_MAX    (1920u * 1080u)

#define BROWSER_WORK_ADRES       0x04100000u
#define BROWSER_WORK_A_MAX       (17u * 1024u * 1024u)
#define BROWSER_WORK_B_MAX       (7u * 1024u * 1024u)
#define BROWSER_WORK_B_ADRES     (BROWSER_WORK_ADRES + BROWSER_WORK_A_MAX)
#define BROWSER_WORK_C_ADRES     (BROWSER_WORK_B_ADRES + BROWSER_WORK_B_MAX)
#define BROWSER_IMG_PIXELS_LIMIT (1920u * 1088u)

static uint8_t  *const img_raw = (uint8_t *)BROWSER_IMG_RAW_ADRES;
static uint32_t *const browser_img_pixels = (uint32_t *)BROWSER_IMG_PIXELS_ADRES;
static uint8_t  *const gif_index = (uint8_t *)BROWSER_GIF_INDEX_ADRES;
static uint8_t  *const work_a = (uint8_t *)BROWSER_WORK_ADRES;
static uint8_t  *const work_b = (uint8_t *)BROWSER_WORK_B_ADRES;
static uint32_t *const work_rgb = (uint32_t *)BROWSER_WORK_C_ADRES;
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

static uint32_t img_be16(const uint8_t *p)
{
    return ((uint32_t)p[0] << 8) | (uint32_t)p[1];
}

static uint32_t img_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

/* Skalowanie pelnego obrazu RGB do okna: kazdy piksel wyjsciowy to srednia
 * z prostokata zrodla (bez aliasingu). Wynik: browser_img_pixels. */
static void img_downscale_rgb(const uint32_t *src, int sw, int sh)
{
    int tw = sw, th = sh;
    if (tw > BROWSER_IMG_OUT_W) { th = (int)((uint32_t)th * BROWSER_IMG_OUT_W / (uint32_t)tw); tw = BROWSER_IMG_OUT_W; }
    if (th > BROWSER_IMG_OUT_H) { tw = (int)((uint32_t)tw * BROWSER_IMG_OUT_H / (uint32_t)th); th = BROWSER_IMG_OUT_H; }
    if (tw < 1) tw = 1;
    if (th < 1) th = 1;
    browser_img_width = tw;
    browser_img_height = th;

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
            browser_img_pixels[(uint32_t)y * (uint32_t)tw + (uint32_t)x] =
                ((r / n) << 16) | ((g / n) << 8) | (b / n);
        }
    }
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

/* Dekoduje BMP i skaluje go w dol (z zachowaniem proporcji) do max_w x max_h. */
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
    return pos;
}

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
        for (uint32_t i = got; i < total; i++) gif_index[i] = 0;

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
                        uint32_t c = 0x00FFFFFF;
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
        return 1;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/*  PNG: pelny dekoder (inflate z Huffmanem dynamicznym, filtry 0-4,  */
/*  Adam7, typy kolorow 0/2/3/4/6, glebie 1-16, tRNS, paleta)         */
/* ------------------------------------------------------------------ */

struct png_info {
    uint32_t w, h;
    uint8_t depth, ctype, interlace;
    uint32_t pal[256];
    uint8_t pal_alpha[256];
    int pal_n;
    int has_trns;
    uint32_t trns[3];
    int trns_n;
};

static struct png_info png_inf;

/* Strumien zlib: dane sa rozrzucone po chunkach IDAT. */
struct zin {
    const uint8_t *file;
    uint32_t file_size;
    uint32_t pos;
    const uint8_t *cur;
    uint32_t cur_left;
    uint32_t bitbuf;
    int bitcnt;
    uint8_t *out;
    uint32_t out_cap;
    uint32_t out_pos;
    int err;
    int eof;
};

static struct zin zs;

struct zhuff {
    uint16_t count[16];
    uint16_t sym[320];
};

static struct zhuff zh_lit, zh_dist, zh_len, zh_flit, zh_fdist;
static uint8_t zlens[320];

static const uint16_t zl_base[29] = {
    3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
    35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
};
static const uint8_t zl_ext[29] = {
    0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
    3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
};
static const uint16_t zd_base[30] = {
    1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
    257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577
};
static const uint8_t zd_ext[30] = {
    0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
    7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
};
static const uint8_t zcl_order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};

static int img_tag_is(const uint8_t *t, const char *s)
{
    return t[0] == (uint8_t)s[0] && t[1] == (uint8_t)s[1] &&
           t[2] == (uint8_t)s[2] && t[3] == (uint8_t)s[3];
}

static int zin_byte(struct zin *z)
{
    while (z->cur_left == 0) {
        if (z->pos + 8 > z->file_size) { z->eof = 1; return -1; }
        uint32_t len = img_be32(z->file + z->pos);
        const uint8_t *type = z->file + z->pos + 4;
        if (len > z->file_size - z->pos - 12) { z->eof = 1; return -1; }
        if (img_tag_is(type, "IDAT")) {
            z->cur = z->file + z->pos + 8;
            z->cur_left = len;
        } else if (img_tag_is(type, "IEND")) {
            z->eof = 1;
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

/* Budowa kodu Huffmana (kanoniczny, jak w deflate). Zwraca <0 gdy nadmiarowy. */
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
        first += count;
        first <<= 1;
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

    int total = nlen + ndist;
    int idx = 0;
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

static int png_paeth(int a, int b, int c)
{
    int p = a + b - c;
    int pa = p > a ? p - a : a - p;
    int pb = p > b ? p - b : b - p;
    int pc = p > c ? p - c : c - p;
    if (pa <= pb && pa <= pc) return a;
    if (pb <= pc) return b;
    return c;
}

/* Odfiltrowanie jednego wiersza. dst i src moga nachodzic (dst <= src):
 * zapis dst[x] nigdy nie nadpisuje jeszcze nieprzeczytanego src. */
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
            case 4: v = png_paeth(a, b, c); break;
            default: v = 0; break;
        }
        dst[x] = (uint8_t)(src[x] + v);
    }
}

/* Probka o indeksie idx (liczonym w probkach, nie w pikselach) z wiersza. */
static uint32_t png_sample(const uint8_t *row, uint32_t idx, int depth)
{
    if (depth == 8) return row[idx];
    if (depth == 16) return ((uint32_t)row[idx * 2] << 8) | (uint32_t)row[idx * 2 + 1];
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

/* Piksel i z wiersza przebiegu; wynik 0x00RRGGBB, przezroczystosc na bieli. */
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
        uint32_t vr = png_sample(row, i * 3, d);
        uint32_t vg = png_sample(row, i * 3 + 1, d);
        uint32_t vb = png_sample(row, i * 3 + 2, d);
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
    static const uint8_t X0[7] = {0, 4, 0, 2, 0, 1, 0};
    static const uint8_t Y0[7] = {0, 0, 4, 0, 2, 0, 1};
    static const uint8_t DX[7] = {8, 8, 4, 4, 2, 2, 1};
    static const uint8_t DY[7] = {8, 8, 8, 4, 4, 2, 2};
    if (interlace) {
        q->x0 = X0[ps]; q->y0 = Y0[ps]; q->dx = DX[ps]; q->dy = DY[ps];
    } else {
        q->x0 = 0; q->y0 = 0; q->dx = 1; q->dy = 1;
    }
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

static int img_decode_png(const uint8_t *f, uint32_t size)
{
    struct png_info *pi = &png_inf;
    int have_ihdr = 0;
    uint32_t p = 8;

    if (size < 33 || f[0] != 0x89 || f[1] != 'P' || f[2] != 'N' || f[3] != 'G') return 0;
    pi->has_trns = 0;
    pi->pal_n = 0;
    pi->trns_n = 0;

    while (p + 12 <= size) {
        uint32_t len = img_be32(f + p);
        const uint8_t *t = f + p + 4;
        const uint8_t *d = f + p + 8;
        if (len > size - p - 12) break;
        if (img_tag_is(t, "IDAT") || img_tag_is(t, "IEND")) break;
        if (img_tag_is(t, "IHDR") && len >= 13) {
            pi->w = img_be32(d);
            pi->h = img_be32(d + 4);
            pi->depth = d[8];
            pi->ctype = d[9];
            pi->interlace = d[12];
            have_ihdr = 1;
        } else if (img_tag_is(t, "PLTE")) {
            uint32_t n = len / 3;
            if (n > 256) n = 256;
            for (uint32_t i = 0; i < n; i++)
                pi->pal[i] = ((uint32_t)d[i * 3] << 16) | ((uint32_t)d[i * 3 + 1] << 8) | (uint32_t)d[i * 3 + 2];
            pi->pal_n = (int)n;
        } else if (img_tag_is(t, "tRNS")) {
            if (pi->ctype == 3) {
                uint32_t n = len > 256 ? 256 : len;
                for (uint32_t i = 0; i < n; i++) pi->pal_alpha[i] = d[i];
                pi->trns_n = (int)n;
                pi->has_trns = 1;
            } else if (pi->ctype == 0 && len >= 2) {
                pi->trns[0] = img_be16(d);
                pi->has_trns = 1;
            } else if (pi->ctype == 2 && len >= 6) {
                pi->trns[0] = img_be16(d);
                pi->trns[1] = img_be16(d + 2);
                pi->trns[2] = img_be16(d + 4);
                pi->has_trns = 1;
            }
        }
        p += 12 + len;
    }
    if (!have_ihdr) return 0;

    uint32_t w = pi->w, h = pi->h;
    if (w == 0 || h == 0 || w > 4096 || h > 4096) return 0;
    if (w * h > BROWSER_IMG_PIXELS_LIMIT) return 0;
    if (pi->interlace > 1) return 0;
    if (!png_depth_ok(pi->ctype, pi->depth)) return 0;
    if (pi->ctype == 3 && pi->pal_n == 0) return 0;

    int ch = png_channels(pi->ctype);
    int depth = pi->depth;
    uint32_t bpp_bits = (uint32_t)(ch * depth);
    uint32_t fbpp = bpp_bits / 8;
    if (fbpp < 1) fbpp = 1;

    int passes = pi->interlace ? 7 : 1;
    struct png_pass pass;
    uint32_t total = 0;
    for (int ps = 0; ps < passes; ps++) {
        png_get_pass(w, h, pi->interlace, ps, &pass);
        if (pass.pw && pass.ph) total += pass.ph * (((pass.pw * bpp_bits) + 7) / 8 + 1);
    }
    if (total == 0 || total > BROWSER_WORK_A_MAX) return 0;

    zs.file = f;
    zs.file_size = size;
    zs.pos = 8;
    zs.cur = 0;
    zs.cur_left = 0;
    zs.bitbuf = 0;
    zs.bitcnt = 0;
    zs.out = work_a;
    zs.out_cap = total;
    zs.out_pos = 0;
    zs.err = 0;
    zs.eof = 0;

    int c1 = zin_byte(&zs), c2 = zin_byte(&zs);
    if (c1 < 0 || c2 < 0 || (c1 & 15) != 8) return 0;

    zin_inflate(&zs);   /* przy obcieciu zostaje czesc danych - reszta czarna */
    for (uint32_t i = zs.out_pos; i < total; i++) work_a[i] = 0;

    uint32_t in_off = 0, out_off = 0;
    for (int ps = 0; ps < passes; ps++) {
        png_get_pass(w, h, pi->interlace, ps, &pass);
        if (!pass.pw || !pass.ph) continue;
        uint32_t rb = (pass.pw * bpp_bits + 7) / 8;

        for (uint32_t j = 0; j < pass.ph; j++) {
            const uint8_t *src = work_a + in_off + j * (rb + 1);
            uint8_t ftype = src[0];
            src++;
            uint8_t *dst = work_a + out_off + j * rb;
            const uint8_t *prev = j ? dst - rb : 0;
            png_unfilter_row(dst, src, prev, rb, fbpp, ftype);
        }

        for (uint32_t j = 0; j < pass.ph; j++) {
            const uint8_t *row = work_a + out_off + j * rb;
            uint32_t y = pass.y0 + j * pass.dy;
            for (uint32_t i = 0; i < pass.pw; i++) {
                uint32_t x = pass.x0 + i * pass.dx;
                work_rgb[y * w + x] = png_pixel(pi, row, i);
            }
        }

        in_off += pass.ph * (rb + 1);
        out_off += pass.ph * rb;
    }

    img_downscale_rgb(work_rgb, (int)w, (int)h);
    return 1;
}

/* ------------------------------------------------------------------ */
/*  JPEG: baseline (SOF0/SOF1) i progresywny (SOF2), Huffman,         */
/*  restart markery, probkowanie dowolne, YCbCr / szarosc / RGB       */
/* ------------------------------------------------------------------ */

struct jpg_huff {
    int32_t maxcode[18];
    int32_t mincode[18];
    int32_t valptr[18];
    uint8_t vals[256];
};

struct jpg_comp {
    uint8_t id, h, v, tq, td, ta;
    int bpl, bpc;          /* bloki w poziomie / pionie (wyrownane do MCU) */
    int16_t *coef;         /* wspolczynniki DCT, kolejnosc naturalna */
    uint8_t *plane;        /* probki po IDCT */
    int plane_w;
    int pred;              /* predyktor DC */
};

struct jpg_bits {
    const uint8_t *p;
    const uint8_t *end;
    uint32_t buf;
    int cnt;
    int marker;
    int err;
};

static struct jpg_huff jpg_dc[4], jpg_ac[4];
static uint16_t jpg_qt[4][64];
static struct jpg_comp jpg_c[3];
static struct jpg_bits jb;
static int jpg_w, jpg_h, jpg_ncomp, jpg_hmax, jpg_vmax, jpg_mcux, jpg_mcuy;
static int jpg_progressive, jpg_restart, jpg_have_frame;
static int jpg_adobe;
static int jpg_eobrun;
static int32_t jpg_K[8][8];

static const uint8_t jpg_zz[64] = {
     0,  1,  8, 16,  9,  2,  3, 10, 17, 24, 32, 25, 18, 11,  4,  5,
    12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13,  6,  7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63
};

/* cos(k*pi/16) * 4096 dla k = 0..8 */
static const int32_t jpg_ctab[9] = {4096, 4017, 3784, 3406, 2896, 2276, 1567, 799, 0};

static int32_t jpg_cos4096(int m)
{
    m &= 31;
    if (m > 16) m = 32 - m;
    if (m <= 8) return jpg_ctab[m];
    return -jpg_ctab[16 - m];
}

static int clamp255(int v)
{
    return v < 0 ? 0 : (v > 255 ? 255 : v);
}

static void jpg_init(void)
{
    for (int i = 0; i < 4; i++) {
        for (int l = 0; l < 18; l++) {
            jpg_dc[i].maxcode[l] = -1;
            jpg_ac[i].maxcode[l] = -1;
        }
        for (int k = 0; k < 64; k++) jpg_qt[i][k] = 1;
    }
    jpg_restart = 0;
    jpg_adobe = -1;
    jpg_have_frame = 0;
    jpg_progressive = 0;
    jpg_eobrun = 0;
    jpg_ncomp = 0;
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
    t->maxcode[17] = 0x7fffffff;
    for (int i = 0; i < nvals && i < 256; i++) t->vals[i] = vals[i];
}

static void jb_reset(const uint8_t *p, const uint8_t *end)
{
    jb.p = p;
    jb.end = end;
    jb.buf = 0;
    jb.cnt = 0;
    jb.marker = 0;
    jb.err = 0;
}

/* Jeden bit danych entropijnych: pomija wypelnienie FF00, na znaczniku zwraca zera. */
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
                    if (n == 0) {
                        jb.p++;
                    } else {
                        jb.p--;
                        jb.marker = 1;
                        c = 0;
                    }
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

/* Po RSTn: zeruje bufor bitowy i przeskakuje do znacznika restartu. */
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
    while (l <= 16 && code > t->maxcode[l]) {
        code = (code << 1) | jb_bit();
        l++;
    }
    if (l > 16) { jb.err = 1; return 0; }
    int32_t idx = t->valptr[l] + code - t->mincode[l];
    if (idx < 0 || idx > 255) { jb.err = 1; return 0; }
    return t->vals[idx];
}

/* Baseline: pelny blok. */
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
        if (s == 0) {
            if (r != 15) break;
            k += 16;
            continue;
        }
        k += r;
        if (k > 63) break;
        blk[jpg_zz[k]] = (int16_t)jb_extend(jb_bits(s), s);
        k++;
    }
}

/* Progresywny: pierwszy przebieg DC. */
static void jpg_dc_first(struct jpg_comp *c, int16_t *blk, int Al)
{
    int t = jpg_hdec(&jpg_dc[c->td]);
    if (t > 15) { jb.err = 1; return; }
    int diff = t ? jb_extend(jb_bits(t), t) : 0;
    c->pred += diff;
    blk[0] = (int16_t)(c->pred * (1 << Al));
}

static void jpg_dc_refine(int16_t *blk, int Al)
{
    if (jb_bit()) blk[0] |= (int16_t)(1 << Al);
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
    if (*q != 0) {
        if (jb_bit()) {
            if ((*q & p1) == 0) {
                if (*q >= 0) *q = (int16_t)(*q + p1);
                else *q = (int16_t)(*q + m1);
            }
        }
    }
}

/* Progresywny: poprawki AC (libjpeg-style). */
static void jpg_ac_refine(struct jpg_comp *c, int16_t *blk, int Ss, int Se, int Al)
{
    int p1 = 1 << Al;
    int m1 = -p1;
    int k = Ss;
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
                if (*q != 0) {
                    jpg_refine_coef(q, p1, m1);
                } else {
                    if (--r < 0) break;
                }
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
    if (!jpg_progressive) {
        jpg_block_seq(c, blk);
    } else if (Ss == 0) {
        if (Ah == 0) jpg_dc_first(c, blk, Al);
        else jpg_dc_refine(blk, Al);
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
        /* skan nieprzeplatany: bloki w obrebie wlasnych wymiarow skladowej */
        struct jpg_comp *c = &jpg_c[sc[0]];
        int cw = (jpg_w * c->h + jpg_hmax - 1) / jpg_hmax;
        int ch = (jpg_h * c->v + jpg_vmax - 1) / jpg_vmax;
        int bw = (cw + 7) / 8, bh = (ch + 7) / 8;
        int total = bw * bh;
        for (int n = 0; n < total && !jb.err; n++) {
            if (jpg_restart && n > 0 && n % jpg_restart == 0) jpg_restart_now();
            int by = n / bw;
            int bx = n - by * bw;
            jpg_block(c, c->coef + (by * c->bpl + bx) * 64, Ss, Se, Ah, Al);
        }
    } else {
        int total = jpg_mcux * jpg_mcuy;
        for (int n = 0; n < total && !jb.err; n++) {
            if (jpg_restart && n > 0 && n % jpg_restart == 0) jpg_restart_now();
            int my = n / jpg_mcux;
            int mx = n - my * jpg_mcux;
            for (int i = 0; i < ns; i++) {
                struct jpg_comp *c = &jpg_c[sc[i]];
                for (int v = 0; v < c->v; v++)
                    for (int h = 0; h < c->h; h++)
                        jpg_block(c, c->coef + ((my * c->v + v) * c->bpl + (mx * c->h + h)) * 64,
                                  Ss, Se, Ah, Al);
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
            if (pq) {
                if (d + 2 > e) return;
                v = (uint16_t)img_be16(d);
                d += 2;
            } else {
                if (d >= e) return;
                v = *d++;
            }
            jpg_qt[tq][jpg_zz[k]] = v;
        }
    }
}

static void jpg_dht(const uint8_t *d, const uint8_t *e)
{
    while (e - d >= 17) {
        int tc = d[0] >> 4, th = d[0] & 3;
        const uint8_t *bits = d + 1;
        int total = 0;
        for (int i = 0; i < 16; i++) total += bits[i];
        if (total > 256 || e - d < 17 + total) return;
        struct jpg_huff *t = tc ? &jpg_ac[th] : &jpg_dc[th];
        jpg_build_huff(t, bits, d + 17, total);
        d += 17 + total;
    }
}

static int jpg_sof(const uint8_t *d, const uint8_t *e, int progressive)
{
    if (e - d < 6) return 0;
    if (d[0] != 8) return 0;
    int h = (int)img_be16(d + 1);
    int w = (int)img_be16(d + 3);
    int n = d[5];
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096) return 0;
    if ((uint32_t)w * (uint32_t)h > BROWSER_IMG_PIXELS_LIMIT) return 0;
    if ((n != 1 && n != 3) || e - d < 6 + 3 * n) return 0;

    jpg_w = w;
    jpg_h = h;
    jpg_ncomp = n;
    jpg_progressive = progressive;
    jpg_hmax = 1;
    jpg_vmax = 1;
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
        uint32_t cb = (uint32_t)c->bpl * (uint32_t)c->bpc * 64u * 2u;
        if (cused + cb > BROWSER_WORK_A_MAX) return 0;
        c->coef = (int16_t *)(work_a + cused);
        cused += cb;
        uint32_t pb = (uint32_t)(c->bpl * 8) * (uint32_t)(c->bpc * 8);
        if (pused + pb > BROWSER_WORK_B_MAX) return 0;
        c->plane = work_b + pused;
        c->plane_w = c->bpl * 8;
        pused += pb;
    }
    int16_t *z = (int16_t *)work_a;
    for (uint32_t i = 0; i < cused / 2; i++) z[i] = 0;

    jpg_have_frame = 1;
    return 1;
}

/* IDCT 8x8 (dwuprzebiegowy, stalopozycyjny): in = wspolczynniki po dekwantyzacji. */
static void jpg_idct(const int32_t *in, uint8_t *out, int stride)
{
    int32_t tmp[64];
    for (int v = 0; v < 8; v++) {
        for (int x = 0; x < 8; x++) {
            int64_t s = 0;
            for (int u = 0; u < 8; u++) s += (int64_t)in[v * 8 + u] * jpg_K[u][x];
            tmp[v * 8 + x] = (int32_t)(s >> 12);
        }
    }
    for (int y = 0; y < 8; y++) {
        for (int x = 0; x < 8; x++) {
            int64_t s = 0;
            for (int v = 0; v < 8; v++) s += (int64_t)tmp[v * 8 + x] * jpg_K[v][y];
            int32_t val = (int32_t)(s >> 12) + 128;
            out[y * stride + x] = (uint8_t)clamp255(val);
        }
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
        for (int by = 0; by < c->bpc; by++) {
            for (int bx = 0; bx < c->bpl; bx++) {
                const int16_t *blk = c->coef + (by * c->bpl + bx) * 64;
                for (int k = 0; k < 64; k++) in[k] = (int32_t)blk[k] * (int32_t)jpg_qt[c->tq][k];
                jpg_idct(in, c->plane + by * 8 * c->plane_w + bx * 8, c->plane_w);
            }
        }
    }

    int W = jpg_w, H = jpg_h;
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            int Y = jpg_sample(&jpg_c[0], x, y);
            int R, G, B;
            if (jpg_ncomp == 1) {
                R = G = B = Y;
            } else {
                int Cb = jpg_sample(&jpg_c[1], x, y);
                int Cr = jpg_sample(&jpg_c[2], x, y);
                if (jpg_adobe == 0) {
                    R = Y; G = Cb; B = Cr;
                } else {
                    int cb = Cb - 128, cr = Cr - 128;
                    R = Y + ((91881 * cr + 32768) >> 16);
                    G = Y - ((22554 * cb + 46802 * cr + 32768) >> 16);
                    B = Y + ((116130 * cb + 32768) >> 16);
                    R = clamp255(R); G = clamp255(G); B = clamp255(B);
                }
            }
            work_rgb[(uint32_t)y * (uint32_t)W + (uint32_t)x] =
                ((uint32_t)clamp255(R) << 16) | ((uint32_t)clamp255(G) << 8) | (uint32_t)clamp255(B);
        }
    }
    img_downscale_rgb(work_rgb, W, H);
}

static int img_decode_jpeg(const uint8_t *f, uint32_t size)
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
        uint32_t len = img_be16(f + p);
        if (len < 2 || p + len > size) break;
        const uint8_t *d = f + p + 2;
        const uint8_t *e = f + p + len;
        uint32_t next = p + len;

        switch (m) {
        case 0xC4:
            jpg_dht(d, e);
            break;
        case 0xC0:
        case 0xC1:
            if (!jpg_sof(d, e, 0)) return 0;
            break;
        case 0xC2:
            if (!jpg_sof(d, e, 1)) return 0;
            break;
        case 0xC3: case 0xC5: case 0xC6: case 0xC7:
        case 0xC9: case 0xCA: case 0xCB: case 0xCD: case 0xCE: case 0xCF:
            return 0;                   /* lossless / hierarchiczny / arytmetyczny - nieobslugiwane */
        case 0xDB:
            jpg_dqt(d, e);
            break;
        case 0xDD:
            jpg_restart = (int)img_be16(d);
            break;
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
                int cs = d[1 + 2 * i];
                int found = -1;
                for (int j = 0; j < jpg_ncomp; j++)
                    if (jpg_c[j].id == cs) found = j;
                if (found < 0) return 0;
                sc[i] = found;
                jpg_c[found].td = (uint8_t)((d[2 + 2 * i] >> 4) & 3);
                jpg_c[found].ta = (uint8_t)(d[2 + 2 * i] & 3);
            }
            const uint8_t *q = d + 1 + 2 * ns;
            int Ss = q[0], Se = q[1];
            int Ah = q[2] >> 4, Al = q[2] & 15;
            if (Se > 63) Se = 63;
            jb_reset(e, f + size);
            jpg_scan(sc, ns, Ss, Se, Ah, Al);
            next = (uint32_t)(jb.p - f);
            break; }
        default:
            break;                      /* APPn, COM, DNL itd. - pomijane */
        }
        p = next;
    }
    if (!jpg_have_frame) return 0;
    jpg_output();
    return 1;
}

/* ------------------------------------------------------------------ */
/*  Rozpoznawanie formatu i odtwarzanie strony                        */
/* ------------------------------------------------------------------ */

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
                if (!found) { i = response_length; continue; }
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
                i = close_end;
                in_script = 0;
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
        browser_response_length = 0;
        tab_clear_page();
        address_focused = 0;
        browser_fetch();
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
    copy_text(status, sizeof(status), t->status);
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

/* Czy sciezka konczy sie na obslugiwane rozszerzenie obrazu (ignorujac ?query i #fragment).
 * Sluzy tylko do wyboru duzego bufora; format rozpoznawany jest po naglowku pliku. */
static int path_is_image(const char *path)
{
    int n = 0;
    while (path[n] && path[n] != '?' && path[n] != '#') n++;
    if (n >= 4 && path[n - 4] == '.') {
        char a = (char)lower_char(path[n - 3]);
        char b = (char)lower_char(path[n - 2]);
        char c = (char)lower_char(path[n - 1]);
        if ((a == 'b' && b == 'm' && c == 'p') || (a == 'g' && b == 'i' && c == 'f') ||
            (a == 'p' && b == 'n' && c == 'g') || (a == 'j' && b == 'p' && c == 'g')) return 1;
    }
    if (n >= 5 && path[n - 5] == '.' && lower_char(path[n - 4]) == 'j' && lower_char(path[n - 3]) == 'p' &&
        lower_char(path[n - 2]) == 'e' && lower_char(path[n - 1]) == 'g') return 1;
    return 0;
}

/* Dekoduje odpowiedz HTTP z obrazem do browser_img_pixels i czysci stan strony.
 * Zwraca: 0 blad, 1 BMP, 2 GIF, 3 PNG, 4 JPEG. */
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

    tab_clear_page();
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
    if (data_len >= 8 && data[0] == 0x89 && data[1] == 'P' && data[2] == 'N' && data[3] == 'G') {
        if (!img_decode_png(data, data_len)) return 0;
        is_image_page = 1;
        return 3;
    }
    if (data_len >= 3 && data[0] == 0xFF && data[1] == 0xD8 && data[2] == 0xFF) {
        if (!img_decode_jpeg(data, data_len)) return 0;
        is_image_page = 1;
        return 4;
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
            set_status(kind == 2 ? "Obraz GIF (pierwsza klatka)" :
                       kind == 3 ? "Obraz PNG" :
                       kind == 4 ? "Obraz JPEG" : "Obraz BMP");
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
                draw_round_rect(tx, y + 4, tw - 2, BROWSER_TAB_BAR_H - 4, 0x003B82F6, 0);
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
    y += BROWSER_TAB_BAR_H;
    height -= BROWSER_TAB_BAR_H;

    draw_round_rect(x, y, 610, 24, address_focused ? 0x00FFF4CC : 0x00FFFFFF, 1);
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