/*
 * MPC NES - DRM/KMS display backend for MPC One Gen 2.
 *
 * Reuses the DOOM port's findings: the DSI panel is 800x1280 portrait, so the
 * upright 1280x800 XRGB8888 canvas is rotated into a dumb buffer.  Two dumb
 * buffers plus KMS page flips avoid the vertical flickering of a single
 * visible framebuffer.  NES scaling/menu drawing is done by the frontend into
 * the upright canvas; this module only rotates and scans it out.
 */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include <drm/drm.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_mode.h>

#include "mpc_video.h"

#ifndef DRM_MODE_CONNECTED
#define DRM_MODE_CONNECTED 1
#endif

#define MPC_DRM_BUFFERS 2

struct mpc_drm_buffer {
    uint32_t fb_id;
    uint32_t handle;
    uint32_t pitch;
    uint32_t size;
    void *map;
};

static struct {
    int fd;
    int master;
    int crtc_set;
    unsigned crtc_id, connector_id;
    struct mpc_drm_buffer buf[MPC_DRM_BUFFERS];
    int nbuf;
    int front;
    int back;
    int pending;               /* buffer whose async flip is in flight */
    int pageflip;
    int flip_failed;
    unsigned width, height;     /* physical scanout */
    unsigned stride_px;
    unsigned up_w, up_h;        /* upright canvas */
    int rotation;               /* clockwise degrees: 0/90/180/270 */
    unsigned frames;
    unsigned long long last_report_ms;
} drm;

static uint32_t *upright;
static int graphics_ready;
static int dirtyfb_warned;
static int first_frame_logged;

static long long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static int xioctl(int fd, unsigned long request, void *arg)
{
    int rc;
    do {
        rc = ioctl(fd, request, arg);
    } while (rc < 0 && errno == EINTR);
    return rc;
}

static void destroy_drm_buffer(int fd, struct mpc_drm_buffer *b)
{
    if (b->map && b->map != MAP_FAILED)
        munmap(b->map, b->size);
    if (b->fb_id)
        xioctl(fd, DRM_IOCTL_MODE_RMFB, &b->fb_id);
    if (b->handle) {
        struct drm_mode_destroy_dumb destroy;
        memset(&destroy, 0, sizeof destroy);
        destroy.handle = b->handle;
        xioctl(fd, DRM_IOCTL_MODE_DESTROY_DUMB, &destroy);
    }
    memset(b, 0, sizeof *b);
}

static void display_close(void)
{
    int i;
    if (drm.fd < 0)
        return;
    if (drm.crtc_set) {
        struct drm_mode_crtc off;
        memset(&off, 0, sizeof off);
        off.crtc_id = drm.crtc_id;
        if (xioctl(drm.fd, DRM_IOCTL_MODE_SETCRTC, &off) < 0)
            fprintf(stderr, "[mpc-nes/video] turning scanout off: %s\n", strerror(errno));
        drm.crtc_set = 0;
    }
    for (i = 0; i < MPC_DRM_BUFFERS; i++)
        destroy_drm_buffer(drm.fd, &drm.buf[i]);
    if (drm.master)
        xioctl(drm.fd, DRM_IOCTL_DROP_MASTER, NULL);
    close(drm.fd);
    memset(&drm, 0, sizeof drm);
    drm.fd = -1;
}

static int create_drm_buffer(int fd, uint32_t width, uint32_t height,
                             struct mpc_drm_buffer *b)
{
    struct drm_mode_create_dumb create;
    struct drm_mode_fb_cmd2 addfb;
    struct drm_mode_map_dumb mapdumb;
    void *map;

    memset(b, 0, sizeof *b);
    memset(&create, 0, sizeof create);
    create.width = width;
    create.height = height;
    create.bpp = 32;
    if (xioctl(fd, DRM_IOCTL_MODE_CREATE_DUMB, &create) < 0) {
        fprintf(stderr, "[mpc-nes/video] CREATE_DUMB: %s\n", strerror(errno));
        return -1;
    }
    b->handle = create.handle;
    b->pitch = create.pitch;
    b->size = create.size;
    if (create.pitch < width * 4 || create.size < (uint64_t)create.pitch * height) {
        fprintf(stderr, "[mpc-nes/video] implausible dumb buffer geometry\n");
        destroy_drm_buffer(fd, b);
        return -1;
    }
    memset(&addfb, 0, sizeof addfb);
    addfb.width = width;
    addfb.height = height;
    addfb.pixel_format = DRM_FORMAT_XRGB8888;
    addfb.handles[0] = create.handle;
    addfb.pitches[0] = create.pitch;
    if (xioctl(fd, DRM_IOCTL_MODE_ADDFB2, &addfb) < 0) {
        struct drm_mode_fb_cmd legacy;
        memset(&legacy, 0, sizeof legacy);
        legacy.width = width;
        legacy.height = height;
        legacy.pitch = create.pitch;
        legacy.bpp = 32;
        legacy.depth = 24;
        legacy.handle = create.handle;
        if (xioctl(fd, DRM_IOCTL_MODE_ADDFB, &legacy) < 0) {
            fprintf(stderr, "[mpc-nes/video] ADDFB2/ADDFB: %s\n", strerror(errno));
            destroy_drm_buffer(fd, b);
            return -1;
        }
        b->fb_id = legacy.fb_id;
    } else {
        b->fb_id = addfb.fb_id;
    }
    memset(&mapdumb, 0, sizeof mapdumb);
    mapdumb.handle = create.handle;
    if (xioctl(fd, DRM_IOCTL_MODE_MAP_DUMB, &mapdumb) < 0) {
        fprintf(stderr, "[mpc-nes/video] MAP_DUMB: %s\n", strerror(errno));
        destroy_drm_buffer(fd, b);
        return -1;
    }
    map = mmap(NULL, create.size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, mapdumb.offset);
    if (map == MAP_FAILED) {
        fprintf(stderr, "[mpc-nes/video] mmap: %s\n", strerror(errno));
        destroy_drm_buffer(fd, b);
        return -1;
    }
    b->map = map;
    memset(b->map, 0, b->size);
    return 0;
}

static int choose_mode(const struct drm_mode_modeinfo *modes, unsigned count,
                       struct drm_mode_modeinfo *chosen)
{
    unsigned i;
    int have_preferred = 0;
    for (i = 0; i < count; i++) {
        if (!modes[i].hdisplay || !modes[i].vdisplay)
            continue;
        if (modes[i].type & DRM_MODE_TYPE_PREFERRED) {
            *chosen = modes[i];
            have_preferred = 1;
            break;
        }
    }
    if (have_preferred)
        return 0;
    for (i = 0; i < count; i++) {
        unsigned w = modes[i].hdisplay, h = modes[i].vdisplay;
        if ((w == 1280 && h == 800) || (w == 800 && h == 1280)) {
            *chosen = modes[i];
            return 0;
        }
    }
    for (i = 0; i < count; i++)
        if (modes[i].hdisplay && modes[i].vdisplay) {
            *chosen = modes[i];
            return 0;
        }
    return -1;
}

static int display_open_card(const char *path)
{
    struct drm_mode_card_res res;
    uint32_t crtcs[64], connectors[64];
    unsigned ncrtcs = 0, nconn = 0, ci;
    int have_panel = 0;
    unsigned chosen_crtc = 0, chosen_connector = 0;
    struct drm_mode_modeinfo chosen_mode;

    drm.fd = open(path, O_RDWR | O_CLOEXEC);
    if (drm.fd < 0)
        return -1;
    if (xioctl(drm.fd, DRM_IOCTL_SET_MASTER, NULL) < 0) {
        close(drm.fd);
        drm.fd = -1;
        return -1;
    }
    drm.master = 1;
    memset(&res, 0, sizeof res);
    if (xioctl(drm.fd, DRM_IOCTL_MODE_GETRESOURCES, &res) < 0)
        goto fail;
    if (!res.count_crtcs || !res.count_connectors ||
        res.count_crtcs > 64 || res.count_connectors > 64)
        goto fail;
    ncrtcs = res.count_crtcs;
    nconn = res.count_connectors;
    memset(crtcs, 0, sizeof crtcs);
    memset(connectors, 0, sizeof connectors);
    memset(&res, 0, sizeof res);
    res.count_crtcs = ncrtcs;
    res.crtc_id_ptr = (uintptr_t)crtcs;
    res.count_connectors = nconn;
    res.connector_id_ptr = (uintptr_t)connectors;
    if (xioctl(drm.fd, DRM_IOCTL_MODE_GETRESOURCES, &res) < 0)
        goto fail;
    if (res.count_crtcs < ncrtcs) ncrtcs = res.count_crtcs;
    if (res.count_connectors < nconn) nconn = res.count_connectors;
    for (ci = 0; ci < nconn; ci++) {
        struct drm_mode_get_connector conn;
        struct drm_mode_modeinfo modes[64];
        uint32_t encoders[64];
        unsigned nm, ne, e, crtc = 0;
        struct drm_mode_get_encoder enc;
        memset(&conn, 0, sizeof conn);
        conn.connector_id = connectors[ci];
        if (xioctl(drm.fd, DRM_IOCTL_MODE_GETCONNECTOR, &conn) < 0)
            continue;
        if (conn.connection != DRM_MODE_CONNECTED ||
            !conn.count_modes || !conn.count_encoders ||
            conn.count_modes > 64 || conn.count_encoders > 64)
            continue;
        nm = conn.count_modes;
        ne = conn.count_encoders;
        memset(modes, 0, sizeof modes);
        memset(encoders, 0, sizeof encoders);
        memset(&conn, 0, sizeof conn);
        conn.connector_id = connectors[ci];
        conn.modes_ptr = (uintptr_t)modes;
        conn.count_modes = nm;
        conn.encoders_ptr = (uintptr_t)encoders;
        conn.count_encoders = ne;
        if (xioctl(drm.fd, DRM_IOCTL_MODE_GETCONNECTOR, &conn) < 0)
            continue;
        if (conn.connection != DRM_MODE_CONNECTED ||
            choose_mode(modes, nm, &chosen_mode) < 0)
            continue;
        memset(&enc, 0, sizeof enc);
        enc.encoder_id = conn.encoder_id;
        if (conn.encoder_id && xioctl(drm.fd, DRM_IOCTL_MODE_GETENCODER, &enc) == 0 &&
            enc.crtc_id)
            crtc = enc.crtc_id;
        for (e = 0; !crtc && e < ne; e++) {
            unsigned c;
            memset(&enc, 0, sizeof enc);
            enc.encoder_id = encoders[e];
            if (xioctl(drm.fd, DRM_IOCTL_MODE_GETENCODER, &enc) < 0)
                continue;
            if (enc.crtc_id) {
                crtc = enc.crtc_id;
                break;
            }
            for (c = 0; c < ncrtcs; c++)
                if (enc.possible_crtcs & (1u << c)) {
                    crtc = crtcs[c];
                    break;
                }
        }
        if (!crtc)
            continue;
        chosen_crtc = crtc;
        chosen_connector = conn.connector_id;
        have_panel = 1;
        break;
    }
    if (!have_panel) {
        fprintf(stderr, "[mpc-nes/video] %s: no connected display with a mode\n", path);
        goto fail;
    }
    {
        struct drm_mode_crtc setcrtc;
        int rot = -1;
        const char *rot_env = getenv("MPC_NES_ROTATE");
        if (rot_env && *rot_env && strcmp(rot_env, "auto") != 0)
            rot = atoi(rot_env);
        if (rot < 0)
            rot = chosen_mode.vdisplay > chosen_mode.hdisplay ? 90 : 0;
        rot %= 360;
        if (rot < 0)
            rot += 360;
        if (rot != 0 && rot != 90 && rot != 180 && rot != 270) {
            fprintf(stderr, "[mpc-nes/video] unsupported rotation %d\n", rot);
            goto fail;
        }
        drm.rotation = rot;
        drm.width = chosen_mode.hdisplay;
        drm.height = chosen_mode.vdisplay;
        drm.up_w = (rot == 90 || rot == 270) ? drm.height : drm.width;
        drm.up_h = (rot == 90 || rot == 270) ? drm.width : drm.height;
        if (drm.up_w != 1280 || drm.up_h != 800) {
            fprintf(stderr, "[mpc-nes/video] expected 1280x800 upright mode, got %ux%u; continuing with centred scaling\n",
                    drm.up_w, drm.up_h);
        }
        if (create_drm_buffer(drm.fd, chosen_mode.hdisplay, chosen_mode.vdisplay, &drm.buf[0]) < 0)
            goto fail;
        drm.stride_px = drm.buf[0].pitch / 4;
        drm.nbuf = 1;
        drm.front = 0;
        drm.back = 0;
        drm.pageflip = 0;
        drm.flip_failed = 0;
        if (create_drm_buffer(drm.fd, chosen_mode.hdisplay, chosen_mode.vdisplay, &drm.buf[1]) == 0) {
            drm.nbuf = 2;
            drm.pageflip = 1;
            drm.back = 1;
        } else {
            fprintf(stderr, "[mpc-nes/video] second scanout buffer unavailable; using single-buffer fallback\n");
        }
        upright = calloc((size_t)drm.up_w * drm.up_h, sizeof *upright);
        if (!upright) {
            fprintf(stderr, "[mpc-nes/video] out of memory for upright framebuffer\n");
            goto fail;
        }
        memset(&setcrtc, 0, sizeof setcrtc);
        setcrtc.crtc_id = chosen_crtc;
        setcrtc.fb_id = drm.buf[0].fb_id;
        setcrtc.set_connectors_ptr = (uintptr_t)&chosen_connector;
        setcrtc.count_connectors = 1;
        setcrtc.mode = chosen_mode;
        setcrtc.mode_valid = 1;
        if (xioctl(drm.fd, DRM_IOCTL_MODE_SETCRTC, &setcrtc) < 0) {
            fprintf(stderr, "[mpc-nes/video] SETCRTC: %s\n", strerror(errno));
            goto fail;
        }
        drm.crtc_set = 1;
        drm.crtc_id = chosen_crtc;
        drm.connector_id = chosen_connector;
        fprintf(stderr,
                "[mpc-nes/video] %s: %ux%u @ %.1f Hz scanout, stride %u, %s, rotation %d -> %ux%u upright\n",
                path, chosen_mode.hdisplay, chosen_mode.vdisplay,
                (double)chosen_mode.clock * 1000.0 /
                    ((double)chosen_mode.htotal * chosen_mode.vtotal),
                drm.buf[0].pitch,
                drm.nbuf == 2 ? "double-buffered page flip" : "single buffer",
                drm.rotation, drm.up_w, drm.up_h);
        return 0;
    }
fail:
    display_close();
    return -1;
}

static int display_open(void)
{
    int i;
    const char *forced = getenv("MPC_NES_DRM");
    if (forced && *forced)
        return display_open_card(forced);
    for (i = 0; i < 8; i++) {
        char path[32];
        snprintf(path, sizeof path, "/dev/dri/card%d", i);
        if (access(path, F_OK) != 0)
            continue;
        if (display_open_card(path) == 0)
            return 0;
    }
    return -1;
}

static void dirty_fb(struct mpc_drm_buffer *b)
{
    struct drm_clip_rect clip;
    struct drm_mode_fb_dirty_cmd dirty;
    clip.x1 = 0; clip.y1 = 0;
    clip.x2 = (unsigned short)drm.width;
    clip.y2 = (unsigned short)drm.height;
    memset(&dirty, 0, sizeof dirty);
    dirty.fb_id = b->fb_id;
    dirty.num_clips = 1;
    dirty.clips_ptr = (uintptr_t)&clip;
    if (xioctl(drm.fd, DRM_IOCTL_MODE_DIRTYFB, &dirty) < 0 && !dirtyfb_warned) {
        dirtyfb_warned = 1;
        fprintf(stderr, "[mpc-nes/video] DIRTYFB not supported (%s); continuing\n", strerror(errno));
    }
}

static int handle_flip_events(int timeout_ms)
{
    struct pollfd pfd;
    unsigned char events[1024];
    ssize_t n, off;
    int ready, got = 0;
    pfd.fd = drm.fd;
    pfd.events = POLLIN;
    pfd.revents = 0;
    ready = poll(&pfd, 1, timeout_ms);
    if (ready < 0 && errno != EINTR)
        return -1;
    if (ready <= 0)
        return 0;
    if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL))
        return -1;
    if (!(pfd.revents & POLLIN))
        return 0;
    n = read(drm.fd, events, sizeof events);
    if (n < 0 && errno == EINTR)
        return 0;
    if (n <= 0)
        return 0;
    for (off = 0; off + (ssize_t)sizeof(struct drm_event) <= n; ) {
        struct drm_event *ev = (struct drm_event *)(events + off);
        if (ev->length < sizeof(*ev) || off + (ssize_t)ev->length > n)
            break;
        if (ev->type == DRM_EVENT_FLIP_COMPLETE && drm.pending >= 0) {
            int oldfront = drm.front;
            drm.front = drm.pending;
            drm.pending = -1;
            drm.back = oldfront;
            got++;
        }
        off += ev->length;
    }
    return got;
}

static int submit_flip(int next)
{
    struct drm_mode_crtc_page_flip flip;
    memset(&flip, 0, sizeof flip);
    flip.crtc_id = drm.crtc_id;
    flip.fb_id = drm.buf[next].fb_id;
    flip.flags = DRM_MODE_PAGE_FLIP_EVENT;
    flip.user_data = 0x4d50434e4553ULL;
    if (xioctl(drm.fd, DRM_IOCTL_MODE_PAGE_FLIP, &flip) < 0)
        return -1;
    return 0;
}

uint32_t *mpc_video_framebuffer(void)
{
    return upright;
}

int mpc_video_width(void)
{
    return (int)drm.up_w;
}

int mpc_video_height(void)
{
    return (int)drm.up_h;
}

static void rotate_upright_to_physical(uint32_t *dst, const uint32_t *src)
{
    unsigned ux, uy;
    const unsigned uw = drm.up_w, uh = drm.up_h, stride = drm.stride_px;
    if (drm.rotation == 0) {
        for (uy = 0; uy < uh; uy++)
            memcpy(dst + (size_t)uy * stride, src + (size_t)uy * uw, uw * sizeof(uint32_t));
    } else if (drm.rotation == 180) {
        for (uy = 0; uy < uh; uy++) {
            const uint32_t *srow = src + (size_t)uy * uw;
            uint32_t *drow = dst + (size_t)(uh - 1 - uy) * stride;
            for (ux = 0; ux < uw; ux++)
                drow[uw - 1 - ux] = srow[ux];
        }
    } else if (drm.rotation == 90) {
        /* upright (ux,uy) -> physical (uy, physical_height-1-ux) */
        for (uy = 0; uy < uh; uy++) {
            const uint32_t *srow = src + (size_t)uy * uw;
            for (ux = 0; ux < uw; ux++)
                dst[(size_t)(uw - 1 - ux) * stride + uy] = srow[ux];
        }
    } else { /* 270: upright (ux,uy) -> physical (physical_width-1-uy, ux) */
        for (uy = 0; uy < uh; uy++) {
            const uint32_t *srow = src + (size_t)uy * uw;
            for (ux = 0; ux < uw; ux++)
                dst[(size_t)ux * stride + (uh - 1 - uy)] = srow[ux];
        }
    }
}

void mpc_video_present(void)
{
    struct mpc_drm_buffer *target;
    if (!graphics_ready || drm.nbuf < 1 || !upright)
        return;
    if (drm.pageflip) {
        handle_flip_events(0);
        if (drm.pending >= 0)
            return; /* previous flip not complete yet; drop this display frame */
        target = &drm.buf[drm.back];
        rotate_upright_to_physical((uint32_t *)target->map, upright);
        dirty_fb(target);
        if (submit_flip(drm.back) == 0) {
            drm.pending = drm.back;
        } else {
            int e = errno;
            if (!drm.flip_failed) {
                drm.flip_failed = 1;
                fprintf(stderr, "[mpc-nes/video] KMS page flip failed (%s); falling back to single buffer\n",
                        strerror(e));
            }
            memcpy(drm.buf[drm.front].map, target->map, drm.buf[drm.front].size);
            dirty_fb(&drm.buf[drm.front]);
            drm.pageflip = 0;
            drm.back = drm.front;
            drm.pending = -1;
        }
    } else {
        target = &drm.buf[drm.front];
        rotate_upright_to_physical((uint32_t *)target->map, upright);
        dirty_fb(target);
    }
    drm.frames++;
    if (!first_frame_logged) {
        first_frame_logged = 1;
        fprintf(stderr, "[mpc-nes/video] first frame scanned out\n");
    }
    if ((drm.frames & 1023u) == 0) {
        long long now = now_ms();
        if (now - drm.last_report_ms >= 10000) {
            fprintf(stderr, "[mpc-nes/video] frames=%u\n", drm.frames);
            drm.last_report_ms = now;
        }
    }
}

int mpc_video_init(void)
{
    memset(&drm, 0, sizeof drm);
    drm.fd = -1;
    drm.pending = -1;
    dirtyfb_warned = 0;
    first_frame_logged = 0;
    if (display_open() < 0)
        return -1;
    graphics_ready = 1;
    fprintf(stderr, "[mpc-nes/video] graphics ready (%ux%u upright)\n", drm.up_w, drm.up_h);
    return 0;
}

void mpc_video_shutdown(void)
{
    int waited = 0;
    while (graphics_ready && drm.pending >= 0 && waited < 200) {
        if (handle_flip_events(10) < 0)
            break;
        waited += 10;
    }
    display_close();
    free(upright);
    upright = NULL;
    graphics_ready = 0;
    first_frame_logged = 0;
}
