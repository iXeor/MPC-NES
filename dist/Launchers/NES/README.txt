MPC NES 1.0.1 - Akai MPC One Gen 1 / Gen 2
==========================================

A real NES emulator for MPC One, using the QuickNES core and running through
the MPC OS Launcher.  It needs MPC OS 3.11+ with Enhancements (Launchers)
enabled and does not modify firmware or system files.  Save your MPC project
first: launching stops acvs and restarts it when NES exits.

Install
  1. Copy this NES folder to the root of a USB/SD drive as Launchers/NES/
     (merge with the existing Launchers folder).
  2. Connect the drive, open the mode menu, go past the last page of mode
     tiles and press the NES tile.
  3. In the ROM browser use D-PAD up/down or the DATA JOG WHEEL to choose
     a .nes file, then A, START or push the data wheel to play.  Put your
     own ROMs in the roms/ folder beside launch.sh.  The list grows
     dynamically (no fixed entry limit); UTF-8 names are rendered with
     embedded GNU Unifont BMP glyphs.  ROMs are read directly from the
     drive.  The bundled nes-starter-kit.nes and falling.nes are
     MIT-licensed homebrew examples.
  4. Hold STOP or MENU for about 1.2 seconds to quit back to MPC OS.
     In-game, press pad15 (MENU action) to save and return to ROM browser.

Default controls
  D-PAD    pad5 = left, pad7 = right, pad10 = up, pad6 = down
  A        pad4 or pad8
  B        pad3 or pad9
  START    pad2 or pad11; MENU short press; PLAY / MAIN / jog click; wheel push
  SELECT   pad1 or pad12; STOP short press
  RESET    pad13 or pad16 (hard reset)
  MENU     pad15: in-game save SRAM then return to ROM browser
  NONE     pad14 (unmapped)
  WHEEL    DATA JOG WHEEL scrolls the ROM browser (G2 Private CC 100;
           legacy CC 96 also accepted)
  Edit data/controls.cfg to remap any pad.  Allowed tokens: up down left
  right a b select start reset menu none.

Pad backlight follows the function assigned to each pad:
  green = movement (default pads 5,6,7,10), red = A/B (3,4,8,9),
  purple = Start/Select/ROM menu (1,2,11,12,15), amber = reset (13,16),
  dim grey = unmapped.  The pressed pad turns white.  A remapped pad moves
  its colour with the new function.  MPC_NES_NO_LEDS=1 disables backlights;
  MPC_NES_LED_MODEL=0xNN overrides the SysEx model byte for diagnostics.

Saves
  Battery-backed cartridge SRAM is written to saves/<rom-name>.sav beside
  launch.sh when the drive is writable, and loaded on the next run.  The
  launcher log is nes-launch.log (or /tmp/mpc-nes-launch.log if read-only).
  Only the executable is copied to RAM because the drive can be mounted
  noexec; ROMs are read directly from the drive, so large ROM libraries
  do not consume RAM.

Licenses
  QuickNES core: LGPL-2.1-or-later (see ../vendor/quicknes/LICENSE).
  MPC platform/frontend code: GPL-2.0-or-later (see MPC-PORT-LICENSE.txt).
  nes-starter-kit.nes: MIT license (see roms/NES-STARTER-KIT-LICENSE.txt).
  falling.nes: MIT license (see roms/FALLING-LICENSE.txt).
