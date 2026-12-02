#ifndef BROWSER_H
#define BROWSER_H

void browser_open(void);
void browser_handle_keyboard_znak(char character);
void browser_scroll_wheel(int delta);
void browser_anim_tick(void);
void browser_anim_redraw_if_dirty(void);

#endif
