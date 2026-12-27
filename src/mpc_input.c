/*
 * MPC NES - MPC One Gen 2 control-surface input.
 *
 * This carries over the DOOM port's raw-MIDI lessons: Public/Private mirror
 * events, G2 pads emit repeated pressure Note On frames, and releases may be
 * seen on either port.  We debounce per physical pad/button (rising/falling
 * edges) and then add/remove that source's NES button bit from a reference
 * count.  Functional LED zones use the Akai Public-port SysEx colour command.
 */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#include <sound/asound.h>

#include "mpc_controls.h"
#include "mpc_input.h"
#include "mpc_midi.h"

#if defined(__aarch64__)
#define MPC_LED_MODEL_DEFAULT 0x00   /* MPC One Gen 2 (ACVA3) identity reply */
#else
#define MPC_LED_MODEL_DEFAULT 0x46   /* MPC One Gen 1 product ID */
#endif

static int midi_fd[2] = {-1, -1};
static mpc_midi_parser_t midi_parser[2];
static uint16_t pad_action[16];
static unsigned char pad_is_down[16];
static unsigned char button_is_down[128];
static unsigned char hold_refs[10];
static int input_ready;
static int input_available;
static int input_debug;

static int hold_note = -1;
static long long hold_started_ms;
static int quit_requested;
static int wheel_delta;

static unsigned char led_model = MPC_LED_MODEL_DEFAULT;
static int leds_enabled = 1;
static long long next_led_refresh_ms;

enum {
    LED_ZONE_OTHER = 0,
    LED_ZONE_MOVE,
    LED_ZONE_ACTION,
    LED_ZONE_MENU,
    LED_ZONE_RESET
};
static const unsigned char led_zone_rgb[][3] = {
    [LED_ZONE_OTHER]  = { 24,  24,  24},
    [LED_ZONE_MOVE]   = {  0, 127,   0},
    [LED_ZONE_ACTION] = {127,   0,   0},
    [LED_ZONE_MENU]   = {100,   0, 127},
    [LED_ZONE_RESET]  = {127,  80,   0},
};

static long long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static int contains_nocase(const unsigned char *hay, const char *needle)
{
    size_t n = strlen(needle), i;
    char low[32];
    if (n >= sizeof low)
        return 0;
    for (i = 0; i < n; i++)
        low[i] = (needle[i] >= 'A' && needle[i] <= 'Z') ? needle[i] - 'A' + 'a' : needle[i];
    for (i = 0; hay[i]; i++) {
        size_t j = 0;
        while (j < n) {
            unsigned char c = hay[i + j];
            if (c >= 'A' && c <= 'Z') c = (unsigned char)(c - 'A' + 'a');
            if (c != (unsigned char)low[j]) break;
            j++;
        }
        if (j == n) return 1;
    }
    return 0;
}

static int rawmidi_params(int fd, int output)
{
    struct snd_rawmidi_params p;
    memset(&p, 0, sizeof p);
    p.stream = output ? SNDRV_RAWMIDI_STREAM_OUTPUT : SNDRV_RAWMIDI_STREAM_INPUT;
    p.buffer_size = 4096;
    p.avail_min = 1;
    p.no_active_sensing = 1;
    p.mode = SNDRV_RAWMIDI_MODE_FRAMING_NONE | SNDRV_RAWMIDI_MODE_CLOCK_NONE;
    return ioctl(fd, SNDRV_RAWMIDI_IOCTL_PARAMS, &p);
}

static int write_all(int fd, const unsigned char *data, size_t len)
{
    while (len) {
        ssize_t n = write(fd, data, len);
        if (n > 0) {
            data += n;
            len -= (size_t)n;
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            struct pollfd pfd;
            pfd.fd = fd; pfd.events = POLLOUT; pfd.revents = 0;
            if (poll(&pfd, 1, 1000) <= 0)
                return -1;
        } else {
            return -1;
        }
    }
    return 0;
}

static int led_zone_for_action(uint16_t action)
{
    if (!action)
        return LED_ZONE_OTHER;
    if (action & (MPC_NES_BTN_UP | MPC_NES_BTN_DOWN | MPC_NES_BTN_LEFT | MPC_NES_BTN_RIGHT))
        return LED_ZONE_MOVE;
    if (action & (MPC_NES_BTN_A | MPC_NES_BTN_B))
        return LED_ZONE_ACTION;
    if (action & (MPC_NES_BTN_SELECT | MPC_NES_BTN_START | MPC_NES_BTN_MENU))
        return LED_ZONE_MENU;
    if (action & MPC_NES_BTN_RESET)
        return LED_ZONE_RESET;
    return LED_ZONE_OTHER;
}

static int send_pad_led(int pad, unsigned char r, unsigned char g, unsigned char b)
{
    unsigned char msg[12];
    if (!leds_enabled || midi_fd[0] < 0)
        return 0;
    msg[0] = 0xF0; msg[1] = 0x47; msg[2] = 0x7F; msg[3] = led_model;
    msg[4] = 0x65; msg[5] = 0x00; msg[6] = 0x04; msg[7] = (unsigned char)pad;
    msg[8] = r; msg[9] = g; msg[10] = b; msg[11] = 0xF7;
    return write_all(midi_fd[0], msg, sizeof msg);
}

static void send_pad_base_led(int pad)
{
    const unsigned char *c = led_zone_rgb[led_zone_for_action(pad_action[pad])];
    send_pad_led(pad, c[0], c[1], c[2]);
}

static void send_pad_active_led(int pad)
{
    send_pad_led(pad, 127, 127, 127);
}

static void send_all_base_leds(int skip_down)
{
    int i;
    for (i = 0; i < 16; i++)
        if (!skip_down || !pad_is_down[i])
            send_pad_base_led(i);
}

static int controller_handshake(int fd)
{
    static const unsigned char challenge[] = {
        0xF0,0x47,0x00,0x46,0x52,0x00,0x04,0x0C,0x15,0x54,0x31,0xF7
    };
    static const unsigned char enable[] = {
        0xF0,0x47,0x7F,0x46,0x62,0x00,0x01,0x65,0xF7,
        0xF0,0x47,0x7F,0x46,0x64,0x00,0x03,0x00,0x01,0x01,0xF7,
        0xF0,0x47,0x7F,0x46,0x64,0x00,0x03,0x01,0x01,0x01,0xF7,
        0xF0,0x47,0x7F,0x46,0x64,0x00,0x03,0x02,0x01,0x01,0xF7,
        0xF0,0x47,0x7F,0x46,0x64,0x00,0x03,0x03,0x01,0x01,0xF7,
        0xF0,0x47,0x7F,0x46,0x63,0x00,0x03,0x00,0x00,0x00,0xF7,
        0xF0,0x47,0x7F,0x46,0x63,0x00,0x03,0x01,0x00,0x00,0xF7,
        0xF0,0x47,0x7F,0x46,0x41,0x00,0x00,0xF7
    };
    if (write_all(fd, challenge, sizeof challenge) < 0) {
        fprintf(stderr, "[mpc-nes/input] controller challenge write: %s\n", strerror(errno));
        return -1;
    }
    usleep(1000000);
    if (write_all(fd, enable, sizeof enable) < 0) {
        fprintf(stderr, "[mpc-nes/input] controller enable write: %s\n", strerror(errno));
        return -1;
    }
    usleep(120000);
    return 0;
}

static int rawmidi_name_ok(const unsigned char *id, const unsigned char *name)
{
    return contains_nocase(id, "MPC") || contains_nocase(id, "AKAI") ||
           contains_nocase(id, "ACVA") || contains_nocase(name, "MPC") ||
           contains_nocase(name, "AKAI") || contains_nocase(name, "ACVA");
}

static int open_controller_pair(int *first, int *second)
{
    static const char *const default_nodes[] = {
        "/dev/snd/midiC0D0", "/dev/snd/midiC0D1",
        "/dev/snd/midiC1D0", "/dev/snd/midiC2D0", "/dev/snd/midiC3D0"
    };
    const char *forced = getenv("MPC_NES_MIDI_DEV");
    char fallback[64] = "";
    unsigned i;
    unsigned count = forced && *forced ? 1 : (unsigned)(sizeof default_nodes / sizeof default_nodes[0]);
    for (i = 0; i < count; i++) {
        const char *path = forced && *forced ? forced : default_nodes[i];
        struct snd_rawmidi_info info;
        int a, b;
        if (access(path, F_OK) != 0)
            continue;
        a = open(path, O_RDWR | O_CLOEXEC);
        if (a < 0)
            continue;
        memset(&info, 0, sizeof info);
        info.device = 0;
        info.subdevice = 0;
        info.stream = SNDRV_RAWMIDI_STREAM_INPUT;
        if (ioctl(a, SNDRV_RAWMIDI_IOCTL_INFO, &info) < 0) {
            close(a);
            continue;
        }
        fprintf(stderr, "[mpc-nes/input] %s: id='%s' name='%s' sub='%s' subdevices=%u/%u\n",
                path, info.id, info.name, info.subname, info.subdevices_avail, info.subdevices_count);
        if (!rawmidi_name_ok(info.id, info.name) && !(forced && *forced)) {
            if (!fallback[0])
                snprintf(fallback, sizeof fallback, "%s", path);
            close(a);
            continue;
        }
        b = open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
        if (b < 0)
            fprintf(stderr, "[mpc-nes/input] second rawmidi subdevice unavailable: %s\n", strerror(errno));
        *first = a;
        *second = b;
        return 0;
    }
    return -1;
}

static void refs_add(uint16_t bits)
{
    int b;
    for (b = 0; b < 10; b++)
        if ((bits & (1u << b)) && hold_refs[b] < 255)
            hold_refs[b]++;
}

static void refs_remove(uint16_t bits)
{
    int b;
    for (b = 0; b < 10; b++)
        if ((bits & (1u << b)) && hold_refs[b])
            hold_refs[b]--;
}

static uint16_t held_mask(void)
{
    uint16_t mask = 0;
    int b;
    for (b = 0; b < 10; b++)
        if (hold_refs[b])
            mask |= (uint16_t)(1u << b);
    return mask;
}

static void handle_pad(int source, int pad, int down, int velocity)
{
    uint16_t action;
    if (pad < 0)
        return;
    action = pad_action[pad];
    if (down) {
        if (pad_is_down[pad])
            return;
        pad_is_down[pad] = 1;
        refs_add(action);
        send_pad_active_led(pad);
        if (action)
            fprintf(stderr, "[mpc-nes/input] pad%d down vel=%d -> 0x%03x src=%d\n",
                    pad + 1, velocity, action, source);
    } else {
        if (!pad_is_down[pad])
            return;
        pad_is_down[pad] = 0;
        refs_remove(action);
        send_pad_base_led(pad);
        if (input_debug)
            fprintf(stderr, "[mpc-nes/input] pad%d up -> 0x%03x src=%d\n",
                    pad + 1, action, source);
    }
}

static uint16_t panel_button_action(int note)
{
    switch (note) {
    case 32:  return MPC_NES_BTN_START;  /* ENCODER PUSH / data wheel */
    case 81:  return MPC_NES_BTN_SELECT; /* STOP */
    case 123: return MPC_NES_BTN_START;  /* MENU */
    case 80:  return MPC_NES_BTN_START;  /* PLAY */
    case 52:  return MPC_NES_BTN_START;  /* MAIN */
    case 111: return MPC_NES_BTN_START;  /* jog click */
    default:  return 0;
    }
}

static void handle_cc(int channel, int cc, int value)
{
    /* MPC One Gen 2 sends the DATA JOG WHEEL as CC 0x64 (100) on MIDI
       channel 1, even though older MPC documentation lists CC 0x60 (96).
       Accept both; the value is a signed 7-bit relative delta. */
    if (channel != 0 || (cc != 0x64 && cc != 0x60))
        return;
    wheel_delta += mpc_nes_wheel_delta((unsigned)value);
    if (input_debug)
        fprintf(stderr, "[mpc-nes/input] data wheel cc=%d value=%d delta=%d\n",
                cc, value, mpc_nes_wheel_delta((unsigned)value));
}

static void handle_button(int note, int down)
{
    uint16_t action;
    if (note < 0 || note > 127)
        return;
    action = panel_button_action(note);
    if (down) {
        if (button_is_down[note])
            return;
        button_is_down[note] = 1;
        if ((note == 81 || note == 123) && hold_note < 0) {
            hold_note = note;
            hold_started_ms = now_ms();
        }
        if (action) {
            refs_add(action);
            fprintf(stderr, "[mpc-nes/input] button note=%d -> 0x%03x\n", note, action);
        }
    } else {
        if (!button_is_down[note])
            return;
        button_is_down[note] = 0;
        if (hold_note == note)
            hold_note = -1;
        if (action) {
            refs_remove(action);
            if (input_debug)
                fprintf(stderr, "[mpc-nes/input] button note=%d up\n", note);
        }
    }
}

static void handle_note(int source, int channel, int note, int velocity)
{
    int down = velocity > 0;
    if ((unsigned)channel >= 16 || note < 0 || note > 127)
        return;
    if (channel == 9) {
        int pad = -1, i;
        for (i = 0; i < 16; i++)
            if (mpc_pad_notes[i] == (unsigned char)note) {
                pad = i;
                break;
            }
        if (pad >= 0)
            handle_pad(source, pad, down, velocity);
    } else if (channel == 0) {
        handle_button(note, down);
    }
}

static void parse_byte(int source, unsigned char byte)
{
    unsigned char msg[3];
    if (!mpc_midi_feed(&midi_parser[source], byte, msg))
        return;
    if (input_debug && ((msg[0] & 0x0F) == 9 || (msg[0] & 0x0F) == 0))
        fprintf(stderr, "[mpc-nes/input/dbg] src=%d msg=%02x %02x %02x\n",
                source, msg[0], msg[1], msg[2]);
    if ((msg[0] & 0xF0) == 0x90)
        handle_note(source, msg[0] & 0x0F, msg[1], msg[2]);
    else if ((msg[0] & 0xF0) == 0x80)
        handle_note(source, msg[0] & 0x0F, msg[1], 0);
    else if ((msg[0] & 0xF0) == 0xB0)
        handle_cc(msg[0] & 0x0F, msg[1], msg[2]);
}

static void poll_midi(int index)
{
    unsigned char buf[512];
    int fd = midi_fd[index];
    if (fd < 0)
        return;
    for (;;) {
        ssize_t n = read(fd, buf, sizeof buf);
        ssize_t i;
        if (n > 0) {
            for (i = 0; i < n; i++)
                parse_byte(index, buf[i]);
            continue;
        }
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
            break;
        if (n == 0)
            break;
        fprintf(stderr, "[mpc-nes/input] rawmidi read: %s\n", strerror(errno));
        break;
    }
}

static const char *config_path(void)
{
    const char *p = getenv("MPC_NES_CONFIG");
    if (p && *p)
        return p;
    return "controls.cfg";
}

int mpc_input_init(void)
{
    const char *cfg;
    int applied, i, j;
    if (input_ready)
        return 0;
    memset(pad_action, 0, sizeof pad_action);
    memset(pad_is_down, 0, sizeof pad_is_down);
    memset(button_is_down, 0, sizeof button_is_down);
    memset(hold_refs, 0, sizeof hold_refs);
    memset(midi_parser, 0, sizeof midi_parser);
    hold_note = -1;
    quit_requested = 0;
    wheel_delta = 0;
    input_available = 0;
    input_debug = getenv("MPC_NES_INPUT_DEBUG") != NULL;
    leds_enabled = getenv("MPC_NES_NO_LEDS") == NULL;
    if (getenv("MPC_NES_LED_MODEL"))
        led_model = (unsigned char)strtoul(getenv("MPC_NES_LED_MODEL"), NULL, 0);
    cfg = config_path();
    applied = mpc_nes_controls_load(cfg, pad_action);
    if (applied < 0)
        fprintf(stderr, "[mpc-nes/input] %s not found; using built-in pad map\n", cfg);
    else
        fprintf(stderr, "[mpc-nes/input] pad map: %d override(s) from %s\n", applied, cfg);
    for (i = 0; i < 16; i++)
        fprintf(stderr, "[mpc-nes/input] pad%02d -> 0x%03x\n", i + 1, pad_action[i]);
    if (open_controller_pair(&midi_fd[0], &midi_fd[1]) < 0) {
        if (getenv("MPC_NES_ALLOW_NO_INPUT")) {
            input_ready = 1;
            fprintf(stderr, "[mpc-nes/input] no controller found; MPC_NES_ALLOW_NO_INPUT set\n");
            return 0;
        }
        fprintf(stderr, "[mpc-nes/input] ERROR: no MPC raw-MIDI controller found\n");
        return -1;
    }
    input_available = 1;
    if (rawmidi_params(midi_fd[0], 1) < 0)
        fprintf(stderr, "[mpc-nes/input] rawmidi output params: %s\n", strerror(errno));
    if (rawmidi_params(midi_fd[0], 0) < 0)
        fprintf(stderr, "[mpc-nes/input] rawmidi input params: %s\n", strerror(errno));
    if (midi_fd[1] >= 0 && rawmidi_params(midi_fd[1], 0) < 0)
        fprintf(stderr, "[mpc-nes/input] second subdevice input params: %s\n", strerror(errno));
    {
        int do_handshake = getenv("MPC_NES_NO_HANDSHAKE") == NULL;
#if defined(__aarch64__)
        if (getenv("MPC_NES_FORCE_HANDSHAKE") == NULL)
            do_handshake = 0;
#endif
        if (do_handshake) {
            if (controller_handshake(midi_fd[0]) < 0)
                fprintf(stderr, "[mpc-nes/input] controller handshake failed; input may be limited\n");
        } else
            fprintf(stderr, "[mpc-nes/input] controller handshake skipped (Gen 2 default)\n");
    }
    for (i = 0; i < 2; i++) {
        int flags;
        if (midi_fd[i] < 0) continue;
        flags = fcntl(midi_fd[i], F_GETFL, 0);
        if (flags >= 0)
            fcntl(midi_fd[i], F_SETFL, flags | O_NONBLOCK);
    }
    for (j = 0; j < 2; j++)
        poll_midi(j);
    memset(pad_is_down, 0, sizeof pad_is_down);
    memset(button_is_down, 0, sizeof button_is_down);
    memset(hold_refs, 0, sizeof hold_refs);
    hold_note = -1;
    quit_requested = 0;
    wheel_delta = 0;
    if (leds_enabled) {
        send_all_base_leds(0);
        next_led_refresh_ms = now_ms() + 5000;
        fprintf(stderr, "[mpc-nes/input] functional pad backlights enabled (model 0x%02x)\n", led_model);
    } else
        fprintf(stderr, "[mpc-nes/input] pad backlight control disabled\n");
    input_ready = 1;
    fprintf(stderr, "[mpc-nes/input] controller ready (pads ch10, buttons ch1)\n");
    return 0;
}

void mpc_input_shutdown(void)
{
    int i;
    for (i = 0; i < 2; i++) {
        if (midi_fd[i] >= 0)
            close(midi_fd[i]);
        midi_fd[i] = -1;
    }
    input_ready = 0;
    input_available = 0;
}

uint16_t mpc_input_state(void)
{
    if (!input_ready)
        return 0;
    if (input_available) {
        poll_midi(0);
        poll_midi(1);
        if (leds_enabled && now_ms() >= next_led_refresh_ms) {
            send_all_base_leds(1);
            next_led_refresh_ms = now_ms() + 5000;
        }
        if (hold_note >= 0 && !quit_requested && now_ms() - hold_started_ms >= 1200) {
            quit_requested = 1;
            fprintf(stderr, "[mpc-nes/input] STOP/MENU held: exiting emulator\n");
        }
    }
    return held_mask();
}

int mpc_input_quit_requested(void)
{
    return quit_requested;
}

int mpc_input_take_wheel_delta(void)
{
    int d = wheel_delta;
    wheel_delta = 0;
    return d;
}
