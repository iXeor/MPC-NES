#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mpc_controls.h"
#include "mpc_midi.h"

static int failures;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); failures++; } } while (0)

int main(void)
{
    uint16_t actions[16];
    mpc_midi_parser_t p;
    unsigned char msg[3];
    const char *tmp = "test-controls.tmp";
    FILE *f;
    int i, applied;

    mpc_nes_controls_defaults(actions);
    CHECK(actions[0] == MPC_NES_BTN_SELECT);
    CHECK(actions[1] == MPC_NES_BTN_START);
    CHECK(actions[2] == MPC_NES_BTN_B);
    CHECK(actions[3] == MPC_NES_BTN_A);
    CHECK(actions[4] == MPC_NES_BTN_LEFT);
    CHECK(actions[5] == MPC_NES_BTN_DOWN);
    CHECK(actions[6] == MPC_NES_BTN_RIGHT);
    CHECK(actions[7] == MPC_NES_BTN_A);
    CHECK(actions[8] == MPC_NES_BTN_B);
    CHECK(actions[9] == MPC_NES_BTN_UP);
    CHECK(actions[10] == MPC_NES_BTN_START);
    CHECK(actions[11] == MPC_NES_BTN_SELECT);
    CHECK(actions[12] == MPC_NES_BTN_RESET);
    CHECK(actions[13] == 0);
    CHECK(actions[14] == MPC_NES_BTN_MENU);
    CHECK(actions[15] == MPC_NES_BTN_RESET);
    CHECK(mpc_pad_notes[0] == 37 && mpc_pad_notes[3] == 82 && mpc_pad_notes[15] == 53);

    CHECK(mpc_nes_token_value("A") == MPC_NES_BTN_A);
    CHECK(mpc_nes_token_value("button-b") == MPC_NES_BTN_B);
    CHECK(mpc_nes_token_value("select") == MPC_NES_BTN_SELECT);
    CHECK(mpc_nes_token_value("start") == MPC_NES_BTN_START);
    CHECK(mpc_nes_token_value("up") == MPC_NES_BTN_UP);
    CHECK(mpc_nes_token_value("down") == MPC_NES_BTN_DOWN);
    CHECK(mpc_nes_token_value("left") == MPC_NES_BTN_LEFT);
    CHECK(mpc_nes_token_value("right") == MPC_NES_BTN_RIGHT);
    CHECK(mpc_nes_token_value("reset") == MPC_NES_BTN_RESET);
    CHECK(mpc_nes_token_value("menu") == MPC_NES_BTN_MENU);
    CHECK(mpc_nes_token_value("browser") == MPC_NES_BTN_MENU);
    CHECK(mpc_nes_token_value("none") == 0);
    CHECK(mpc_nes_token_value("bogus") == -1);
    CHECK(mpc_nes_token_value("") == -1);
    CHECK(mpc_nes_wheel_delta(1) == 1);
    CHECK(mpc_nes_wheel_delta(3) == 3);
    CHECK(mpc_nes_wheel_delta(127) == -1);
    CHECK(mpc_nes_wheel_delta(125) == -3);
    CHECK(mpc_nes_wheel_delta(64) == -64);

    f = fopen(tmp, "wb");
    CHECK(f != NULL);
    if (f) {
        fputs("# comment\n"
              "pad1 = up\n"
              "pad2 = none\n"
              "pad4 = reset\n"
              "not a mapping\n"
              "pad20 = a\n"
              "pad5 = bogus\n"
              "pad16 = start\n", f);
        fclose(f);
    }
    applied = mpc_nes_controls_load(tmp, actions);
    CHECK(applied == 4);
    CHECK(actions[0] == MPC_NES_BTN_UP);
    CHECK(actions[1] == 0);
    CHECK(actions[3] == MPC_NES_BTN_RESET);
    CHECK(actions[4] == MPC_NES_BTN_LEFT);  /* unknown value kept default */
    CHECK(actions[15] == MPC_NES_BTN_START);
    remove(tmp);
    CHECK(mpc_nes_controls_load("does-not-exist.cfg", actions) == -1);
    mpc_nes_controls_defaults(actions);
    CHECK(actions[0] == MPC_NES_BTN_SELECT);

    memset(&p, 0, sizeof p);
    CHECK(!mpc_midi_feed(&p, 0x99, msg));
    CHECK(!mpc_midi_feed(&p, 36, msg));
    CHECK(mpc_midi_feed(&p, 0, msg));
    CHECK(msg[0] == 0x99 && msg[1] == 36 && msg[2] == 0);
    /* Re-create and feed a real velocity Note On. */
    memset(&p, 0, sizeof p);
    CHECK(!mpc_midi_feed(&p, 0x99, msg));
    CHECK(!mpc_midi_feed(&p, 36, msg));
    CHECK(mpc_midi_feed(&p, 12, msg));
    CHECK(msg[0] == 0x99 && msg[1] == 36 && msg[2] == 12);
    CHECK(!mpc_midi_feed(&p, 38, msg));
    CHECK(mpc_midi_feed(&p, 8, msg)); /* running status */
    CHECK(msg[0] == 0x99 && msg[1] == 38 && msg[2] == 8);
    CHECK(!mpc_midi_feed(&p, 0x89, msg));
    CHECK(!mpc_midi_feed(&p, 38, msg));
    CHECK(mpc_midi_feed(&p, 0, msg));
    CHECK(msg[0] == 0x89 && msg[1] == 38 && msg[2] == 0);
    CHECK(!mpc_midi_feed(&p, 0xA9, msg));
    CHECK(!mpc_midi_feed(&p, 38, msg));
    CHECK(mpc_midi_feed(&p, 0x7F, msg)); /* poly pressure consumes two data bytes */
    CHECK(msg[0] == 0xA9 && msg[1] == 38 && msg[2] == 0x7F);
    CHECK(!mpc_midi_feed(&p, 0xF8, msg)); /* realtime ignored */
    CHECK(!mpc_midi_feed(&p, 0xF0, msg)); /* SysEx start clear status */
    CHECK(!mpc_midi_feed(&p, 0x47, msg));
    CHECK(!mpc_midi_feed(&p, 0xF7, msg));
    for (i = 0; i < 100; i++) {
        CHECK(!mpc_midi_feed(&p, 0xC0, msg));
        CHECK(mpc_midi_feed(&p, (unsigned char)i, msg));
        CHECK(msg[0] == 0xC0 && msg[1] == (unsigned char)i && msg[2] == 0);
    }
    if (failures) {
        fprintf(stderr, "test_core: %d failure(s)\n", failures);
        return 1;
    }
    printf("test_core: NES controls, pad defaults, MIDI parser: OK\n");
    return 0;
}
