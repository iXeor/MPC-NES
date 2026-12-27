/*
 * MPC NES - a small NES frontend for the QuickNES core on MPC One Gen 2.
 *
 * It intentionally mirrors the DOOM Launcher port: DRM/KMS double-buffered
 * page flips, ACVA3 ALSA output, raw-MIDI pads/buttons and functional-zone
 * pad backlights.  The only UI is a compact ROM browser plus the game view.
 */
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "Nes_Emu.h"

#include "mpc_audio.h"
#include "mpc_controls.h"
#include "mpc_input.h"
#include "mpc_ui.h"
#include "mpc_video.h"
#include "nes_render.h"

#define VIDEO_BUFFER_WIDTH  (nes_emu_image_width + 16)
#define VIDEO_BUFFER_HEIGHT (nes_emu_image_height + 2)

static char rom_dir[1024];
static char save_dir[1024];
static char **rom_names;
static int rom_count;
static int rom_cap;
static char current_rom[256];
static char menu_message[256];

static unsigned char video_buffer[VIDEO_BUFFER_WIDTH * VIDEO_BUFFER_HEIGHT];
static unsigned char *rom_data;
static size_t rom_size;
static nes_emu_t emu;
static int emu_loaded;
static unsigned test_menu_after_frames;

static long long mono_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

static int has_nes_ext(const char *name)
{
    size_t n = strlen(name);
    if (n < 4)
        return 0;
    return name[n - 4] == '.' &&
           tolower((unsigned char)name[n - 3]) == 'n' &&
           tolower((unsigned char)name[n - 2]) == 'e' &&
           tolower((unsigned char)name[n - 1]) == 's';
}

static int compare_names(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

static int scan_roms(void)
{
    DIR *d;
    struct dirent *de;
    rom_count = 0;
    d = opendir(rom_dir);
    if (!d) {
        fprintf(stderr, "[mpc-nes] cannot open ROM directory %s: %s\n", rom_dir, strerror(errno));
        return 0;
    }
    while ((de = readdir(d)) != NULL) {
        struct stat st;
        char path[1400];
        if (de->d_name[0] == '.' || !has_nes_ext(de->d_name))
            continue;
        snprintf(path, sizeof path, "%s/%s", rom_dir, de->d_name);
        if (stat(path, &st) != 0 || !S_ISREG(st.st_mode))
            continue;
        if (rom_count == rom_cap) {
            int newcap = rom_cap ? rom_cap * 2 : 32;
            char **grown = realloc(rom_names, (size_t)newcap * sizeof *grown);
            if (!grown) {
                fprintf(stderr, "[mpc-nes] out of memory growing ROM list at %d entries\n", rom_count);
                break;
            }
            rom_names = grown;
            rom_cap = newcap;
        }
        rom_names[rom_count] = strdup(de->d_name);
        if (!rom_names[rom_count]) {
            fprintf(stderr, "[mpc-nes] out of memory for ROM name\n");
            break;
        }
        rom_count++;
    }
    closedir(d);
    qsort(rom_names, (size_t)rom_count, sizeof rom_names[0], compare_names);
    fprintf(stderr, "[mpc-nes] ROM directory %s: %d .nes file(s)\n", rom_dir, rom_count);
    return rom_count;
}

static void uppercase_extension_copy(char *dst, size_t n, const char *name)
{
    size_t len = strlen(name);
    if (len >= n)
        len = n - 1;
    memcpy(dst, name, len);
    dst[len] = 0;
}

static void sram_path(char *out, size_t n, const char *rom)
{
    size_t len;
    uppercase_extension_copy(out, n, rom);
    (void)len;
    len = strlen(out);
    if (len >= 4 && tolower((unsigned char)out[len - 1]) == 's' &&
        tolower((unsigned char)out[len - 2]) == 'e' &&
        tolower((unsigned char)out[len - 3]) == 'n' &&
        out[len - 4] == '.') {
        out[len - 3] = 's';
        out[len - 2] = 'a';
        out[len - 1] = 'v';
    } else {
        snprintf(out + len, n > len ? n - len : 0, ".sav");
    }
}

static void load_sram(void)
{
    char path[1400];
    unsigned char buf[nes_emu_high_mem_size];
    FILE *f;
    size_t n;
    if (!nes_emu_has_battery_ram(&emu))
        return;
    sram_path(path, sizeof path, current_rom);
    snprintf(path, sizeof path, "%s/%s", save_dir, path);
    f = fopen(path, "rb");
    if (!f)
        return;
    n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    if (n > 0) {
        nes_emu_load_battery_ram(&emu, buf, n);
        fprintf(stderr, "[mpc-nes] battery SRAM loaded from %s (%zu bytes)\n", path, n);
    }
}

static void save_sram(void)
{
    char base[256], path[1400];
    unsigned char buf[nes_emu_high_mem_size];
    FILE *f;
    if (!emu_loaded || !nes_emu_has_battery_ram(&emu))
        return;
    sram_path(base, sizeof base, current_rom);
    snprintf(path, sizeof path, "%s/%s", save_dir, base);
    nes_emu_save_battery_ram(&emu, buf);
    f = fopen(path, "wb");
    if (!f) {
        fprintf(stderr, "[mpc-nes] could not write SRAM %s: %s\n", path, strerror(errno));
        return;
    }
    if (fwrite(buf, 1, sizeof buf, f) != sizeof buf)
        fprintf(stderr, "[mpc-nes] short SRAM write %s\n", path);
    fclose(f);
    fprintf(stderr, "[mpc-nes] battery SRAM saved to %s\n", path);
}

static void unload_rom(void)
{
    if (!emu_loaded)
        return;
    save_sram();
    nes_emu_destroy(&emu);
    emu_loaded = 0;
    free(rom_data);
    rom_data = NULL;
    rom_size = 0;
}

static int load_rom_index(int index)
{
    char path[1400];
    struct stat st;
    FILE *f;
    nes_err_t err;
    int rate;
    if (index < 0 || index >= rom_count)
        return -1;
    snprintf(path, sizeof path, "%s/%s", rom_dir, rom_names[index]);
    if (stat(path, &st) != 0 || st.st_size <= 16 || st.st_size > 64 * 1024 * 1024) {
        snprintf(menu_message, sizeof menu_message, "Invalid ROM file: %s", rom_names[index]);
        fprintf(stderr, "[mpc-nes] invalid ROM %s\n", path);
        return -1;
    }
    f = fopen(path, "rb");
    if (!f) {
        snprintf(menu_message, sizeof menu_message, "Cannot open %s", rom_names[index]);
        return -1;
    }
    rom_size = (size_t)st.st_size;
    rom_data = malloc(rom_size);
    if (!rom_data) {
        fclose(f);
        snprintf(menu_message, sizeof menu_message, "Out of memory for ROM");
        return -1;
    }
    if (fread(rom_data, 1, rom_size, f) != rom_size) {
        fclose(f);
        free(rom_data);
        rom_data = NULL;
        snprintf(menu_message, sizeof menu_message, "Could not read ROM");
        return -1;
    }
    fclose(f);
    nes_emu_init(&emu);
    rate = mpc_audio_rate();
    if (!rate)
        rate = 44100;
    err = nes_emu_set_sample_rate(&emu, rate, NULL);
    if (err) {
        snprintf(menu_message, sizeof menu_message, "Audio rate error: %s", err);
        fprintf(stderr, "[mpc-nes] %s\n", menu_message);
        nes_emu_destroy(&emu);
        free(rom_data);
        rom_data = NULL;
        return -1;
    }
    nes_emu_set_palette_range(&emu, 0, 256);
    nes_emu_set_pixels(&emu, video_buffer, VIDEO_BUFFER_WIDTH);
    err = nes_emu_load_ines(&emu, rom_data, rom_size, 1);
    if (err) {
        snprintf(menu_message, sizeof menu_message, "Unsupported ROM: %.120s", err);
        fprintf(stderr, "[mpc-nes] %s: %s\n", rom_names[index], err);
        nes_emu_destroy(&emu);
        free(rom_data);
        rom_data = NULL;
        return -1;
    }
    snprintf(current_rom, sizeof current_rom, "%s", rom_names[index]);
    emu_loaded = 1;
    menu_message[0] = 0;
    fprintf(stderr, "[mpc-nes] loaded %s (%zu bytes), mapper=%d, rate=%d Hz, channels=%d\n",
            current_rom, rom_size, nes_emu_cart(&emu) ? nes_emu_cart(&emu)->mapper : -1,
            rate, emu.channel_count);
    load_sram();
    return 0;
}

static void draw_menu(int selected, int *scroll)
{
    uint32_t *fb = mpc_video_framebuffer();
    int w = mpc_video_width(), h = mpc_video_height();
    int i, visible = 8, start = *scroll;
    char line[256];
    if (!fb)
        return;
    for (i = 0; i < h; i++) {
        unsigned r = (unsigned)(8 + (i * 10) / h);
        unsigned g = (unsigned)(20 + (i * 22) / h);
        unsigned b = (unsigned)(42 + (i * 40) / h);
        mpc_ui_rect(fb, w, h, 0, i, w, 1, (r << 16) | (g << 8) | b);
    }
    mpc_ui_text(fb, w, h, w / 2 - mpc_ui_text_width("MPC NES", 6) / 2 + 4, 78, "MPC NES", 6, 0x000000);
    mpc_ui_text(fb, w, h, w / 2 - mpc_ui_text_width("MPC NES", 6) / 2, 74, "MPC NES", 6, 0xffffff);
    mpc_ui_text(fb, w, h, w / 2 - mpc_ui_text_width("QuickNES core - Akai MPC One", 2) / 2,
                146, "QuickNES core - Akai MPC One", 2, 0x6ed4ff);
    mpc_ui_rect(fb, w, h, 236, 196, 808, 398, 0x2a5d8a);
    mpc_ui_rect(fb, w, h, 240, 200, 800, 390, 0x08182c);
    if (selected < start)
        start = selected;
    if (selected >= start + visible)
        start = selected - visible + 1;
    if (start < 0)
        start = 0;
    *scroll = start;
    if (!rom_count) {
        mpc_ui_text(fb, w, h, 296, 322, "No .nes ROMs found", 3, 0xffd166);
        mpc_ui_text(fb, w, h, 296, 388, "Copy NES games into the roms/ folder", 2, 0xd0e6ff);
        mpc_ui_text(fb, w, h, 296, 424, "beside launch.sh, then launch NES again.", 2, 0xd0e6ff);
    } else {
        for (i = 0; i < visible && start + i < rom_count; i++) {
            int idx = start + i;
            int y = 224 + i * 42;
            char namebuf[256];
            if (idx == selected)
                mpc_ui_rect(fb, w, h, 252, y - 5, 776, 34, 0x1e4f78);
            mpc_ui_utf8_truncate(namebuf, sizeof namebuf, rom_names[idx], 45);
            mpc_ui_text_utf8(fb, w, h, 272, y, namebuf,
                             idx == selected ? 0xffffff : 0xc9e3ff);
        }
        snprintf(line, sizeof line, "%d / %d", selected + 1, rom_count);
        mpc_ui_text(fb, w, h, 1020 - mpc_ui_text_width(line, 2), 205, line, 2, 0x81b8e8);
    }
    if (menu_message[0])
        mpc_ui_text(fb, w, h, 240, 610, menu_message, 2, 0xff7777);
    mpc_ui_text(fb, w, h, 150, 656, "D-PAD UP/DOWN or DATA WHEEL: select    A / START / WHEEL PUSH: play", 2, 0xf0f7ff);
    mpc_ui_text(fb, w, h, 170, 700, "HOLD STOP or MENU for 1.2 seconds: quit to MPC", 2, 0xf0f7ff);
    mpc_ui_text(fb, w, h, 170, 748, "Place your own .nes files in the roms/ folder beside launch.sh.", 1, 0x7fa8c9);
}

static int run_game(unsigned max_frames)
{
    unsigned frames = 0;
    uint16_t prev_state = 0;
    int menu_requested = 0;
    short samples[4096 * 2];
    long long t_start = mono_us();
    long long t_emu = 0, t_audio = 0, t_render = 0, t_present = 0;
    long long next_tick_us = mono_us();
    int audio_rate = mpc_audio_rate();
    for (;;) {
        uint16_t state;
        int n;
        long long t;
        if (mpc_input_quit_requested())
            break;
        state = mpc_input_state();
        if ((state & MPC_NES_BTN_MENU) && !(prev_state & MPC_NES_BTN_MENU)) {
            menu_requested = 1;
            break;
        }
        if ((state & MPC_NES_BTN_RESET) && !(prev_state & MPC_NES_BTN_RESET)) {
            nes_emu_reset(&emu, 1, 0);
            fprintf(stderr, "[mpc-nes] reset button pressed\n");
        }
        prev_state = state;
        t = mono_us();
        nes_emu_emulate_frame(&emu, state & 0xFF, 0);
        t_emu += mono_us() - t;
        t = mono_us();
        n = (int)nes_emu_read_frames(&emu, samples, 4096);
        if (n > 0)
            mpc_audio_write((const int16_t *)samples, n);
        t_audio += mono_us() - t;
        t = mono_us();
        nes_render_frame(mpc_video_framebuffer(), mpc_video_width(), mpc_video_height(), &emu.frame);
        t_render += mono_us() - t;
        t = mono_us();
        mpc_video_present();
        t_present += mono_us() - t;
        if (audio_rate) {
            /* Pace emulation by the audio queue rather than by vblank.  The
               DSI panel refresh is about 57.5 Hz on Gen 2, which made a
               vsync-blocked 60 Hz NES under-run its 44.1 kHz audio.  With an
               asynchronous page flip the loop runs at the NES frame rate
               while the display simply shows the latest frame at its own
               refresh rate. */
            unsigned high = (unsigned)((audio_rate * 4 + 59) / 60);
            while (mpc_audio_buffered_frames() > high &&
                   !mpc_input_quit_requested())
                usleep(1000);
        } else {
            next_tick_us += 16639; /* 60.0988 Hz NTSC frame */
            {
                long long now = mono_us();
                if (now < next_tick_us)
                    usleep((unsigned)(next_tick_us - now));
                else
                    next_tick_us = now;
            }
        }
        frames++;
        if (test_menu_after_frames && frames >= test_menu_after_frames) {
            fprintf(stderr, "[mpc-nes] test: returning to ROM browser after %u frames\n",
                    test_menu_after_frames);
            menu_requested = 1;
            break;
        }
        if (max_frames && frames >= max_frames) {
            fprintf(stderr, "[mpc-nes] MPC_NES_MAX_FRAMES=%u reached; exiting cleanly\n", max_frames);
            break;
        }
    }
    {
        long long total = mono_us() - t_start;
        if (frames) {
            fprintf(stderr,
                    "[mpc-nes] perf avg us/frame: total=%lld emu=%lld audio=%lld render=%lld present=%lld (fps=%.2f)\n",
                    total / frames, t_emu / frames, t_audio / frames, t_render / frames, t_present / frames,
                    frames * 1000000.0 / total);
        }
    }
    fprintf(stderr, "[mpc-nes] emulation stopped after %u frames; core error_count=%d\n",
            frames, (int)nes_emu_error_count(&emu));
    return menu_requested;
}

int main(int argc, char **argv)
{
    unsigned long max_frames = 0;
    const char *env;
    int selected = 0, scroll = 0;
    int exit_code = 0;
    (void)argc; (void)argv;
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);
    env = getenv("MPC_NES_ROM_DIR");
    snprintf(rom_dir, sizeof rom_dir, "%s", env && *env ? env : "roms");
    env = getenv("MPC_NES_SAVE_DIR");
    snprintf(save_dir, sizeof save_dir, "%s", env && *env ? env : "saves");
    env = getenv("MPC_NES_MAX_FRAMES");
    if (env && *env)
        max_frames = strtoul(env, NULL, 10);
    env = getenv("MPC_NES_RETURN_AFTER_FRAMES");
    if (env && *env)
        test_menu_after_frames = (unsigned)strtoul(env, NULL, 10);
    fprintf(stderr, "[mpc-nes] startup: ROMs=%s saves=%s max_frames=%lu\n",
            rom_dir, save_dir, max_frames);
    scan_roms();
    if (mpc_video_init() < 0) {
        fprintf(stderr, "[mpc-nes] ERROR: no usable DRM/KMS display (stop acvs first)\n");
        return 1;
    }
    mpc_audio_init();
    if (mpc_input_init() < 0) {
        fprintf(stderr, "[mpc-nes] ERROR: MPC controller raw-MIDI unavailable\n");
        exit_code = 1;
        goto done;
    }
    {
        int autoload_pending = getenv("MPC_NES_AUTOLOAD") && rom_count > 0;
        for (;;) {
            uint16_t prev_state = 0;
            long long next_tick_us = mono_us();
            if (autoload_pending) {
                autoload_pending = 0;
                load_rom_index(0);
            }
            while (!emu_loaded) {
                uint16_t state, pressed;
                int wheel;
                draw_menu(selected, &scroll);
                mpc_video_present();
                state = mpc_input_state();
                wheel = mpc_input_take_wheel_delta();
                pressed = state & ~prev_state;
                prev_state = state;
                if (mpc_input_quit_requested())
                    goto done;
                if (pressed & MPC_NES_BTN_UP && selected > 0) {
                    selected--;
                } else if (pressed & MPC_NES_BTN_DOWN && selected + 1 < rom_count) {
                    selected++;
                } else if (pressed & (MPC_NES_BTN_A | MPC_NES_BTN_START)) {
                    if (rom_count > 0)
                        load_rom_index(selected);
                }
                if (wheel && rom_count > 0) {
                    selected += wheel;
                    if (selected < 0)
                        selected = 0;
                    if (selected >= rom_count)
                        selected = rom_count - 1;
                }
                if (!emu_loaded) {
                    next_tick_us += 16639;
                    {
                        long long now = mono_us();
                        if (now < next_tick_us)
                            usleep((unsigned)(next_tick_us - now));
                        else
                            next_tick_us = now;
                    }
                }
            }
            {
                int back_to_menu = run_game((unsigned)max_frames);
                if (back_to_menu && !mpc_input_quit_requested()) {
                    unload_rom();
                    mpc_audio_flush();
                    menu_message[0] = 0;
                    fprintf(stderr, "[mpc-nes] returned to ROM browser\n");
                    continue;
                }
                break;
            }
        }
    }
done:
    unload_rom();
    mpc_input_shutdown();
    mpc_audio_shutdown();
    mpc_video_shutdown();
    fprintf(stderr, "[mpc-nes] exiting with status %d\n", exit_code);
    return exit_code;
}
