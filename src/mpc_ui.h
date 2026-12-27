#ifndef MPC_UI_H
#define MPC_UI_H

#include <stddef.h>
#include <stdint.h>

void mpc_ui_fill(uint32_t *fb, int w, int h, uint32_t color);
void mpc_ui_rect(uint32_t *fb, int w, int h, int x, int y, int rw, int rh, uint32_t color);
void mpc_ui_text(uint32_t *fb, int w, int h, int x, int y, const char *text,
                 int scale, uint32_t color);
int mpc_ui_text_width(const char *text, int scale);

/* Draw a UTF-8 string in 16-pixel-high cells: ASCII uses font8x8_basic
   (2x), other BMP code points use the embedded GNU Unifont 16x16 glyphs. */
void mpc_ui_text_utf8(uint32_t *fb, int w, int h, int x, int y,
                      const char *text, uint32_t color);

/* UTF-8-aware filename truncation: cap the number of 16-pixel cells and
   append "..." when the name does not fit. */
void mpc_ui_utf8_truncate(char *dst, size_t dstsize, const char *src, int max_cells);

#endif
