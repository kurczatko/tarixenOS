/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#include <kernel/apps/browser.h>
#include <kernel/apps/img_decode.h>
#include <kernel/apps/browser_js.h>
#include <kernel/security/https_net.h>
#include <net/net.h>
#include <drivers/input/keyboard.h>
#include <graphics/okno.h>
#include <graphics/rysowanie.h>
#include <graphics/czcionka.h>
#include <kernel/apps/browser_css.h>
#include <kernel/core/proces.h>
#include <kernel/sys/zegar.h>
#include <fs/system_plikow.h>

#define BROWSER_WIDTH 760
#define BROWSER_HEIGHT 570
#define BROWSER_RESPONSE_MAX 65536
#define BROWSER_PAGE_MAX 32768
#define BROWSER_LINKS_MAX 128
#define BROWSER_CSS_RULES 48
#define BROWSER_STYLE_DEPTH 32
#define BROWSER_FIELDS_MAX 64
#define BROWSER_ONCLICK_MAX 200
#define BROWSER_BUTTON_LABEL_MAX 30

/* Formularze i listy wysuwane. */
#define BROWSER_FORMS_MAX     8
#define BROWSER_SELECT_OPTS   16
#define BROWSER_OPT_LABEL     32
#define BROWSER_OPT_VALUE     64
#define BROWSER_SELECT_ROW_H  12

#define BROWSER_TABS_MAX      8
#define BROWSER_TAB_BAR_H     34
#define BROWSER_TAB_AREA_W    692
#define BROWSER_TAB_MAX_W     170
#define BROWSER_TAB_PLUS_W    28
#define BROWSER_TITLE_MAX     64

#define FIELD_MARKER '\x02'
#define BULLET_MARKER '\x03'
#define IMG_MARKER '\x04'

/* Obszar obrazu w oknie: pod paskiem kart i paskiem adresu. */
#define BROWSER_IMG_AREA_Y    (30 + BROWSER_TAB_BAR_H + 48)
/* Dwa klikniecia w obszarze obrazu w odstepie <= 1 s = zapis obrazu. */
#define BROWSER_DBLCLICK_S    1

/* Obrazy w tekscie strony. */
#define BROWSER_IMG_SLOTS     12
#define BROWSER_IMG_SLOT_W    320
#define BROWSER_IMG_SLOT_H    240
/* Okres wywolania browser_anim_tick() w milisekundach (ustaw zgodnie z timerem). */
#define BROWSER_ANIM_TICK_MS  10

/* Uklad pamieci:
 *   0x03400000 [surowy plik glownego obrazu 9 MB][piksele 740x460x4][indeksy GIF 2 MB]
 *   0x04100000 [bufory dekodera: A 17 MB][B 7 MB][C 8,4 MB]
 *   0x06200000 [pobieranie obrazow w tekscie 4 MB]
 *   0x06600000 [obrazy nieruchome w tekscie 4 MB]
 *   0x06A00000 [klatki animacji GIF 8 MB]
 * Koniec ok. 0x07200000 (~114 MB): QEMU potrzebuje co najmniej -m 128, zalecane -m 192. */
#define BROWSER_IMG_RAW_MAX      (9u * 1024u * 1024u)
#define BROWSER_IMG_OUT_W        740
#define BROWSER_IMG_OUT_H        460
#define BROWSER_IMG_RAW_ADRES    0x03400000u
#define BROWSER_IMG_PIXELS_ADRES (BROWSER_IMG_RAW_ADRES + BROWSER_IMG_RAW_MAX)
#define BROWSER_GIF_INDEX_ADRES  (BROWSER_IMG_PIXELS_ADRES + (uint32_t)BROWSER_IMG_OUT_W * BROWSER_IMG_OUT_H * 4u)
#define BROWSER_GIF_INDEX_BYTES  (1920u * 1080u)

#define BROWSER_WORK_ADRES       0x04100000u
#define BROWSER_WORK_A_BYTES     (17u * 1024u * 1024u)
#define BROWSER_WORK_B_BYTES     (7u * 1024u * 1024u)
#define BROWSER_WORK_B_ADRES     (BROWSER_WORK_ADRES + BROWSER_WORK_A_BYTES)
#define BROWSER_WORK_C_ADRES     (BROWSER_WORK_B_ADRES + BROWSER_WORK_B_BYTES)
#define BROWSER_WORK_C_PIXELS    (1920u * 1088u)

#define BROWSER_SUB_RAW_ADRES    0x06200000u
#define BROWSER_SUB_RAW_MAX      (4u * 1024u * 1024u)
#define BROWSER_IMG_CACHE_ADRES  0x06600000u
#define BROWSER_IMG_CACHE_BYTES  (4u * 1024u * 1024u)
#define BROWSER_ANIM_ADRES       0x06A00000u
#define BROWSER_ANIM_BYTES       (8u * 1024u * 1024u)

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
    uint8_t type;          /* 0 = pole tekstowe, 1 = przycisk wysylajacy formularz, 2 = zwykly przycisk,
                              3 = lista wysuwana (select), 4 = pole ukryte (hidden) */
    uint8_t focused;
    uint8_t in_form;       /* pole lezy wewnatrz <form> */
    uint8_t form_idx;      /* indeks w forms[]; 255 = brak formularza */
    char value[128];
    char name[32];         /* atrybut name: nazwa parametru wysylanego do serwera */
    char id[32];           /* atrybut id (lub automatyczny) - dla JS */
    int cursor;
    uint32_t page_start;
    uint32_t page_width;
    int opt_count;         /* tylko select */
    int sel;
    char opt_label[BROWSER_SELECT_OPTS][BROWSER_OPT_LABEL];
    char opt_value[BROWSER_SELECT_OPTS][BROWSER_OPT_VALUE];
};

struct browser_form {
    char id[32];
    char action[256];
    uint8_t method_get;
};

/* Obraz osadzony w tekscie: jedna klatka (frames == 1) albo animacja GIF. */
struct img_slot {
    uint32_t *pixels;
    int w, h;
    int frames;
    int cur;
    uint32_t elapsed;
    uint16_t delay[IMG_ANIM_MAX_FRAMES];
};

/* Karta przegladarki: zapamietuje ostatnia odpowiedz HTTP, z ktorej strona
 * jest odtwarzana przy przelaczeniu. Karta z obrazem (is_image) pobiera obraz ponownie. */
struct browser_tab {
    char address[256];
    char title[BROWSER_TITLE_MAX];
    char response[BROWSER_RESPONSE_MAX];
    int response_length;
    int scroll_y;
    char status[64];
    uint8_t is_image;
};

struct okno browser_window;
static char address[256] = "http://frogfind.com/";
static char response[BROWSER_RESPONSE_MAX];
static char page[BROWSER_PAGE_MAX];
static uint32_t page_colors[BROWSER_PAGE_MAX];
static uint32_t page_backgrounds[BROWSER_PAGE_MAX];
static uint8_t page_bold[BROWSER_PAGE_MAX];
static uint8_t page_rozmiar[BROWSER_PAGE_MAX];
static uint32_t page_line_y[BROWSER_PAGE_MAX];
static uint32_t page_line_height[BROWSER_PAGE_MAX];
static uint8_t page_align[BROWSER_PAGE_MAX];
static uint8_t page_img_slot[BROWSER_PAGE_MAX];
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
/* Czy parser jest aktualnie wewnatrz <form>. */
static uint8_t page_in_form;

/* Formularze strony. */
static struct browser_form forms[BROWSER_FORMS_MAX];
static int form_count;
static int current_form_idx = -1;

/* Lista wysuwana: ktory select jest otwarty i gdzie narysowano liste (do klikniec). */
static int open_select = -1;
static int select_list_x, select_list_y, select_list_w, select_list_h;

/* Akcje zlecone przez JS (wykonywane dopiero po powrocie z silnika JS). */
static char js_nav_url[256];
static uint8_t js_nav_pending;
static int js_submit_form = -1;

/* Dane POST dla nastepnego browser_fetch. */
static char post_body[768];
static uint32_t post_len;
static uint8_t fetch_is_post;

static char page_title[BROWSER_TITLE_MAX];
static struct browser_tab tabs[BROWSER_TABS_MAX];
static int tab_count = 1;
static int active_tab = 0;
static int browser_response_length;

static char js_elem_id[48][64];
static int js_elem_page[48];
static int js_elem_count;

/* Obrazy w tekscie strony. */
static struct img_slot img_slots[BROWSER_IMG_SLOTS];
static int img_slot_count;
static uint32_t img_cache_used;
static uint32_t img_anim_used;
static uint8_t browser_anim_dirty;
static uint8_t *const img_sub_raw = (uint8_t *)BROWSER_SUB_RAW_ADRES;
static uint32_t *const img_cache_base = (uint32_t *)BROWSER_IMG_CACHE_ADRES;
static uint32_t *const img_anim_base = (uint32_t *)BROWSER_ANIM_ADRES;
/* Klatki bezposrednio otwartego GIF-a zajmuja poczatek tego samego bufora. */
static int browser_main_gif_frames;
static int browser_main_gif_cur;
static uint32_t browser_main_gif_elapsed;
static uint16_t browser_main_gif_delay[IMG_ANIM_MAX_FRAMES];
static char img_url[256];
static char img_host[96];
static char img_path[256];

/* ------------------------------------------------------------------ */
/*  Bufory obrazow                                                    */
/* ------------------------------------------------------------------ */

static uint8_t  *const img_raw = (uint8_t *)BROWSER_IMG_RAW_ADRES;
static uint32_t *const browser_img_pixels = (uint32_t *)BROWSER_IMG_PIXELS_ADRES;
static struct img_buffers img_bufs;
static int browser_img_width = 0;
static int browser_img_height = 0;
static int is_image_page = 0;

/* Dane obrazu do zapisu: offset i dlugosc tresci (bez naglowkow HTTP) w img_raw. */
static uint32_t img_body_off = 0;
static uint32_t img_body_len = 0;
static char img_ext[5] = "";

/* Ostatni klik w obszarze obrazu (sekundy od polnocy) - do wykrycia dwukliku. */
static uint32_t img_click_seconds = 0;
static uint8_t img_click_pending = 0;

static void img_buffers_setup(void)
{
    img_bufs.work_a = (uint8_t *)BROWSER_WORK_ADRES;
    img_bufs.work_a_max = (uint32_t)BROWSER_WORK_A_BYTES;
    img_bufs.work_b = (uint8_t *)BROWSER_WORK_B_ADRES;
    img_bufs.work_b_max = (uint32_t)BROWSER_WORK_B_BYTES;
    img_bufs.work_rgb = (uint32_t *)BROWSER_WORK_C_ADRES;
    img_bufs.work_rgb_max = BROWSER_WORK_C_PIXELS;
    img_bufs.gif_index = (uint8_t *)BROWSER_GIF_INDEX_ADRES;
    img_bufs.gif_index_max = BROWSER_GIF_INDEX_BYTES;
}

/* ------------------------------------------------------------------ */
/*  Deklaracje wyprzedzajace                                          */
/* ------------------------------------------------------------------ */

static void browser_fetch(void);
static void tab_clear_page(void);
static void tab_save_current(void);
static int extract_host_path(char *host, uint32_t host_capacity, char *path, uint32_t path_capacity, uint16_t *port);
static void page_from_response(int response_length);
static int response_location_is_https(void);

/* ------------------------------------------------------------------ */
/*  Funkcje pomocnicze                                                */
/* ------------------------------------------------------------------ */

static int exact_eq(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

/* Rejestr elementow JS: deduplikacja po id (nie po pozycji w tekscie). */
static void js_note_element(const char *tag, const char *id, int page_index)
{
    if (!id || !id[0]) return;
    for (int i = 0; i < js_elem_count; i++) {
        if (exact_eq(js_elem_id[i], id)) return;
    }
    if (js_elem_count >= 48) return;
    int n = 0;
    while (id[n] && n < 63) { js_elem_id[js_elem_count][n] = id[n]; n++; }
    js_elem_id[js_elem_count][n] = 0;
    js_elem_page[js_elem_count] = page_index;
    js_elem_count++;
    js_register_element(tag, id, page_index);
}

/* Zwraca najglebiej zagniezdzony (ostatnio zarejestrowany) element z danej pozycji. */
static const char *js_find_id_by_page(int page_index)
{
    for (int i = js_elem_count - 1; i >= 0; i--) {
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

/* Szuka wartosci atrybutu "name" w zakresie [start, end) znacznika. Zwraca dlugosc
 * wartosci (skopiowanej do out) albo -1, gdy atrybutu nie ma. */
static int find_attr(const char *s, int start, int end, const char *name, char *out, int cap)
{
    int p = start;
    while (p < end) {
        int guard = p;
        while (p < end && (s[p] == ' ' || s[p] == '\t' || s[p] == '\n' || s[p] == '\r' || s[p] == '/')) p++;
        int ns = p;
        while (p < end && s[p] != '=' && s[p] != ' ' && s[p] != '\t' && s[p] != '/') p++;
        int nl = p - ns;
        while (p < end && (s[p] == ' ' || s[p] == '\t')) p++;
        int eq = 0;
        if (p < end && s[p] == '=') {
            eq = 1;
            p++;
            while (p < end && (s[p] == ' ' || s[p] == '\t')) p++;
        }
        int vs = p, ve = p;
        if (eq && p < end) {
            if (s[p] == '"' || s[p] == '\'') {
                char q = s[p];
                p++;
                vs = p;
                while (p < end && s[p] != q) p++;
                ve = p;
                if (p < end) p++;
            } else {
                vs = p;
                while (p < end && s[p] != ' ' && s[p] != '\t' && s[p] != '/') p++;
                ve = p;
            }
        }
        if (nl > 0 && slice_equal_nocase(s, ns, nl, name)) {
            int n = ve - vs;
            if (n >= cap) n = cap - 1;
            if (n < 0) n = 0;
            for (int k = 0; k < n; k++) out[k] = s[vs + k];
            out[n] = 0;
            return n;
        }
        if (p == guard) p++;
    }
    out[0] = 0;
    return -1;
}

/* Tworzy pole formularza (tekst, przycisk, select, hidden). Zwraca wskaznik albo 0. */
static struct browser_field *create_field(uint8_t type, const char *value, int width,
                                          const char *name, const char *id,
                                          int page_start, uint32_t page_width)
{
    if (field_count >= BROWSER_FIELDS_MAX) return 0;
    struct browser_field *f = &fields[field_count++];
    f->x = 0;
    f->y = 0;
    f->width = width;
    f->height = 8;
    f->type = type;
    f->focused = 0;
    f->in_form = page_in_form;
    f->form_idx = (page_in_form && current_form_idx >= 0) ? (uint8_t)current_form_idx : 255;
    f->page_start = (uint32_t)page_start;
    f->page_width = page_width;
    f->opt_count = 0;
    f->sel = 0;
    copy_text(f->name, sizeof(f->name), name ? name : "");
    copy_text(f->id, sizeof(f->id), id ? id : "");
    copy_text(f->value, sizeof(f->value), value ? value : "");
    f->cursor = 0;
    while (f->value[f->cursor]) f->cursor++;
    return f;
}

/* Wstawia znacznik pola i spacje zajmujace jego szerokosc w tekscie strony. */
static void append_field_cells(int *output, int width, const struct browser_style *st,
                               uint32_t line_y, uint32_t line_h)
{
    append_page_character(FIELD_MARKER, output, st->color, st->background, st->bold,
                          st->rozmiar, st->text_align, line_y, line_h);
    for (int w = 1; w < width; w++)
        append_page_character(' ', output, st->color, st->background, st->bold,
                              st->rozmiar, st->text_align, line_y, line_h);
}

/* ------------------------------------------------------------------ */
/*  Adresy URL dla obrazow w tekscie (bez zmieniania globalnego adresu)*/
/* ------------------------------------------------------------------ */

/* Rozwiazuje adres zasobu wzgledem biezacej strony. */
static int url_resolve(const char *link, char *out, int cap)
{
    const char *base = address;
    if (starts_with(link, "http://") || starts_with(link, "https://")) {
        copy_text(out, (uint32_t)cap, link);
        return 1;
    }
    int scheme_len = starts_with(base, "https://") ? 8 : (starts_with(base, "http://") ? 7 : 0);
    if (!scheme_len) return 0;
    int host_end = scheme_len;
    while (base[host_end] && base[host_end] != '/') host_end++;

    char tmp[256];
    int t = 0;
    if (link[0] == '/' && link[1] == '/') {
        for (int k = 0; k < scheme_len && t < 250; k++) tmp[t++] = base[k];
        for (int k = 2; link[k] && t < 250; k++) tmp[t++] = link[k];
    } else if (link[0] == '/') {
        for (int k = 0; k < host_end && t < 250; k++) tmp[t++] = base[k];
        for (int k = 0; link[k] && t < 250; k++) tmp[t++] = link[k];
    } else {
        int last = host_end;
        for (int k = host_end; base[k] && base[k] != '?' && base[k] != '#'; k++)
            if (base[k] == '/') last = k + 1;
        for (int k = 0; k < last && t < 250; k++) tmp[t++] = base[k];
        if (last == host_end && t < 250) tmp[t++] = '/';
        for (int k = 0; link[k] && t < 250; k++) tmp[t++] = link[k];
    }
    tmp[t] = 0;
    copy_text(out, (uint32_t)cap, tmp);
    return 1;
}

/* Dzieli bezwzgledny adres na host, sciezke, port i schemat (bez zmian globali). */
static int url_split(const char *url, char *host, int hcap, char *path, int pcap, uint16_t *port, int *https)
{
    int p = 0;
    if (starts_with(url, "https://")) { *https = 1; p = 8; }
    else if (starts_with(url, "http://")) { *https = 0; p = 7; }
    else return 0;

    int h = 0;
    while (url[p] && url[p] != '/' && url[p] != ':' && h < hcap - 1) host[h++] = url[p++];
    host[h] = 0;
    if (!h) return 0;

    *port = *https ? 443 : 80;
    if (url[p] == ':') {
        p++;
        uint32_t pv = 0;
        while (url[p] >= '0' && url[p] <= '9') { pv = pv * 10 + (uint32_t)(url[p] - '0'); p++; }
        if (pv > 0 && pv <= 65535) *port = (uint16_t)pv;
    }
    if (url[p] != '/') {
        path[0] = '/';
        path[1] = 0;
    } else {
        int k = 0;
        while (url[p] && k < pcap - 1) path[k++] = url[p++];
        path[k] = 0;
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/*  Obrazy w tekscie: pobieranie, dekodowanie, animacja                */
/* ------------------------------------------------------------------ */

/* Pobiera obraz z <img src>, dekoduje go i zwraca indeks slotu (albo -1). */
static int browser_load_inline_image(const char *src)
{
    if (img_slot_count >= BROWSER_IMG_SLOTS) return -1;
    if (!net_ready()) return -1;
    if (!url_resolve(src, img_url, (int)sizeof(img_url))) return -1;

    uint16_t port = 0;
    int https = 0;
    if (!url_split(img_url, img_host, (int)sizeof(img_host), img_path, (int)sizeof(img_path), &port, &https)) return -1;

    int len;
    if (https) len = https_net_get(img_host, port, img_path, (char *)img_sub_raw, BROWSER_SUB_RAW_MAX);
    else       len = net_http_get(img_host, port, img_path, (char *)img_sub_raw, BROWSER_SUB_RAW_MAX);
    if (len <= 0) return -1;

    const char *r = (const char *)img_sub_raw;
    if (!(starts_with(r, "HTTP/1.1 200") || starts_with(r, "HTTP/1.0 200"))) return -1;

    int body = 0;
    while (body + 3 < len && !(r[body] == '\r' && r[body + 1] == '\n' && r[body + 2] == '\r' && r[body + 3] == '\n')) body++;
    if (body + 4 > len) return -1;
    body += 4;

    const uint8_t *data = img_sub_raw + body;
    uint32_t dl = (uint32_t)(len - body);
    struct img_slot *s = &img_slots[img_slot_count];
    s->frames = 1;
    s->cur = 0;
    s->elapsed = 0;

    if (img_detect(data, dl) == IMG_FMT_GIF) {
        uint32_t room_px = (BROWSER_ANIM_BYTES - img_anim_used) / 4u;
        uint32_t *dst = img_anim_base + img_anim_used / 4u;
        int fw = 0, fh = 0, frames = 0;
        if (room_px == 0 ||
            !img_decode_gif_frames(data, dl, &img_bufs, dst, room_px,
                                   BROWSER_IMG_SLOT_W, BROWSER_IMG_SLOT_H,
                                   IMG_ANIM_MAX_FRAMES, s->delay, &fw, &fh, &frames))
            return -1;
        s->pixels = dst;
        s->w = fw;
        s->h = fh;
        s->frames = frames;
        img_anim_used += (uint32_t)frames * (uint32_t)fw * (uint32_t)fh * 4u;
    } else {
        uint32_t room_px = (BROWSER_IMG_CACHE_BYTES - img_cache_used) / 4u;
        if (room_px < (uint32_t)BROWSER_IMG_SLOT_W * (uint32_t)BROWSER_IMG_SLOT_H) return -1;
        uint32_t *dst = img_cache_base + img_cache_used / 4u;
        int w = 0, h = 0;
        if (!img_decode(data, dl, &img_bufs, dst, BROWSER_IMG_SLOT_W, BROWSER_IMG_SLOT_H, &w, &h))
            return -1;
        s->pixels = dst;
        s->w = w;
        s->h = h;
        s->frames = 1;
        img_cache_used += (uint32_t)w * (uint32_t)h * 4u;
    }
    return img_slot_count++;
}

static struct img_slot *img_at(int index_in_page)
{
    int k = page_img_slot[index_in_page];
    return k < img_slot_count ? &img_slots[k] : 0;
}

/* Przesuwa klatki animacji wg uplywu czasu. Wywolywac z timera co BROWSER_ANIM_TICK_MS. */
void browser_anim_tick(void)
{
    if (net_task_busy()) return;
    if (!browser_opened || !browser_window.otwarte) return;
    for (int k = 0; k < img_slot_count; k++) {
        struct img_slot *s = &img_slots[k];
        if (s->frames <= 1) continue;
        s->elapsed += BROWSER_ANIM_TICK_MS;
        int moved = 0;
        for (;;) {
            uint32_t d = s->delay[s->cur];
            if (d < 20) d = 100;
            if (s->elapsed < d) break;
            s->elapsed -= d;
            s->cur = (s->cur + 1) % s->frames;
            moved = 1;
        }
        if (moved) browser_anim_dirty = 1;
    }
    if (is_image_page && browser_main_gif_frames > 1) {
        browser_main_gif_elapsed += BROWSER_ANIM_TICK_MS;
        for (;;) {
            uint32_t d = browser_main_gif_delay[browser_main_gif_cur];
            if (d < 20) d = 100;
            if (browser_main_gif_elapsed < d) break;
            browser_main_gif_elapsed -= d;
            browser_main_gif_cur = (browser_main_gif_cur + 1) % browser_main_gif_frames;
            browser_anim_dirty = 1;
        }
    }
}

/* Przerysowuje okno, jesli ktoras animacja zmienila klatke. Wywolywac z petli glownej. */
void browser_anim_redraw_if_dirty(void)
{
    if (!browser_anim_dirty) return;
    browser_anim_dirty = 0;
    if (browser_opened && browser_window.otwarte) okno_narysuj(&browser_window);
}

/* ------------------------------------------------------------------ */
/*  Obrazy: rozpoznanie, dekodowanie, zapis, dwuklik                  */
/* ------------------------------------------------------------------ */

/* Czy sciezka konczy sie na obslugiwane rozszerzenie obrazu (bez ?query i #fragment). */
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

/* Dekoduje odpowiedz HTTP z obrazem do browser_img_pixels. Zwraca 1 przy sukcesie. */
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
    enum img_format fmt = img_detect(data, data_len);

    browser_main_gif_frames = 0;
    browser_main_gif_cur = 0;
    browser_main_gif_elapsed = 0;
    if (fmt == IMG_FMT_GIF) {
        uint32_t room_px = BROWSER_ANIM_BYTES / 4u;
        int frames = 0;
        if (img_decode_gif_frames(data, data_len, &img_bufs, img_anim_base, room_px,
                                  BROWSER_IMG_OUT_W, BROWSER_IMG_OUT_H,
                                  IMG_ANIM_MAX_FRAMES, browser_main_gif_delay,
                                  &browser_img_width, &browser_img_height, &frames)) {
            browser_main_gif_frames = frames;
            copy_bytes((uint8_t *)browser_img_pixels, (const uint8_t *)img_anim_base,
                       (uint32_t)browser_img_width * (uint32_t)browser_img_height * 4u);
        }
    }

    int ok = browser_main_gif_frames > 0 ||
             img_decode(data, data_len, &img_bufs, browser_img_pixels,
                        BROWSER_IMG_OUT_W, BROWSER_IMG_OUT_H,
                        &browser_img_width, &browser_img_height);
    if (!ok) return 0;

    img_body_off = (uint32_t)body;
    img_body_len = data_len;
    switch (fmt) {
        case IMG_FMT_GIF:  copy_text(img_ext, sizeof(img_ext), "gif"); break;
        case IMG_FMT_PNG:  copy_text(img_ext, sizeof(img_ext), "png"); break;
        case IMG_FMT_JPEG: copy_text(img_ext, sizeof(img_ext), "jpg"); break;
        default:           copy_text(img_ext, sizeof(img_ext), "bmp"); break;
    }
    is_image_page = 1;
    return 1;
}

/* Zapisuje wyswietlany obraz na dysku jako N.ext (N = 1, 2, ...). */
static void browser_save_image(void)
{
    char name[13];
    if (!is_image_page || img_body_len == 0) {
        set_status("Brak obrazu do zapisania");
        return;
    }
    if (fs_wolna_nazwa_numerowana(img_ext, name) < 0) {
        set_status("Brak miejsca na dysku lub zbyt wiele plikow");
        return;
    }
    if (fs_zapisz_nowy_plik(name, (const char *)(img_raw + img_body_off), img_body_len) != 0) {
        set_status("Blad zapisu pliku na dysku");
        return;
    }
    char msg[64] = "Zapisano jako ";
    uint32_t p = 14;
    for (uint32_t i = 0; name[i] && p + 1 < sizeof(msg); i++) msg[p++] = name[i];
    msg[p] = 0;
    set_status(msg);
}

/* ------------------------------------------------------------------ */
/*  Hooki dla silnika JS                                              */
/* ------------------------------------------------------------------ */

/* Pole formularza o danym id (id z HTML albo automatyczne dla elementow z onclick). */
static struct browser_field *field_by_id(const char *id)
{
    if (!id || !id[0]) return 0;
    for (uint32_t fi = 0; fi < field_count; fi++)
        if (fields[fi].id[0] && exact_eq(fields[fi].id, id)) return &fields[fi];
    return 0;
}

/* Odczyt wartosci pola (tekst, select, hidden) o podanym id. */
int js_host_get_field_value(const char *id, char *out, int cap)
{
    struct browser_field *f = field_by_id(id);
    if (!f || f->type == 1 || f->type == 2) return 0;
    copy_text(out, (uint32_t)cap, f->value);
    return 1;
}

/* Zapis wartosci pola; dla select wybiera opcje o takiej wartosci. */
int js_host_set_field_value(const char *id, const char *value)
{
    struct browser_field *f = field_by_id(id);
    if (!f || f->type == 1 || f->type == 2) return 0;
    if (f->type == 3) {
        for (int k = 0; k < f->opt_count; k++) {
            if (exact_eq(f->opt_value[k], value)) {
                f->sel = k;
                copy_text(f->value, sizeof(f->value), f->opt_value[k]);
                break;
            }
        }
    } else {
        copy_text(f->value, sizeof(f->value), value);
        f->cursor = 0;
        while (f->value[f->cursor]) f->cursor++;
    }
    if (browser_opened && browser_window.otwarte) okno_narysuj(&browser_window);
    return 1;
}

/* location.href = ..., location.assign(), window.open(): wykonane po powrocie z JS. */
void js_host_navigate(const char *url)
{
    copy_text(js_nav_url, sizeof(js_nav_url), url);
    js_nav_pending = js_nav_url[0] ? 1 : 0;
    js_submit_form = -1;                      /* wygrywa ostatnia akcja */
}

/* form.submit(): wyslanie formularza o danym id po powrocie z JS. */
int js_host_submit_form(const char *form_id)
{
    for (int i = 0; i < form_count; i++) {
        if (forms[i].id[0] && exact_eq(forms[i].id, form_id)) {
            js_submit_form = i;
            js_nav_pending = 0;
            return 1;
        }
    }
    return 0;
}

int js_host_get_location(char *out, int cap)
{
    copy_text(out, (uint32_t)cap, address);
    return 1;
}

/* Sekundy od polnocy z zegara systemowego. zegar_pobierz zwraca 1 tylko przy zmianie
 * sekundy, ale zawsze wypelnia bufor czasem - wiec jego wartosc zwracana ignorujemy. */
static uint32_t browser_now_seconds(void)
{
    char czas[9];
    zegar_pobierz(czas);
    uint32_t g = (uint32_t)((czas[0] - '0') * 10 + (czas[1] - '0'));
    uint32_t m = (uint32_t)((czas[3] - '0') * 10 + (czas[4] - '0'));
    uint32_t s = (uint32_t)((czas[6] - '0') * 10 + (czas[7] - '0'));
    return g * 3600u + m * 60u + s;
}

/* Wykrywa dwuklik w obszarze obrazu. Zwraca 1 gdy to byl dwuklik. */
static int browser_image_double_click(void)
{
    uint32_t now = browser_now_seconds();
    if (img_click_pending && now >= img_click_seconds &&
        now - img_click_seconds <= BROWSER_DBLCLICK_S) {
        img_click_pending = 0;
        return 1;
    }
    img_click_pending = 1;
    img_click_seconds = now;
    return 0;
}

/* ------------------------------------------------------------------ */
/*  Odtwarzanie strony HTML                                           */
/* ------------------------------------------------------------------ */

static void page_from_response(int response_length)
{
    is_image_page = 0;
    page_in_form = 0;
    img_slot_count = 0;
    img_cache_used = 0;
    img_anim_used = 0;
    browser_anim_dirty = 0;

    int output = 0;
    int in_script = 0;
    int in_style = 0;
    int anchor_active = 0;
    int anchor_start = 0;
    int style_depth = 0;
    int auto_id = 0;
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
    form_count = 0;
    current_form_idx = -1;
    open_select = -1;
    js_nav_pending = 0;
    js_submit_form = -1;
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

            /* Skrypt: tylko kolejkowany. Uruchomi sie po sparsowaniu calej strony. */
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
                    js_queue_script(js_buf, jn);
                }
                int close_end = s_end;
                while (close_end < response_length && response[close_end] != '>') close_end++;
                i = close_end;
                in_script = 0;
                continue;
            }

            int skip_to = -1;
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
                    page_in_form = 0;
                    current_form_idx = -1;
                }
                for (int depth = style_depth - 1; depth >= 0; depth--) {
                    if (text_equal_nocase(tag_stack[depth], tag)) {
                        current_style = style_stack[depth];
                        style_depth = depth;
                        break;
                    }
                }
            } else {
                /* Obraz osadzony: wstawiany jako blok o rozmiarze obrazu. */
                if (text_equal_nocase(tag, "img")) {
                    char src_value[256];
                    if (find_attr(response, name_end, tag_end, "src", src_value, (int)sizeof(src_value)) > 0) {
                        int slot = browser_load_inline_image(src_value);
                        if (slot >= 0) {
                            int iw = img_slots[slot].w;
                            int ih = img_slots[slot].h;
                            if (char_x + iw > 84 * 8) {
                                if (output > 0 && page[output - 1] != '\n')
                                    append_page_character('\n', &output, current_style.color, current_style.background, current_style.bold, current_style.rozmiar, current_style.text_align, current_line_y, current_line_height);
                                current_line_y += current_line_height;
                                current_line_height = 8;
                                char_x = 0;
                            }
                            if (append_page_character(IMG_MARKER, &output, current_style.color, current_style.background, current_style.bold, current_style.rozmiar, current_style.text_align, current_line_y, (uint32_t)ih)) {
                                page_img_slot[output - 1] = (uint8_t)slot;
                                char_x += iw;
                                if ((uint32_t)ih > current_line_height) current_line_height = (uint32_t)ih;
                            }
                        }
                    }
                    i = tag_end;
                    continue;
                }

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
                                 text_equal_nocase(tag, "meta") ||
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
                char onclick_value[BROWSER_ONCLICK_MAX]; int onclick_len = 0;
                char onchange_value[BROWSER_ONCLICK_MAX]; int onchange_len = 0;
                char name_value[32] = {0};
                char elem_id[64]; elem_id[0] = 0;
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
                    } else if (slice_match_nocase(response, attribute_start, attribute_length, "onclick")) {
                        if (val_len > 0 && val_len < (int)sizeof(onclick_value)) {
                            for (int k = 0; k < val_len; k++) onclick_value[k] = response[vs + k];
                            onclick_value[val_len] = 0;
                            onclick_len = val_len;
                        }
                    } else if (slice_match_nocase(response, attribute_start, attribute_length, "onchange")) {
                        if (val_len > 0 && val_len < (int)sizeof(onchange_value)) {
                            for (int k = 0; k < val_len; k++) onchange_value[k] = response[vs + k];
                            onchange_value[val_len] = 0;
                            onchange_len = val_len;
                        }
                    } else if (slice_match_nocase(response, attribute_start, attribute_length, "name") &&
                               (text_equal_nocase(tag, "input") || text_equal_nocase(tag, "button") ||
                                text_equal_nocase(tag, "select") || text_equal_nocase(tag, "textarea"))) {
                        if (val_len > 0 && val_len < (int)sizeof(name_value)) {
                            for (int k = 0; k < val_len; k++) name_value[k] = response[vs + k];
                            name_value[val_len] = 0;
                        }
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
                            action_value[val_len] = 0;
                            action_length = val_len;
                        }
                    } else if (slice_match_nocase(response, attribute_start, attribute_length, "method") &&
                               text_equal_nocase(tag, "form")) {
                        if (val_len > 0 && val_len < (int)sizeof(method_value)) {
                            for (int k = 0; k < val_len; k++) method_value[k] = (char)lower_char(response[vs + k]);
                            method_value[val_len] = 0;
                            method_length = val_len;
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
                            val_value[val_len] = 0;
                            val_length = val_len;
                        }
                    }
                }

                /* Element z id, onclick albo onchange: rejestrujemy go w silniku JS. */
                if ((id_start >= 0 && id_length > 0 && id_length < 64) || onclick_len > 0 || onchange_len > 0) {
                    char id_buf[64];
                    if (id_start >= 0 && id_length > 0 && id_length < 64) {
                        for (int k = 0; k < id_length; k++) id_buf[k] = response[id_start + k];
                        id_buf[id_length] = 0;
                    } else {
                        int an = auto_id++;
                        char dg[12];
                        int dn = 0;
                        do {
                            dg[dn++] = (char)('0' + an % 10);
                            an /= 10;
                        } while (an > 0 && dn < 10);
                        id_buf[0] = '_';
                        id_buf[1] = 'a';
                        int p = 2;
                        while (dn > 0) id_buf[p++] = dg[--dn];
                        id_buf[p] = 0;
                    }
                    copy_text(elem_id, sizeof(elem_id), id_buf);
                    js_note_element(tag, id_buf, output);
                    if (onclick_len > 0)
                        js_register_inline_handler(tag, id_buf, output, onclick_value, onclick_len);
                    if (onchange_len > 0)
                        js_register_inline_change(tag, id_buf, output, onchange_value, onchange_len);
                }

                if (text_equal_nocase(tag, "form") && !closing) {
                    if (form_count < BROWSER_FORMS_MAX) {
                        struct browser_form *fm = &forms[form_count];
                        copy_text(fm->id, sizeof(fm->id), elem_id);
                        copy_text(fm->action, sizeof(fm->action), action_length > 0 ? action_value : "");
                        fm->method_get = (method_length > 0 && text_equal_nocase(method_value, "post")) ? 0 : 1;
                        current_form_idx = form_count++;
                    } else {
                        current_form_idx = -1;
                    }
                    page_in_form = current_form_idx >= 0;
                }

                /* Lista wysuwana: <select> z <option>. */
                if (text_equal_nocase(tag, "select")) {
                    int end_at = -1;
                    for (int k = tag_end + 1; k + 8 <= response_length; k++) {
                        if (response[k] == '<' && response[k + 1] == '/' &&
                            slice_equal_nocase(response, k + 2, 6, "select")) { end_at = k; break; }
                    }
                    int limit = end_at >= 0 ? end_at : response_length;
                    struct browser_field *sf = create_field(3, "", 10, name_value, elem_id, output, 10);
                    if (sf) {
                        int maxlen = 0;
                        int k = tag_end + 1;
                        while (k < limit && sf->opt_count < BROWSER_SELECT_OPTS) {
                            while (k < limit && !(response[k] == '<' && k + 7 < response_length &&
                                                  slice_equal_nocase(response, k + 1, 6, "option") &&
                                                  (response[k + 7] == ' ' || response[k + 7] == '>' ||
                                                   response[k + 7] == '\t' || response[k + 7] == '\n' ||
                                                   response[k + 7] == '/'))) k++;
                            if (k >= limit) break;
                            int os = k + 7;
                            int oe = os;
                            while (oe < limit && response[oe] != '>') oe++;
                            int oi = sf->opt_count;
                            char vbuf[BROWSER_OPT_VALUE];
                            char seltmp[4];
                            int has_val = find_attr(response, os, oe, "value", vbuf, (int)sizeof(vbuf)) >= 0;
                            int is_sel = find_attr(response, os, oe, "selected", seltmp, (int)sizeof(seltmp)) >= 0;
                            char *lab = sf->opt_label[oi];
                            int ln = 0, last_sp = 1;
                            int m = oe + 1;
                            while (m < limit && response[m] != '<') {
                                char ch = response[m++];
                                if (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r') {
                                    if (!last_sp && ln < BROWSER_OPT_LABEL - 1) { lab[ln++] = ' '; last_sp = 1; }
                                    continue;
                                }
                                if (ln < BROWSER_OPT_LABEL - 1) lab[ln++] = ch;
                                last_sp = 0;
                            }
                            while (ln > 0 && lab[ln - 1] == ' ') ln--;
                            lab[ln] = 0;
                            copy_text(sf->opt_value[oi], BROWSER_OPT_VALUE, has_val ? vbuf : lab);
                            if (is_sel) sf->sel = oi;
                            if (ln > maxlen) maxlen = ln;
                            sf->opt_count++;
                            k = m;
                        }
                        if (sf->opt_count > 0) copy_text(sf->value, sizeof(sf->value), sf->opt_value[sf->sel]);
                        int sw = maxlen + 3;
                        if (sw < 8) sw = 8;
                        if (sw > 30) sw = 30;
                        sf->width = sw;
                        sf->page_width = (uint32_t)sw;
                        append_field_cells(&output, sw, &current_style, current_line_y, current_line_height);
                    }
                    int e = end_at >= 0 ? end_at : response_length;
                    while (e < response_length && response[e] != '>') e++;
                    skip_to = e;
                }

                if (text_equal_nocase(tag, "input") || text_equal_nocase(tag, "button")) {
                    int is_button_tag = text_equal_nocase(tag, "button");
                    int button_like = is_button_tag || text_equal_nocase(type_value, "button") ||
                                      text_equal_nocase(type_value, "submit") || text_equal_nocase(type_value, "reset");

                    if (button_like) {
                        /* Etykieta <button>...</button>: tekst miedzy znacznikami (bez tagow). */
                        if (is_button_tag && val_length == 0) {
                            int end_at = -1;
                            for (int k = tag_end + 1; k + 8 < response_length; k++) {
                                if (response[k] == '<' && response[k + 1] == '/' &&
                                    slice_equal_nocase(response, k + 2, 6, "button")) { end_at = k; break; }
                            }
                            int limit = end_at >= 0 ? end_at : response_length;
                            int ln = 0;
                            int in_tag = 0;
                            int last_sp = 1;
                            for (int m = tag_end + 1; m < limit && ln < BROWSER_BUTTON_LABEL_MAX; m++) {
                                char ch = response[m];
                                if (ch == '<') { in_tag = 1; continue; }
                                if (ch == '>') { in_tag = 0; continue; }
                                if (in_tag) continue;
                                if (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r') {
                                    if (!last_sp) { val_value[ln++] = ' '; last_sp = 1; }
                                    continue;
                                }
                                val_value[ln++] = ch;
                                last_sp = 0;
                            }
                            while (ln > 0 && val_value[ln - 1] == ' ') ln--;
                            val_value[ln] = 0;
                            val_length = ln;
                            if (end_at >= 0) {
                                int e = end_at;
                                while (e < response_length && response[e] != '>') e++;
                                skip_to = e;
                            }
                        }

                        int wants_submit = (is_button_tag && !text_equal_nocase(type_value, "button") &&
                                            !text_equal_nocase(type_value, "reset")) ||
                                           text_equal_nocase(type_value, "submit");
                        uint8_t ftype = (wants_submit && page_in_form) ? 1 : 2;
                        int btn_width = val_length > 0 ? val_length + 4 : 10;
                        if (btn_width > 30) btn_width = 30;
                        create_field(ftype, val_value, btn_width, name_value, elem_id, output, (uint32_t)btn_width);
                        append_page_character(FIELD_MARKER, &output, current_style.color, current_style.background, current_style.bold, current_style.rozmiar, current_style.text_align, current_line_y, current_line_height);
                        for (int w = 1; w < btn_width; w++) {
                            if (output + 1 < BROWSER_PAGE_MAX) { page[output] = ' '; page_colors[output] = current_style.color; page_backgrounds[output] = current_style.background; page_bold[output] = current_style.bold; page_rozmiar[output] = current_style.rozmiar; page_line_y[output] = current_line_y; page_line_height[output] = current_line_height; output++; }
                        }
                    } else if (text_equal_nocase(type_value, "hidden")) {
                        create_field(4, val_value, 0, name_value, elem_id, output, 0);
                    } else {
                        int txt_width = 20;
                        create_field(0, val_value, txt_width, name_value, elem_id, output, (uint32_t)txt_width);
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
            i = (skip_to > tag_end) ? skip_to : tag_end;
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

    /* Dopiero teraz, gdy caly dokument jest znany, uruchamiamy skrypty. */
    js_run_pending();

    /* Skrypty ladowania nie moga wymusic nawigacji (unikamy petli). */
    js_nav_pending = 0;
    js_submit_form = -1;
}

/* ------------------------------------------------------------------ */
/*  Adresy i polaczenia                                               */
/* ------------------------------------------------------------------ */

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
    else {
        /* brak przedrostka: dopisz "http://" do paska adresu */
        uint32_t n = 0, i = 0;
        if (!address[0] || address[0] == '/') return 0;
        while (address[i] && address[i] != '/' && address[i] != '?') {
            if (address[i] == ':' && address[i + 1] == '/') return 0;   /* np. ftp:// */
            i++;
        }
        while (address[n]) n++;
        if (n + 7 >= sizeof(address)) return 0;
        for (i = n + 1; i > 0; i--) address[i + 6] = address[i - 1];
        copy_bytes(address, "http://", 7);
        address_cursor = 0;
        cursor = address + 7;
    }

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
/*  Rysowanie pomocnicze i karty                                      */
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
    img_slot_count = 0;
    img_cache_used = 0;
    img_anim_used = 0;
    form_count = 0;
    current_form_idx = -1;
    open_select = -1;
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

static void browser_fetch_now(void)
{
    char host[96];
    char path[256];
    uint16_t port = 0;
    int parsed = extract_host_path(host, sizeof(host), path, sizeof(path), &port);
    int length;
    int stored = 0;
    int is_post = fetch_is_post;
    fetch_is_post = 0;
    if (parsed == 0) { set_status("Nieprawidlowy adres"); okno_narysuj(&browser_window); return; }
    if (is_post && browser_use_https) {
        set_status("POST przez HTTPS: brak obslugi w https_net");
        okno_narysuj(&browser_window);
        return;
    }
    if (!net_ready()) { net_init(); if (!net_ready()) { set_status("Brak sieci: sterownik/DHCP niedostepne"); okno_narysuj(&browser_window); return; } }

    int want_img = path_is_image(path);
    char *buf = want_img ? (char *)img_raw : response;
    uint32_t cap = want_img ? (uint32_t)BROWSER_IMG_RAW_MAX : (uint32_t)sizeof(response);

    set_status(want_img ? "Pobieranie obrazu... czekaj" : (is_post ? "Wysylanie formularza... czekaj" : "Laczenie... czekaj"));
    okno_narysuj(&browser_window);

    if (browser_use_https) {
        length = https_net_get(host, port, path, buf, cap);
    } else if (is_post) {
        length = net_http_post(host, port, path, (const uint8_t *)post_body, (uint16_t)post_len, buf, cap);
    } else {
        length = net_http_get(host, port, path, buf, cap);
    }
    if (length < 0) {
        if (browser_use_https) {
            set_status(https_net_error_string(length));
        } else {
            if (length == -2) set_status("Blad DNS");
            else if (length == -3) set_status("Nie mozna znalezc bramy ARP");
            else if (length == -4) set_status("Polaczenie TCP nieudane");
            else if (length == -5) set_status("Zadanie zbyt dlugie");
            else set_status("Blad pobierania strony");
        }
        page[0] = 0;
        page_title[0] = 0;
        is_image_page = 0;
    } else if (want_img) {
        if (starts_with(buf, "HTTP/1.1 30") || starts_with(buf, "HTTP/1.0 30")) {
            set_status("Przekierowanie; otworz nowy adres recznie");
            tab_clear_page();
        } else if (browser_show_image((const uint8_t *)buf, length)) {
            set_status(img_ext[0] == 'g' ? (browser_main_gif_frames > 1
                           ? "Animowany GIF - dwuklik zapisuje"
                           : "GIF: odczytano 1 klatke - dwuklik zapisuje") :
                       img_ext[0] == 'p' ? "Obraz PNG - dwuklik zapisuje" :
                       img_ext[0] == 'j' ? "Obraz JPEG - dwuklik zapisuje" :
                                           "Obraz BMP - dwuklik zapisuje");
        } else {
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

/* Cale ladowanie (DNS, polaczenie, TLS, dane, obrazki) ma wspolny limit. */
static void browser_fetch_job(void)
{
    net_limit_begin();
    browser_fetch_now();
    if (net_limit_expired()) {
        set_status("Przekroczono 10 s: blad lub niepelna strona");
        okno_narysuj(&browser_window);
    }
    net_limit_end();
}

/* Zleca pobieranie w tle; z wnetrza pobierania (np. JS) dziala od razu. */
static void browser_fetch(void)
{
    if (net_task_inside()) { browser_fetch_now(); return; }
    net_task_start(browser_fetch_job);
}

/* Czy pobieranie trwa, a pytajacy jest spoza niego. */
static int browser_busy(void)
{
    return net_task_busy() && !net_task_inside();
}

/* ------------------------------------------------------------------ */
/*  Formularze, rysowanie, zdarzenia                                  */
/* ------------------------------------------------------------------ */

static const char form_hex[] = "0123456789ABCDEF";

/* Dopisuje wartosc zakodowana procentowo (application/x-www-form-urlencoded). */
static void url_encode_append(char *dst, uint32_t cap, uint32_t *len, const char *src)
{
    for (uint32_t k = 0; src[k]; k++) {
        unsigned char ch = (unsigned char)src[k];
        int safe = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') ||
                   ch == '-' || ch == '_' || ch == '.' || ch == '~';
        if (safe) {
            if (*len + 1 < cap) dst[(*len)++] = (char)ch;
        } else if (ch == ' ') {
            if (*len + 1 < cap) dst[(*len)++] = '+';
        } else if (*len + 3 < cap) {
            dst[(*len)++] = '%';
            dst[(*len)++] = form_hex[ch >> 4];
            dst[(*len)++] = form_hex[ch & 15];
        }
    }
    dst[*len] = 0;
}

/* name=value&name2=value2 dla jednego formularza. Przycisk submit trafia do danych
 * tylko wtedy, gdy to on zostal kliknieto. Pola bez name sa pomijane (jak w HTML). */
static uint32_t build_form_data(int form_idx, struct browser_field *clicked, char *out, uint32_t cap)
{
    uint32_t n = 0;
    out[0] = 0;
    for (uint32_t fi = 0; fi < field_count; fi++) {
        struct browser_field *f = &fields[fi];
        if (f->form_idx != (uint8_t)form_idx || !f->name[0]) continue;
        if (f->type == 2) continue;
        if (f->type == 1 && f != clicked) continue;
        if (n && n + 1 < cap) out[n++] = '&';
        url_encode_append(out, cap, &n, f->name);
        if (n + 1 < cap) out[n++] = '=';
        url_encode_append(out, cap, &n, f->value);
    }
    out[n] = 0;
    return n;
}

static void browser_submit_form_idx(int form_idx, struct browser_field *clicked)
{
    if (form_idx < 0 || form_idx >= form_count) {
        set_status("Brak formularza do wyslania");
        okno_narysuj(&browser_window);
        return;
    }
    struct browser_form *fm = &forms[form_idx];
    char target[sizeof(address)];

    if (fm->action[0]) {
        if (!url_resolve(fm->action, target, (int)sizeof(target))) {
            set_status("Nieprawidlowy adres formularza");
            okno_narysuj(&browser_window);
            return;
        }
    } else {
        copy_text(target, sizeof(target), address);
    }
    for (int k = 0; target[k]; k++) {
        if (target[k] == '#' || (fm->method_get && target[k] == '?')) { target[k] = 0; break; }
    }

    uint32_t dlen = build_form_data(form_idx, clicked, post_body, sizeof(post_body));
    if (dlen + 4 >= sizeof(post_body)) {
        set_status("Za dlugie dane formularza");
        okno_narysuj(&browser_window);
        return;
    }
    uint32_t tlen = 0;
    while (target[tlen]) tlen++;

    if (fm->method_get) {
        if (dlen) {
            if (tlen + 1 + dlen >= sizeof(address)) {
                set_status("Za dlugie dane formularza (GET)");
                okno_narysuj(&browser_window);
                return;
            }
            target[tlen++] = '?';
            for (uint32_t k = 0; k < dlen; k++) target[tlen++] = post_body[k];
            target[tlen] = 0;
        }
        fetch_is_post = 0;
    } else {
        post_len = dlen;
        fetch_is_post = 1;
    }
    copy_text(address, sizeof(address), target);
    address_focused = 0;
    browser_fetch();
}

/* Wykonuje nawigacje / wysylanie zlecone przez JS (po powrocie z silnika). */
static void browser_run_js_actions(void)
{
    if (js_submit_form >= 0) {
        int fi = js_submit_form;
        js_submit_form = -1;
        js_nav_pending = 0;
        browser_submit_form_idx(fi, 0);
        return;
    }
    if (js_nav_pending) {
        js_nav_pending = 0;
        if (!copy_resolved_link(js_nav_url)) {
            set_status("Nieprawidlowy adres (JS)");
            okno_narysuj(&browser_window);
            return;
        }
        address_focused = 0;
        focused_field = -1;
        for (uint32_t fi = 0; fi < field_count; fi++) fields[fi].focused = 0;
        browser_fetch();
    }
}

/* Maski krycia 0..255 (wygladzone krawedzie), 16x20. */
static const uint8_t lock_closed[20][16] = {
    {  0,  0,  0,  0,  0,  0, 16, 64, 64, 16,  0,  0,  0,  0,  0,  0},
    {  0,  0,  0,  0, 12,147,251,255,255,251,147, 12,  0,  0,  0,  0},
    {  0,  0,  0,  0,187,255,255,219,219,255,255,187,  0,  0,  0,  0},
    {  0,  0,  0, 92,255,243, 72,  0,  0, 72,243,255, 92,  0,  0,  0},
    {  0,  0,  0,175,255,131,  0,  0,  0,  0,131,255,175,  0,  0,  0},
    {  0,  0,  0,191,255, 72,  0,  0,  0,  0, 72,255,191,  0,  0,  0},
    {  0,  0,  0,191,255, 64,  0,  0,  0,  0, 64,255,191,  0,  0,  0},
    {  0,  0,  0,191,255, 64,  0,  0,  0,  0, 64,255,191,  0,  0,  0},
    {  0,  0,  0,191,255, 64,  0,  0,  0,  0, 64,255,191,  0,  0,  0},
    {  0,  4,155,251,255,255,255,255,255,255,255,255,251,155,  4,  0},
    {  0, 96,255,255,255,255,255,255,255,255,255,255,255,255, 96,  0},
    {  0,128,255,255,255,255,243,128,128,243,255,255,255,255,128,  0},
    {  0,128,255,255,255,255,128,  0,  0,128,255,255,255,255,128,  0},
    {  0,128,255,255,255,255,128,  0,  0,128,255,255,255,255,128,  0},
    {  0,128,255,255,255,255,243, 44, 44,243,255,255,255,255,128,  0},
    {  0,128,255,255,255,255,255, 64, 64,255,255,255,255,255,128,  0},
    {  0,128,255,255,255,255,255,159,159,255,255,255,255,255,128,  0},
    {  0, 96,255,255,255,255,255,255,255,255,255,255,255,255, 96,  0},
    {  0,  4,155,251,255,255,255,255,255,255,255,255,251,155,  4,  0},
    {  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0},
};
static const uint8_t lock_open[20][16] = {
    {  0,  0,  0,  0,  0, 72,195,247,247,195, 72,  0,  0,  0,  0,  0},
    {  0,  0,  0,  0,112,255,255,255,255,255,255,112,  0,  0,  0,  0},
    {  0,  0,  0, 48,255,255,151, 44, 44,151,255,255, 48,  0,  0,  0},
    {  0,  0,  0,159,255,167,  0,  0,  0,  0,167,255,159,  0,  0,  0},
    {  0,  0,  0,191,255, 80,  0,  0,  0,  0, 80,255,191,  0,  0,  0},
    {  0,  0,  0,191,255, 64,  0,  0,  0,  0, 64,255,191,  0,  0,  0},
    {  0,  0,  0, 48, 64, 16,  0,  0,  0,  0, 64,255,191,  0,  0,  0},
    {  0,  0,  0,  0,  0,  0,  0,  0,  0,  0, 64,255,191,  0,  0,  0},
    {  0,  0,  0,  0,  0,  0,  0,  0,  0,  0, 64,255,191,  0,  0,  0},
    {  0,  4,155,251,255,255,255,255,255,255,255,255,251,155,  4,  0},
    {  0, 96,255,255,255,255,255,255,255,255,255,255,255,255, 96,  0},
    {  0,128,255,255,255,255,243,128,128,243,255,255,255,255,128,  0},
    {  0,128,255,255,255,255,128,  0,  0,128,255,255,255,255,128,  0},
    {  0,128,255,255,255,255,128,  0,  0,128,255,255,255,255,128,  0},
    {  0,128,255,255,255,255,243, 44, 44,243,255,255,255,255,128,  0},
    {  0,128,255,255,255,255,255, 64, 64,255,255,255,255,255,128,  0},
    {  0,128,255,255,255,255,255,159,159,255,255,255,255,255,128,  0},
    {  0, 96,255,255,255,255,255,255,255,255,255,255,255,255, 96,  0},
    {  0,  4,155,251,255,255,255,255,255,255,255,255,251,155,  4,  0},
    {  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0},
};

/* Rysuje maske, mieszajac kolor ikony z tlem paska; lekki gradient na korpusie. */
static void draw_lock_mask(int x, int y, const uint8_t mask[20][16], uint32_t color, uint32_t bg)
{
    for (int py = 0; py < 20; py++) {
        uint32_t shade = py < 9 ? 100 : 112 - (uint32_t)(py - 9) * 3;
        for (int px = 0; px < 16; px++) {
            uint32_t a = mask[py][px], out = 0;
            if (!a) continue;
            for (int c = 0; c < 24; c += 8) {
                uint32_t fg = ((color >> c) & 0xFF) * shade / 100;
                if (fg > 255) fg = 255;
                out |= ((fg * a + ((bg >> c) & 0xFF) * (255 - a)) / 255) << c;
            }
            rysuj_piksel(x + px, y + py, out);
        }
    }
}

/* Klodka w pasku adresu. Zwraca szerokosc zajeta przez ikone (0 = brak). */
static int draw_lock(int x, int y, uint32_t bg)
{
    if (starts_with(address, "https://")) {
        /* zielona dopiero, gdy trwa laczenie albo strona sie wczytala */
        if (!net_task_busy() && !page[0] && !is_image_page) return 0;
        draw_lock_mask(x + 7, y + 2, lock_closed, 0x0016A34A, bg);
        return 20;
    }
    if (starts_with(address, "http://")) {
        draw_lock_mask(x + 7, y + 2, lock_open, 0x00DC2626, bg);
        return 20;
    }
    return 0;
}

static void browser_draw(int x, int y, int width, int height)
{
    uint32_t scroll_y = page_scroll_y;

    /* strona moze byc w polowie parsowania: nie rysuj jej */
    if (browser_busy()) {
        int by = y + BROWSER_TAB_BAR_H;   /* pasek adresu z klodka */
        draw_round_rect(x, by, 610, 24, 0x00FFFFFF, 1);
        int icon = draw_lock(x, by, 0x00FFFFFF);
        rysuj_tekst_chicago(x + 8 + icon, by + 8, address, 0x00000000);
        rysuj_tekst_chicago(x, by + 30, status, 0x00000000);
        rysuj_tekst_chicago(x, by + 54, "Ladowanie strony...", 0x00000000);
        return;
    }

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
    int icon = draw_lock(x, y, address_focused ? 0x00FFF4CC : 0x00FFFFFF);
    int addr_scroll_x = 0;
    if (address_focused) {
        int addr_len = 0;
        while (address[addr_len]) addr_len++;
        int visible_chars = icon ? 71 : 74;
        if (addr_len > visible_chars) {
            int start_char = address_cursor - visible_chars + 1;
            if (start_char < 0) start_char = 0;
            if (start_char > addr_len - visible_chars) start_char = addr_len - visible_chars;
            addr_scroll_x = -start_char * 8;
        }
    }
    rysuj_tekst_chicago(x + 8 + icon + addr_scroll_x, y + 8, address, 0x00000000);
    if (address_focused) {
        int cursor_x = x + 8 + icon + address_cursor * 8 + addr_scroll_x;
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
                uint32_t *frame = browser_main_gif_frames > 1
                    ? img_anim_base + (uint32_t)browser_main_gif_cur *
                      (uint32_t)browser_img_width * (uint32_t)browser_img_height
                    : browser_img_pixels;
                uint32_t col = frame[iy * browser_img_width + ix];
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
                    if (fields[fi].page_start == (uint32_t)idx && fields[fi].type != 4) {
                        fw = fields[fi].page_width > 0 ? (int)fields[fi].page_width : 20;
                        if (fw > 40) fw = 40;
                        break;
                    }
                }
                cw = fw * 8;
            } else if (c == BULLET_MARKER) {
                cw = 8;
            } else if (c == IMG_MARKER) {
                struct img_slot *s = img_at(idx);
                cw = s ? s->w : 0;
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
                    if (fields[fi].page_start == (uint32_t)i && fields[fi].type != 4) {
                        fw = fields[fi].page_width > 0 ? (int)fields[fi].page_width : 20;
                        if (fw > 40) fw = 40;
                        break;
                    }
                }
                char_x += fw * 8;
            } else if (c == BULLET_MARKER) {
                char_x += 8;
            } else if (c == IMG_MARKER) {
                struct img_slot *s = img_at(i);
                char_x += s ? s->w : 0;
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
                if (fields[fi].page_start == (uint32_t)i && fields[fi].type != 4) { f = &fields[fi]; break; }
            }
            if (f) {
                int fw = f->page_width > 0 ? (int)f->page_width : 20;
                if (fw > 40) fw = 40;
                int box_x = character_x - 2;
                int box_y = character_y - 2;
                int box_w = fw * 8 + 4;
                int box_h = 10;
                if (f->type == 0) {
                    rysuj_prostokat(box_x, box_y, box_w, box_h, f->focused ? 0x003B82F6 : 0x00FFFFFF);
                    rysuj_prostokat(box_x + 1, box_y + 1, box_w - 2, box_h - 2, 0x00000000);
                    rysuj_prostokat(box_x + 2, box_y + 2, box_w - 4, box_h - 4, 0x00FFFFFF);
                    rysuj_tekst_chicago(box_x + 4, box_y + 2, f->value, 0x00000000);
                    if (f->focused) {
                        int cx = box_x + 4 + f->cursor * 8;
                        if (cx > box_x + box_w - 8) cx = box_x + box_w - 8;
                        rysuj_prostokat(cx, box_y + 3, 2, 6, 0x00000000);
                    }
                } else if (f->type == 3) {
                    rysuj_prostokat(box_x, box_y, box_w, box_h, 0x00334155);
                    rysuj_prostokat(box_x + 1, box_y + 1, box_w - 2, box_h - 2, 0x00FFFFFF);
                    char lab[BROWSER_OPT_LABEL];
                    copy_text(lab, sizeof(lab), f->opt_count > 0 ? f->opt_label[f->sel] : "");
                    int maxc = fw - 2;
                    if (maxc < 1) maxc = 1;
                    for (int q = 0; lab[q]; q++) if (q >= maxc) { lab[q] = 0; break; }
                    rysuj_tekst_chicago(box_x + 4, box_y + 2, lab, 0x00000000);
                    rysuj_prostokat(box_x + box_w - 12, box_y + 1, 11, box_h - 2, 0x00E2E8F0);
                    rysuj_tekst_chicago(box_x + box_w - 10, box_y + 2, "v", 0x00334155);
                } else {
                    uint32_t bg = f->type == 1 ? 0x003B82F6 : 0x00E2E8F0;
                    uint32_t fg = f->type == 1 ? 0x00FFFFFF : 0x00000000;
                    rysuj_prostokat(box_x, box_y, box_w, box_h, 0x00334155);
                    rysuj_prostokat(box_x + 1, box_y + 1, box_w - 2, box_h - 2, bg);
                    rysuj_tekst_chicago(box_x + 4, box_y + 2, f->value, fg);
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
        if (c == IMG_MARKER) {
            struct img_slot *s = img_at(i);
            if (s && s->pixels) {
                int iw = s->w, ih = s->h;
                uint32_t *src = s->pixels + (uint32_t)s->cur * (uint32_t)iw * (uint32_t)ih;
                for (int iy = 0; iy < ih; iy++) {
                    int py = character_y + iy;
                    if (py >= y + height - 8) break;
                    for (int ix = 0; ix < iw; ix++) {
                        int px = character_x + ix;
                        if (px >= x + width - 4) break;
                        rysuj_piksel(px, py, src[(uint32_t)iy * (uint32_t)iw + (uint32_t)ix]);
                    }
                }
                char_x += iw;
            }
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

    /* Otwarta lista wysuwana rysowana na wierzchu (pod polem albo nad nim, gdy brak miejsca). */
    if (open_select >= 0 && open_select < (int)field_count && fields[open_select].type == 3) {
        struct browser_field *sf = &fields[open_select];
        int ow = sf->width;
        for (int r = 0; r < sf->opt_count; r++) {
            int l = 0;
            while (sf->opt_label[r][l]) l++;
            if (l * 8 + 10 > ow) ow = l * 8 + 10;
        }
        if (ow < 80) ow = 80;
        int oh = sf->opt_count * BROWSER_SELECT_ROW_H + 2;
        int ox = sf->x;
        int oy = sf->y + sf->height;
        if (ox + ow > x + width - 4) ow = x + width - 4 - ox;
        if (oy + oh > y + height - 4) oy = sf->y - oh;
        if (oy < y + 48) oy = y + 48;
        select_list_x = ox; select_list_y = oy; select_list_w = ow; select_list_h = oh;
        rysuj_prostokat(ox, oy, ow, oh, 0x00334155);
        rysuj_prostokat(ox + 1, oy + 1, ow - 2, oh - 2, 0x00FFFFFF);
        for (int r = 0; r < sf->opt_count; r++) {
            int ry = oy + 1 + r * BROWSER_SELECT_ROW_H;
            if (r == sf->sel) rysuj_prostokat(ox + 1, ry, ow - 2, BROWSER_SELECT_ROW_H, 0x00BFDBFE);
            rysuj_tekst_chicago(ox + 4, ry + 2, sf->opt_label[r], 0x00000000);
        }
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
        if (page[i] == IMG_MARKER && page_line_y[i] <= target_y && target_y < page_line_y[i] + page_line_height[i]) {
            struct img_slot *s = img_at(i);
            int w = s ? s->w : 0;
            if (target_px >= char_x && target_px < char_x + w) {
                page_index = i;
                break;
            }
        }
        if (page_line_y[i] <= target_y && target_y < page_line_y[i] + page_line_height[i]) {
            if (page[i] != FIELD_MARKER && page[i] != '\x01' && page[i] != IMG_MARKER) {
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
                    if (fields[fi].page_start == (uint32_t)i && fields[fi].type != 4) {
                        fw = fields[fi].page_width > 0 ? (int)fields[fi].page_width : 20;
                        if (fw > 40) fw = 40;
                        break;
                    }
                }
                char_x += fw * 8;
            } else if (page[i] == BULLET_MARKER) {
                char_x += 8;
            } else if (page[i] == IMG_MARKER) {
                struct img_slot *s = img_at(i);
                char_x += s ? s->w : 0;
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
    if (net_task_busy()) return;
    int total_height = 0;
    if (!browser_opened || !browser_window.otwarte || !okno_czy_aktywne(&browser_window) || !delta) return;
    open_select = -1;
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
    if (net_task_busy()) return;
    /* otwarta lista wysuwana: klik w liste wybiera pozycje, klik gdziekolwiek zamyka liste */
    if (open_select >= 0) {
        struct browser_field *sf = &fields[open_select];
        int in_list = x >= select_list_x && x < select_list_x + select_list_w &&
                      y >= select_list_y && y < select_list_y + select_list_h;
        open_select = -1;
        if (in_list) {
            int row = (y - select_list_y - 1) / BROWSER_SELECT_ROW_H;
            if (row >= 0 && row < sf->opt_count) {
                int changed = row != sf->sel;
                sf->sel = row;
                copy_text(sf->value, sizeof(sf->value), sf->opt_value[row]);
                if (changed && sf->id[0]) js_dispatch_change(sf->id);
                if (js_submit_form >= 0 || js_nav_pending) { browser_run_js_actions(); return; }
            }
        }
        okno_narysuj(&browser_window);
        return;
    }

    /* obraz glowny: pojedynczy klik nic nie robi, dwuklik zapisuje plik */
    if (is_image_page && y >= BROWSER_IMG_AREA_Y) {
        if (browser_image_double_click()) browser_save_image();
        okno_narysuj(&browser_window);
        return;
    }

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
        struct browser_field *f = &fields[field];
        address_focused = 0;
        for (uint32_t fi = 0; fi < field_count; fi++) fields[fi].focused = 0;
        if (f->type == 0) {
            focused_field = field;
            f->focused = 1;
        } else {
            focused_field = -1;
        }
        if (f->type == 3 && f->opt_count > 0) open_select = field;
        okno_narysuj(&browser_window);

        const char *jid = f->id[0] ? f->id : js_find_id_by_page(f->page_start);
        if (jid) js_dispatch_click(jid);

        if (js_submit_form >= 0 || js_nav_pending) {      /* JS sam zdecydowal, co wyslac */
            open_select = -1;
            browser_run_js_actions();
            return;
        }
        if (f->type == 1) browser_submit_form_idx(f->form_idx == 255 ? -1 : f->form_idx, f);
        else okno_narysuj(&browser_window);
        return;
    }

    int link = browser_link_at(x, y);
    if (link >= 0) {
        const char *jid = js_find_id_by_page(links[link].start);
        if (jid) js_dispatch_click(jid);
        if (js_submit_form >= 0 || js_nav_pending) { browser_run_js_actions(); return; }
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
    if (net_task_busy()) return;   /* nie resetuj stanu w trakcie pobierania */
    css_init();
    js_init();
    img_buffers_setup();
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
    if (net_task_busy()) return;
    if (!browser_opened || !browser_window.otwarte || !okno_czy_aktywne(&browser_window)) return;

    open_select = -1;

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
            /* Enter w polu wysyla formularz tylko gdy pole lezy w <form> */
            if (f->in_form) browser_submit_form_idx(f->form_idx == 255 ? -1 : f->form_idx, 0);
            okno_narysuj(&browser_window);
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