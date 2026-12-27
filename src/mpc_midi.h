#ifndef MPC_MIDI_H
#define MPC_MIDI_H

typedef struct mpc_midi_parser {
    unsigned char status;
    unsigned char data[2];
    unsigned char count;
} mpc_midi_parser_t;

/* Feed one raw MIDI byte.  Returns 1 and fills msg[0..2] for a complete
   channel message (velocity 0 for one-data-byte messages), 0 otherwise.
   Running status and SysEx skipping are handled as in the DOOM port. */
int mpc_midi_feed(mpc_midi_parser_t *p, unsigned char byte, unsigned char msg[3]);

#endif
