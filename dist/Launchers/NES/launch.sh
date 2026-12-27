#!/bin/sh
# MPC NES Launcher for MPC One (MPC OS 3.11+, Launchers enhancement).
#
# Stops acvs, runs the NES emulator on DRM/KMS with ACVA3 PCM + raw MIDI,
# and restarts acvs when it exits.  The executable and ROMs are copied to RAM
# because the SD/USB drive may be mounted noexec.
set -u

D="${AZ0X_SCRIPT_SRCDIR:-$(pwd)}"

if ( : >> "$D/nes-launch.log" ) 2>/dev/null; then
	LOG="$D/nes-launch.log"
else
	LOG="/tmp/mpc-nes-launch.log"
fi
exec >> "$LOG" 2>&1

LOCK="/tmp/mpc-nes.lock"
if ! mkdir "$LOCK" 2>/dev/null; then
	oldpid="$(cat "$LOCK/pid" 2>/dev/null || true)"
	if [ -n "$oldpid" ] && kill -0 "$oldpid" 2>/dev/null; then
		echo "$(date): NES is already running (pid $oldpid)"
		exit 0
	fi
	rm -rf "$LOCK"
	mkdir "$LOCK" || { echo "$(date): cannot create lock"; exit 1; }
fi
echo $$ > "$LOCK/pid"

RAM="/tmp/mpc-nes.$$"
STOPPED=0
CLEANED=0

cleanup() {
	rc=$?
	[ "$CLEANED" = 1 ] && return
	CLEANED=1
	echo "$(date): NES launcher exiting with status $rc"
	sync
	if [ "$STOPPED" = 1 ]; then
		echo "$(date): restarting acvs"
		systemctl start acvs
		i=0
		while [ "$i" -lt 20 ]; do
			systemctl is-active --quiet acvs && break
			sleep 1
			i=$((i + 1))
		done
		echo "$(date): acvs is now $(systemctl is-active acvs 2>/dev/null || true)"
	fi
	rm -rf "$RAM" "$LOCK"
	exit "$rc"
}
trap cleanup EXIT
trap 'exit 130' HUP INT TERM

fail() {
	echo "$(date): ERROR: $*"
	exit 1
}

echo "$(date): MPC NES launch; dir=$D"
echo "kernel=$(uname -a 2>/dev/null || true)"

case "$(uname -m 2>/dev/null || echo unknown)" in
	armv7l|armv7*|armv6l|arm)
		BIN="bin/mpc-nes-arm32"
		;;
	aarch64|arm64)
		BIN="bin/mpc-nes-arm64"
		;;
	*)
		fail "unsupported CPU architecture: $(uname -m 2>/dev/null || echo unknown)"
		;;
esac

[ -f "$D/$BIN" ] || fail "missing $BIN"
mkdir -p "$RAM/game" "$RAM/home" || fail "cannot create RAM folder"
cp "$D/$BIN" "$RAM/mpc-nes" || fail "cannot copy executable to RAM"
chmod 755 "$RAM/mpc-nes" || fail "cannot chmod RAM executable"
[ -x "$RAM/mpc-nes" ] || fail "RAM executable is not executable"

# Read ROMs directly from the drive.  Earlier versions copied every ROM to
# /tmp (RAM), which is slow and exhausts RAM for large libraries (the test
# library has 1377 ROMs).  noexec only prevents executing files there.
ROMDIR="$D/roms"
if [ ! -d "$ROMDIR" ]; then
	mkdir -p "$RAM/game/roms" || fail "cannot create fallback ROM folder"
	ROMDIR="$RAM/game/roms"
	echo "warning: $D/roms missing; using empty $ROMDIR"
fi

if [ -f "$D/data/controls.cfg" ]; then
	cp "$D/data/controls.cfg" "$RAM/game/controls.cfg" || fail "cannot copy controls.cfg"
fi

STATE="$D/saves"
if mkdir -p "$STATE" 2>/dev/null && ( : > "$STATE/.write-test" ) 2>/dev/null; then
	rm -f "$STATE/.write-test"
	echo "save folder (on drive): $STATE"
else
	STATE="$RAM/game/saves"
	echo "drive is read-only; saves will last for this run only ($STATE)"
fi

sync
if systemctl is-active --quiet acvs 2>/dev/null; then
	echo "$(date): stopping acvs"
	STOPPED=1
	if ! systemctl stop acvs; then
		echo "$(date): systemctl stop acvs returned an error; checking service state"
		sleep 1
		if systemctl is-active --quiet acvs 2>/dev/null; then
			fail "could not stop acvs"
		fi
	fi
	sleep 1
else
	echo "$(date): warning: acvs was not active; continuing"
fi

echo "$(date): starting NES; ROMs=$ROMDIR state=$STATE"
cd "$STATE" || cd "$RAM" || fail "cannot enter state folder"
HOME="$STATE" MPC_NES_ROM_DIR="$ROMDIR" MPC_NES_SAVE_DIR="$STATE" \
	MPC_NES_CONFIG="$RAM/game/controls.cfg" "$RAM/mpc-nes"
rc=$?
echo "$(date): NES exited with status $rc"
exit "$rc"
