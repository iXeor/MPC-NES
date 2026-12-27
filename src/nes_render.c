#include <stdint.h>
#include <string.h>

#include "Nes_Emu.h"
#include "nes_render.h"

void nes_render_frame(uint32_t *fb, int fbw, int fbh, const struct nes_emu_frame *frame)
{
    uint32_t pal[256];
    int i, x, y, scale, ox, oy;
    const unsigned char *src;

    if (!fb || !frame || !frame->pixels || fbw <= 0 || fbh <= 0)
        return;
    memset(fb, 0, (size_t)fbw * fbh * sizeof *fb);
    for (i = 0; i < 256; i++) {
        unsigned c = (unsigned)(uint16_t)frame->palette[i];
        const nes_emu_rgb_t *rgb;
        if (c >= nes_emu_color_table_size)
            c = 0;
        rgb = &nes_emu_colors[c];
        pal[i] = ((uint32_t)rgb->red << 16) | ((uint32_t)rgb->green << 8) | rgb->blue;
    }
    scale = fbw / nes_emu_image_width;
    if (fbh / nes_emu_image_height < scale)
        scale = fbh / nes_emu_image_height;
    if (scale < 1)
        scale = 1;
    ox = (fbw - nes_emu_image_width * scale) / 2;
    oy = (fbh - nes_emu_image_height * scale) / 2;
    if (ox < 0) ox = 0;
    if (oy < 0) oy = 0;
    for (y = 0; y < nes_emu_image_height; y++) {
        uint32_t *dst = fb + (size_t)(oy + y * scale) * fbw + ox;
        src = frame->pixels + (ptrdiff_t)y * frame->pitch;
        for (x = 0; x < nes_emu_image_width; x++) {
            uint32_t v = pal[src[x]];
            int k;
            for (k = 0; k < scale; k++)
                dst[x * scale + k] = v;
        }
        for (i = 1; i < scale; i++) {
            if (oy + y * scale + i < fbh)
                memcpy(fb + (size_t)(oy + y * scale + i) * fbw + ox,
                       dst, (size_t)nes_emu_image_width * scale * sizeof *dst);
        }
    }
}
