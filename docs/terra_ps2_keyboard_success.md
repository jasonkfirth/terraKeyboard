# ASUS C202S Terra Keyboard Success

The ASUS C202S / Google Terra built-in keyboard did not come up through the
ChromeOS EC MKBP keyboard path.  The EC LPC memory map was present, but the
keyboard-related host commands returned `EC_RES_INVALID_COMMAND`.

The working path was Haiku's existing PS/2 bus manager.

## What Worked

- Add polling while PS/2 commands are in flight so reset/get-id responses are
  not missed when IRQ1 does not arrive in time.
- Add a conservative keyboard-byte polling fallback after setup completes.
- Feed polled keyboard bytes through the existing `ps2_dev_handle_int()` path.
- Leave aux/mouse bytes alone.
- Do not send extra PS/2 commands during live key polling.

## Hardware Evidence

Before the keyboard-byte polling fallback, Haiku published
`/dev/input/keyboard/at/0`, but runtime key presses did not reach
`KB_READ`.  The PS/2 status register stayed at:

```text
status=0x01
obf=set
aux=clear
source=keyboard
```

After installing the polling fallback and rebooting:

```text
KERN: ps2: keyboard polling fallback started
KERN: ps2: devfs_publish_device input/keyboard/at/0, status = 0x00000000
KERN: ps2: keyboard found
```

`keyboard_debug_reader` then received raw packets from repeated built-in
`c`, `v`, and `b` key presses:

```text
packet=1 keycode=78 state=up
packet=2 keycode=79 state=down
packet=3 keycode=79 state=up
packet=4 keycode=80 state=down
packet=5 keycode=80 state=up
```

## Build And Install

On the Haiku target:

```sh
./scripts/build_haiku_ps2_bus_manager.sh
./scripts/install_haiku_ps2_bus_manager.sh
sync
shutdown -r
```

After reboot:

```sh
find /dev/input -maxdepth 4 -ls
./build/haiku-tools/ps2_status_probe
./build/haiku-tools/keyboard_debug_reader --count 12
```

## Backout

Remove the non-packaged override and reboot:

```sh
rm -f /boot/home/config/non-packaged/add-ons/kernel/bus_managers/ps2
sync
shutdown -r
```

The installer backs up an existing local override as
`ps2.backup-YYYYMMDD-HHMMSS`.
