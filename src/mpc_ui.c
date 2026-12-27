/*
 * Very small framebuffer text helpers for the NES ROM browser.  The glyph
 * table is Daniel Hepper's public-domain font8x8_basic.h.
 */
#include <stdint.h>
#include <string.h>

#include "mpc_ui.h"
#include "font8x8_basic.h"

void mpc_ui_fill(uint32_t *fb, int w, int h, uint32_t color)
{
    size_t n;
    if (!fb || w <= 0 || h <= 0)
        return;
    n = (size_t)w * h;
    if (color == 0) {
        memset(fb, 0, n * sizeof *fb);
        return;
    }
    while (n--)
        *fb++ = color;
}

void mpc_ui_rect(uint32_t *fb, int w, int h, int x, int y, int rw, int rh, uint32_t color)
{
    int yy, xx;
    if (!fb || rw <= 0 || rh <= 0)
        return;
    if (x < 0) { rw += x; x = 0; }
    if (y < 0) { rh += y; y = 0; }
    if (x + rw > w) rw = w - x;
    if (y + rh > h) rh = h - y;
    if (rw <= 0 || rh <= 0)
        return;
    for (yy = y; yy < y + rh; yy++) {
        uint32_t *row = fb + (size_t)yy * w + x;
        for (xx = 0; xx < rw; xx++)
            row[xx] = color;
    }
}

void mpc_ui_text(uint32_t *fb, int w, int h, int x, int y, const char *text,
                 int scale, uint32_t color)
{
    const unsigned char *p = (const unsigned char *)text;
    int cx = x;
    if (!fb || !text || scale < 1)
        return;
    for (; *p; p++, cx += 8 * scale) {
        unsigned ch = *p;
        int row, col, sy, sx;
        if (ch < 32 || ch > 126)
            ch = '?';
        for (row = 0; row < 8; row++) {
            unsigned bits = (unsigned char)font8x8_basic[ch][row];
            for (col = 0; col < 8; col++) {
                if (!(bits & (1u << col)))
                    continue;
                for (sy = 0; sy < scale; sy++)
                    for (sx = 0; sx < scale; sx++)
                        if (cx + col * scale + sx >= 0 && cx + col * scale + sx < w &&
                            y + row * scale + sy >= 0 && y + row * scale + sy < h)
                            fb[(size_t)(y + row * scale + sy) * w +
                               (size_t)(cx + col * scale + sx)] = color;
            }
        }
    }
}

int mpc_ui_text_width(const char *text, int scale)
{
    return text ? (int)strlen(text) * 8 * scale : 0;
}
