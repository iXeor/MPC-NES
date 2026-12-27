#include "mpc_controls.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const unsigned char mpc_pad_notes[16] = {
    37, 36, 42, 82, 40, 38, 46, 44,
    48, 47, 45, 43, 49, 55, 51, 53
};

static void normalize(char *dst, size_t n, const char *src)
{
    size_t i = 0;
    while (*src && i + 1 < n) {
        unsigned char c = (unsigned char)*src++;
        if (isalnum(c))
            dst[i++] = (char)tolower(c);
    }
    dst[i] = 0;
}

int mpc_nes_token_value(const char *token)
{
    char t[32];
    if (!token)
        return -1;
    normalize(t, sizeof t, token);
    if (!t[0])
        return -1;
    if (!strcmp(t, "none") || !strcmp(t, "off") || !strcmp(t, "disabled"))
        return 0;
    if (!strcmp(t, "a") || !strcmp(t, "buttona")) return MPC_NES_BTN_A;
    if (!strcmp(t, "b") || !strcmp(t, "buttonb")) return MPC_NES_BTN_B;
    if (!strcmp(t, "select")) return MPC_NES_BTN_SELECT;
    if (!strcmp(t, "start")) return MPC_NES_BTN_START;
    if (!strcmp(t, "up")) return MPC_NES_BTN_UP;
    if (!strcmp(t, "down")) return MPC_NES_BTN_DOWN;
    if (!strcmp(t, "left")) return MPC_NES_BTN_LEFT;
    if (!strcmp(t, "right")) return MPC_NES_BTN_RIGHT;
    if (!strcmp(t, "reset")) return MPC_NES_BTN_RESET;
    if (!strcmp(t, "menu") || !strcmp(t, "browser") || !strcmp(t, "roms"))
        return MPC_NES_BTN_MENU;
    return -1;
}

int mpc_nes_wheel_delta(unsigned value)
{
    value &= 0x7F;
    return value < 64 ? (int)value : (int)value - 128;
}

void mpc_nes_controls_defaults(uint16_t actions[16])
{
    static const uint16_t defaults[16] = {
        MPC_NES_BTN_SELECT, MPC_NES_BTN_START, MPC_NES_BTN_B, MPC_NES_BTN_A,
        MPC_NES_BTN_LEFT,   MPC_NES_BTN_DOWN,  MPC_NES_BTN_RIGHT, MPC_NES_BTN_A,
        MPC_NES_BTN_B,      MPC_NES_BTN_UP,    MPC_NES_BTN_START, MPC_NES_BTN_SELECT,
        MPC_NES_BTN_RESET,  0,                 MPC_NES_BTN_MENU, MPC_NES_BTN_RESET
    };
    memcpy(actions, defaults, sizeof defaults);
}

static char *trim(char *s)
{
    char *e;
    while (*s && isspace((unsigned char)*s)) s++;
    e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
    return s;
}

int mpc_nes_controls_load(const char *path, uint16_t actions[16])
{
    FILE *f;
    char line[256];
    int applied = 0, lineno = 0;
    mpc_nes_controls_defaults(actions);
    if (!path || !*path)
        return -1;
    f = fopen(path, "r");
    if (!f)
        return -1;
    while (fgets(line, sizeof line, f)) {
        char *eq, *key, *value, *hash, *digits;
        int pad;
        lineno++;
        hash = strchr(line, '#');
        if (hash) *hash = 0;
        eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        key = trim(line);
        value = trim(eq + 1);
        if (!key[0] || !value[0]) continue;
        if (tolower((unsigned char)key[0]) != 'p' ||
            tolower((unsigned char)key[1]) != 'a' ||
            tolower((unsigned char)key[2]) != 'd' ||
            !isdigit((unsigned char)key[3]))
            continue;
        digits = key + 3;
        while (isdigit((unsigned char)*digits)) digits++;
        pad = atoi(key + 3);
        if (*digits || pad < 1 || pad > 16) {
            fprintf(stderr, "[mpc-nes/input] %s:%d: pad must be pad1..pad16\n", path, lineno);
            continue;
        }
        {
            int valuebits = mpc_nes_token_value(value);
            if (valuebits < 0) {
                fprintf(stderr, "[mpc-nes/input] %s:%d: unknown NES button token '%s'\n",
                        path, lineno, value);
                continue;
            }
            actions[pad - 1] = (uint16_t)valuebits;
            applied++;
        }
    }
    fclose(f);
    return applied;
}
