#ifndef NES_RENDER_H
#define NES_RENDER_H

#include <stdint.h>

struct nes_emu_frame;

/* Convert QuickNES's 8-bit palette-index frame into the upright XRGB8888
   canvas.  Fills the unused area black and uses integer scaling (3x on the
   MPC One Gen 2's 1280x800 display), centred. */
void nes_render_frame(uint32_t *fb, int fbw, int fbh, const struct nes_emu_frame *frame);

#endif
