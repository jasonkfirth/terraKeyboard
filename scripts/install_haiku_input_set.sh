#!/usr/bin/env bash
# Project: Haiku Terra Input
# File: install_haiku_input_set.sh
# Purpose: Install the verified Beta 6 keyboard and touchpad artifact set.
# Responsibilities: Validate build receipts, preserve the four existing
#   overrides, stage replacements, and restore them if installation fails.
# This file does not reboot, explicitly reload modules, restart input_server,
# or touch audio. Haiku can automatically reload the replaced mouse add-on.

set -euo pipefail
umask 077

stage=/boot/home/terra_input_beta6_20260912
keyboard="$stage/keyboard/out/native-beta6"
touchpad="$stage/touchpad/out/native-beta6"
backup="$stage/input-backup"
dry_run=0
[[ $# -eq 0 || ( $# -eq 1 && $1 == --dry-run ) ]] || exit 2
if [[ ${1:-} == --dry-run ]]; then dry_run=1; fi

hash_file()
{
	local value
	value=$(sha256sum -- "$1")
	printf '%s' "${value%% *}"
}

check_hash()
{
	local actual
	actual=$(hash_file "$1")
	[[ $actual == "$2" ]]
}

names=(ps2 pch_i2c i2c_elan mouse)
sources=(
	"$keyboard/ps2_terra_keyboard_polling"
	"$touchpad/pch_i2c" "$touchpad/i2c_elan" "$touchpad/mouse"
)
targets=(
	/boot/home/config/non-packaged/add-ons/kernel/bus_managers/ps2
	/boot/home/config/non-packaged/add-ons/kernel/busses/i2c/pch_i2c
	/boot/home/config/non-packaged/add-ons/kernel/drivers/input/i2c_elan
	/boot/system/non-packaged/add-ons/input_server/devices/mouse
)
old_hashes=(
	ef06b48ee034c70e6b1c448bd9ab1a35d9760bc192911aac220879e721976700
	ce4865aa8f322152b1a5d43614ca625426fb63894bef458728835041b70076ca
	56c9790da505fbbfd6bddd856d253f50e1c237a6ac9627f3c6510b5aac3afd0d
	62e4f6f000ce42551225a9dc389a3a1ac38963076b23600de1a90404982a2d05
)
new_hashes=()
staged_files=()

machine=$(hostname)
release=$(uname -r)
architecture=$(uname -m)
[[ $machine == haiku64-fbc && $release == 'R1~beta6' ]]
[[ $architecture == x86_64 ]]
volume=$(df /boot)
grep -Fq 'Device: /dev/disk/mmc/0/2' <<< "$volume"
grep -Fq 'File System: bfs' <<< "$volume"
[[ ! -e "$backup" && ! -L "$backup" ]]

# Reuse the keyboard project's receipt, patch and running-kernel validation.
bash "$stage/keyboard/scripts/install_haiku_ps2_bus_manager.sh" \
	--ps2 "${sources[0]}" --dry-run
[[ $(< "$touchpad/HAIKU_REVISION") == c7bb70de354d1d816785909391e86b349ae5a3b6 ]]
check_hash "$stage/touchpad/patches/haiku-terra-touchpad.patch" "$(< "$touchpad/PATCH_SHA256")"
(cd "$touchpad"; sha256sum -c SHA256SUMS)
stage_device=$(stat -c %d "$stage")

for index in "${!targets[@]}"; do
	[[ -f ${targets[index]} && ! -L ${targets[index]} ]]
	# Staging outside watched add-on directories must still permit atomic rename.
	target_device=$(stat -c %d "${targets[index]%/*}")
	[[ $stage_device == "$target_device" ]]
	check_hash "${targets[index]}" "${old_hashes[index]}"
	[[ -f ${sources[index]} && ! -L ${sources[index]} ]]
	# These must be linked ELF64 x86_64 add-ons, not relocatable host checks.
	header=$(od -An -tx1 -N20 -- "${sources[index]}" | tr -d ' \n')
	[[ ${header:0:14} == 7f454c46020101 && ${header:32:8} == 03003e00 ]]
	new_hashes+=("$(hash_file "${sources[index]}")")
	printf '%s: %s -> %s\n' "${names[index]}" "${old_hashes[index]}" "${new_hashes[index]}"
done
if [[ $dry_run == 1 ]]; then
	echo INPUT_SET_DRY_RUN_OK
	exit 0
fi

mkdir "$backup"
for index in "${!targets[@]}"; do
	cp -p -- "${targets[index]}" "$backup/${names[index]}"
	check_hash "$backup/${names[index]}" "${old_hashes[index]}"
done

installed=0
rollback()
{
	local result=$? index restore
	trap - EXIT HUP INT TERM
	if [[ $result -ne 0 ]]; then
		printf 'Input installation failed; restoring %s replaced files.\n' "$installed" >&2
		for ((index=0; index<installed; index++)); do
			restore=$(mktemp "$backup/.${names[index]}-restore.XXXXXXXX")
			cp -p -- "$backup/${names[index]}" "$restore"
			mv -f -- "$restore" "${targets[index]}"
			check_hash "${targets[index]}" "${old_hashes[index]}"
		done
		sync
	fi
	# Any remaining staged files are our mktemp-created files, not live modules.
	for index in "${staged_files[@]}"; do
		if [[ -f $index ]]; then rm -f -- "$index"; fi
	done
	exit "$result"
}
trap rollback EXIT
trap 'exit 1' HUP INT TERM

for index in "${!targets[@]}"; do
	# The input-server monitor does not ignore dotfiles. Keep staging outside
	# its watched directories, on the same volume for the final atomic rename.
	staged_files+=("$(mktemp "$backup/.${names[index]}-install.XXXXXXXX")")
	cp -- "${sources[index]}" "${staged_files[index]}"
	chmod 0555 "${staged_files[index]}"
	check_hash "${staged_files[index]}" "${new_hashes[index]}"
done
sync

# Rename instead of truncating files that may still back loaded module images.
# The kernel set takes effect on reboot. Haiku may reload the mouse add-on
# automatically, including a brief fallback to the packaged mouse component.
for index in "${!targets[@]}"; do
	check_hash "${targets[index]}" "${old_hashes[index]}"
	# Include this slot in rollback before rename, including signal delivery
	# immediately after a successful rename. Restoring an unchanged file is safe.
	installed=$((index + 1))
	mv -f -- "${staged_files[index]}" "${targets[index]}"
	done_hash=$(hash_file "${targets[index]}")
	[[ $done_hash == "${new_hashes[index]}" ]]
done
sync
trap - EXIT HUP INT TERM
printf 'Backup directory: %s\n' "$backup"
echo 'All four files installed. Reboot and physical input testing remain pending.'
echo INPUT_SET_INSTALLED

# end of install_haiku_input_set.sh
