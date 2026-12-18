# Chromebook Audio Probe Notes

## Why This Is Separate

Chromebook audio may be Google-flavored platform integration, but it is usually
not controlled by the ChromeOS EC keyboard path.

The keyboard driver should not grow audio policy, codec setup, DSP firmware, or
board topology logic. Keeping audio separate gives us a cleaner EC driver and a
better chance of upstreaming both pieces later.

## Likely Audio Shapes

Different Chromebook families use very different audio stacks.

Possible x86 paths:

- Intel HDA
- Intel SST
- Intel SOF
- ACPI-described I2S codecs
- Realtek, Maxim, Dialog, or other board codecs
- board-specific topology or firmware blobs

Possible ARM paths:

- SoC I2S controller
- external codec such as Maxim or Realtek
- device-tree or firmware-described routing

ChromeOS also uses CRAS in userland. CRAS itself is not the kernel driver, but
ChromeOS board configuration can hide useful clues about routing, mixer names,
and codec expectations.

## Current Terra Lead

The target may identify as:

```text
GOOGLE-Terra-1.0
```

and may use an audio path named:

```text
chtrt5650
```

Treat that as a strong hint for a Cherry Trail or related Intel low-power SoC
audio machine path using a Realtek RT5650-family codec. This is exactly the
kind of audio setup that should stay separate from the ChromeOS EC keyboard
driver:

- the EC may expose laptop buttons and switches
- the audio path likely needs controller, codec, routing, and possibly
  firmware/topology investigation
- a future Haiku audio branch should start from the exact device IDs and Linux
  driver bindings, not from the EC keyboard code

## What To Capture On Haiku

On the target Haiku machine, capture:

```sh
listdev
```

Also inspect the kernel/system log for audio-ish words:

```sh
grep -i -E "audio|sound|hda|i2s|sst|sof|codec|realtek|maxim|dialog|da7219|rt56|alc|cras" /boot/system/var/log/syslog
```

The exact log path may vary by Haiku image. If the file is missing, use Log
Viewer and search the same terms.

## What To Capture From Linux If Available

If the same Chromebook can boot Linux, collect:

```sh
lspci -nn
lsusb
aplay -l
arecord -l
dmesg | grep -i -E "audio|sound|hda|i2s|sst|sof|codec|realtek|maxim|dialog|da7219|rt56|alc|cras"
find /sys/bus/acpi/devices -maxdepth 2 -type f -name hid -print -exec cat {} \;
find /sys/bus/platform/devices -maxdepth 2 -type f -name modalias -print -exec cat {} \;
```

For the Terra/chtrt5650 lead, also try:

```sh
dmesg | grep -i -E "terra|cht|chtrt|rt5650|5650|sst|sof|i2s"
find /sys -iname "*rt5650*" -o -iname "*chtrt*"
grep -R . /sys/bus/acpi/devices 2>/dev/null | grep -i -E "terra|rt5650|10ec|cht"
```

If ChromeOS is available, also look for board audio configuration names under:

```text
/etc/cras/
/usr/share/alsa/ucm/
/usr/share/alsa/ucm2/
```

Do not copy proprietary blobs into this repository. Just record names, device
IDs, routing hints, and which upstream Linux drivers bind.

## What We Need Before Porting

Before starting a Haiku audio driver branch, identify:

- exact Chromebook model
- CPU or SoC generation
- audio controller PCI ID or platform device name
- codec model
- whether a DSP firmware/topology file is required
- which Linux kernel driver binds
- whether Haiku already has a nearby driver to extend

## Decision Rule

Call audio out of scope for the EC keyboard milestone.

Reopen it once the keyboard works or once hardware evidence shows the audio
path is small enough to handle cleanly. If it turns out to be Intel SST/SOF
plus board topology, it deserves its own planning and test harness rather than
being bolted onto the keyboard project.
