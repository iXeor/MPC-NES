#ifndef MPC_UI_H
#define MPC_UI_H

#include <stdint.h>

void mpc_ui_fill(uint32_t *fb, int w, int h, uint32_t color);
void mpc_ui_rect(uint32_t *fb, int w, int h, int x, int y, int rw, int rh, uint32_t color);
void mpc_ui_text(uint32_t *fb, int w, int h, int x, int y, const char *text,
                 int scale, uint32_t color);
int mpc_ui_text_width(const char *text, int scale);

#endif
