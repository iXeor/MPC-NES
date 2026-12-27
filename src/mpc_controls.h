#ifndef MPC_CONTROLS_H
#define MPC_CONTROLS_H

#include <stdint.h>

/* NES controller bits use QuickNES's JOY_* layout. */
#define MPC_NES_BTN_A      0x001
#define MPC_NES_BTN_B      0x002
#define MPC_NES_BTN_SELECT 0x004
#define MPC_NES_BTN_START  0x008
#define MPC_NES_BTN_UP     0x010
#define MPC_NES_BTN_DOWN   0x020
#define MPC_NES_BTN_LEFT   0x040
#define MPC_NES_BTN_RIGHT  0x080
#define MPC_NES_BTN_RESET  0x100
#define MPC_NES_BTN_MENU   0x200

/* Pad 1..16 MIDI notes on channel 10 (bottom-left to top-right). */
extern const unsigned char mpc_pad_notes[16];

/* Return the NES bit for a config token, -1 for an unknown token. */
int mpc_nes_token_value(const char *token);

/* DATA JOG WHEEL (G2 CC 100, legacy CC 96) sends signed 7-bit relative
   deltas: 1..63 = clockwise, 64..127 = negative (128-value). */
int mpc_nes_wheel_delta(unsigned value);

/* Default pad1..pad16 -> NES button bit (0 = unmapped). */
void mpc_nes_controls_defaults(uint16_t actions[16]);

/* Apply padN = token lines from path.  Returns valid overrides or -1 if the
   file cannot be opened (the default table remains loaded). */
int mpc_nes_controls_load(const char *path, uint16_t actions[16]);

#endif
