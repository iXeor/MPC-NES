#ifndef MPC_VIDEO_H
#define MPC_VIDEO_H

#include <stdint.h>

/* Open the MPC One DRM/KMS output and allocate the upright XRGB8888
   framebuffer used by the NES frontend.  Returns 0 on success. */
int mpc_video_init(void);

uint32_t *mpc_video_framebuffer(void);
int mpc_video_width(void);
int mpc_video_height(void);

/* Rotate the upright framebuffer into the current back buffer, mark it dirty,
   then atomically page-flip it at vblank.  Blocks until the flip completes. */
void mpc_video_present(void);

void mpc_video_shutdown(void);

#endif
