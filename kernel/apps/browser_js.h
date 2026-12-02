/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#ifndef BROWSER_JS_H
#define BROWSER_JS_H

#include <include/printf/types.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Stan silnika: czysci wszystko (wywolywane przy kazdej nowej stronie). */
void js_init(void);

/* Wykonuje program od razu. Zwraca 1 przy sukcesie, 0 przy przerwaniu/bledzie. */
int js_run(const char *source, int length);

/* Kolejkuje skrypt strony. Skrypty ida w kolejnosci dokumentu i sa
 * uruchamiane dopiero przez js_run_pending(), gdy caly HTML jest sparsowany. */
void js_queue_script(const char *source, int length);
void js_run_pending(void);

/* Rejestracja elementu HTML o identyfikatorze id, na pozycji page_index tekstu strony. */
void js_register_element(const char *tag, const char *id, int page_index);

/* Rejestracja atrybutu onclick="..." dla elementu (tworzy element jesli trzeba). */
void js_register_inline_handler(const char *tag, const char *id, int page_index,
                                const char *code, int length);
/* Rejestracja atrybutu onchange="..." dla elementu (tworzy element jesli trzeba). */
void js_register_inline_change(const char *tag, const char *id, int page_index,
                              const char *code, int length);

/* Szuka elementu po id. Zwraca indeks >= 0 albo -1. */
int js_find_element_by_id(const char *id, char *tag_out, int tag_cap, int *page_index_out);

/* Wywoluje handler klikniecia elementu (onclick albo atrybut onclick). */
void js_dispatch_click(const char *element_id);
void js_dispatch_change(const char *element_id);

/* Hooki zaimplementowane przez przegladarke. */
void js_host_alert(const char *msg);
void js_host_log(const char *msg);
int  js_host_get_field_value(const char *id, char *out, int cap);
int  js_host_set_field_value(const char *id, const char *value);
int  js_host_get_location(char *out, int cap);
void js_host_navigate(const char *url);
int  js_host_submit_form(const char *form_id);

#ifdef __cplusplus
}
#endif

#endif
