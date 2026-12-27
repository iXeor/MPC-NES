/*
 * Very small framebuffer text helpers for the NES ROM browser.  The glyph
 * table is Daniel Hepper's public-domain font8x8_basic.h.
 */
#include <stdint.h>
#include <string.h>
#include <stdio.h>

#include "mpc_ui.h"
#include "font8x8_basic.h"

extern const uint16_t mpc_unifont_bmp[65536][16];

static int utf8_next(const unsigned char *s, unsigned *cp)
{
    unsigned c = s[0];
    if (c < 0x80) {
        *cp = c;
        return 1;
    }
    if ((c & 0xE0) == 0xC0 && s[1] && (s[1] & 0xC0) == 0x80) {
        unsigned v = ((c & 0x1F) << 6) | (s[1] & 0x3F);
        if (v >= 0x80) {
            *cp = v;
            return 2;
        }
    } else if ((c & 0xF0) == 0xE0 && s[1] && s[2] &&
               (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80) {
        unsigned v = ((c & 0x0F) << 12) | ((s[1] & 0x3F) << 6) | (s[2] & 0x3F);
        if (v >= 0x800 && !(v >= 0xD800 && v <= 0xDFFF)) {
            *cp = v;
            return 3;
        }
    } else if ((c & 0xF8) == 0xF0 && s[1] && s[2] && s[3] &&
               (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80 &&
               (s[3] & 0xC0) == 0x80) {
        unsigned v = ((c & 0x07) << 18) | ((s[1] & 0x3F) << 12) |
                     ((s[2] & 0x3F) << 6) | (s[3] & 0x3F);
        if (v >= 0x10000 && v <= 0x10FFFF) {
            *cp = v;
            return 4;
        }
    }
    *cp = 0xFFFD; /* replacement character */
    return 1;
}

static void draw_ascii_cell(uint32_t *fb, int w, int h, int x, int y, unsigned ch, uint32_t color)
{
    int row, col, sy, sx;
    if (ch < 32 || ch > 126)
        ch = '?';
    for (row = 0; row < 8; row++) {
        unsigned bits = (unsigned char)font8x8_basic[ch][row];
        for (col = 0; col < 8; col++) {
            if (!(bits & (1u << col)))
                continue;
            for (sy = 0; sy < 2; sy++)
                for (sx = 0; sx < 2; sx++) {
                    int px = x + col * 2 + sx, py = y + row * 2 + sy;
                    if (px >= 0 && px < w && py >= 0 && py < h)
                        fb[(size_t)py * w + (size_t)px] = color;
                }
        }
    }
}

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

void mpc_ui_text_utf8(uint32_t *fb, int w, int h, int x, int y,
                      const char *text, uint32_t color)
{
    const unsigned char *p = (const unsigned char *)text;
    int cx = x;
    if (!fb || !text)
        return;
    while (*p) {
        unsigned cp;
        int len = utf8_next(p, &cp);
        if (cp == '\n' || cp == '\r' || cp == 0)
            break;
        if (cp < 0x80) {
            draw_ascii_cell(fb, w, h, cx, y, cp, color);
        } else if (cp < 0x10000) {
            const uint16_t *glyph = mpc_unifont_bmp[cp];
            int row, col, any = 0;
            for (row = 0; row < 16; row++)
                if (glyph[row])
                    any = 1;
            if (!any) {
                draw_ascii_cell(fb, w, h, cx, y, '?', color);
            } else {
                for (row = 0; row < 16; row++) {
                    uint16_t bits = glyph[row];
                    for (col = 0; col < 16; col++) {
                        int px, py;
                        if (!(bits & (uint16_t)(0x8000u >> col)))
                            continue;
                        px = cx + col;
                        py = y + row;
                        if (px >= 0 && px < w && py >= 0 && py < h)
                            fb[(size_t)py * w + (size_t)px] = color;
                    }
                }
            }
        } else {
            draw_ascii_cell(fb, w, h, cx, y, '?', color);
        }
        cx += 16;
        p += len;
    }
}

void mpc_ui_utf8_truncate(char *dst, size_t dstsize, const char *src, int max_cells)
{
    const unsigned char *p = (const unsigned char *)src;
    const unsigned char *q = p;
    size_t out = 0;
    int total = 0, keep, cells = 0;
    if (!dst || dstsize == 0)
        return;
    if (!src) {
        dst[0] = 0;
        return;
    }
    while (*q) {
        unsigned cp;
        q += utf8_next(q, &cp);
        total++;
    }
    if (total <= max_cells) {
        snprintf(dst, dstsize, "%s", src);
        return;
    }
    keep = max_cells - 3;
    if (keep < 0)
        keep = 0;
    while (*p && cells < keep) {
        unsigned cp;
        int len = utf8_next(p, &cp);
        if (out + (size_t)len + 4 > dstsize)
            break;
        memcpy(dst + out, p, (size_t)len);
        out += (size_t)len;
        p += len;
        cells++;
    }
    if (out + 3 < dstsize) {
        memcpy(dst + out, "...", 3);
        out += 3;
    }
    dst[out] = 0;
}
