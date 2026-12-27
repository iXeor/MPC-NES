#ifndef MPC_INPUT_H
#define MPC_INPUT_H

#include <stdint.h>

int mpc_input_init(void);
void mpc_input_shutdown(void);

/* Poll raw MIDI, handle LED refreshes/hold timers and return the currently
   held NES buttons (MPC_NES_BTN_* bits, including MPC_NES_BTN_RESET). */
uint16_t mpc_input_state(void);

/* Sticky flag set when STOP/MENU has been held for ~1.2 seconds. */
int mpc_input_quit_requested(void);

/* Return and clear the accumulated DATA JOG WHEEL steps since the last call.
   G2 sends them as CC 100 (0x64); legacy MPC used CC 96. */
int mpc_input_take_wheel_delta(void);

#endif
