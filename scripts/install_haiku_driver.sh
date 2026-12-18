#!/usr/bin/env bash

#
#     Project: Haiku ChromeOS EC Port
#     --------------------------------
#
#     File: install_haiku_driver.sh
#
#     Purpose:
#
#         Install the ChromeOS EC keyboard driver on a real Haiku system in
#         the safest local override location.
#
#     Responsibilities:
#
#         - copy the driver to the non-packaged kernel driver bin directory
#         - publish the matching input keyboard device symlink
#         - optionally install the diagnostic probe utility
#         - make backups of replaced local files
#
#     This file intentionally does NOT contain:
#
#         - package management changes
#         - system package overwrite logic
#         - build steps
#

set -euo pipefail
IFS=$'\n\t'


SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "${SCRIPT_DIR}/.." && pwd)"

DRIVER_SOURCE="${DRIVER_SOURCE:-}"
PROBE_SOURCE="${PROBE_SOURCE:-}"
DRY_RUN=0

DRIVER_BIN_DIR="/boot/home/config/non-packaged/add-ons/kernel/drivers/bin"
DRIVER_DEV_DIR="/boot/home/config/non-packaged/add-ons/kernel/drivers/dev/input/keyboard/cros_ec"
USER_BIN_DIR="/boot/home/config/non-packaged/bin"


log()
{
	printf '[install-cros-ec] %s\n' "$*"
}


die()
{
	printf '[install-cros-ec] error: %s\n' "$*" >&2
	exit 1
}


usage()
{
	cat <<'EOF'
Usage:
  scripts/install_haiku_driver.sh [--driver FILE] [--probe FILE] [--dry-run]

Installs into:
  /boot/home/config/non-packaged/add-ons/kernel/drivers/bin/cros_ec_keyboard
  /boot/home/config/non-packaged/add-ons/kernel/drivers/dev/input/keyboard/cros_ec/0

After installation, reboot Haiku and run:
  cros_ec_probe --watch
EOF
}


run()
{
	if [[ "${DRY_RUN}" -eq 1 ]]; then
		printf '[install-cros-ec] dry-run:'
		printf ' %q' "$@"
		printf '\n'
		return
	fi

	"$@"
}


backup_if_present()
{
	local path="$1"
	local timestamp

	if [[ ! -e "${path}" && ! -L "${path}" ]]; then
		return
	fi

	timestamp="$(date +%Y%m%d-%H%M%S)"
	run mv "${path}" "${path}.backup-${timestamp}"
}


remove_if_present()
{
	local path="$1"

	if [[ ! -e "${path}" && ! -L "${path}" ]]; then
		return
	fi

	run rm -f "${path}"
}


remove_devfs_backup_symlinks()
{
	local backup_path

	for backup_path in "${DRIVER_DEV_DIR}"/0.backup-*; do
		if [[ -e "${backup_path}" || -L "${backup_path}" ]]; then
			run rm -f "${backup_path}"
		fi
	done
}


find_default_driver()
{
	local candidate

	for candidate in \
		"${REPO_ROOT}/out/haiku-driver/cros_ec_keyboard" \
		"${REPO_ROOT}/third_party/upstream/haiku/cros_ec_keyboard" \
		"${REPO_ROOT}/cros_ec_keyboard" \
		"${SCRIPT_DIR}/cros_ec_keyboard"; do
		if [[ -f "${candidate}" ]]; then
			printf '%s\n' "${candidate}"
			return 0
		fi
	done

	return 1
}


parse_arguments()
{
	while [[ $# -gt 0 ]]; do
		case "$1" in
			--driver)
				[[ $# -ge 2 ]] ||
					die "--driver requires a file argument"
				DRIVER_SOURCE="$2"
				shift 2
				;;
			--probe)
				[[ $# -ge 2 ]] ||
					die "--probe requires a file argument"
				PROBE_SOURCE="$2"
				shift 2
				;;
			--dry-run)
				DRY_RUN=1
				shift
				;;
			-h|--help)
				usage
				exit 0
				;;
			*)
				die "unknown argument: $1"
				;;
		esac
	done
}


main()
{
	parse_arguments "$@"

	if [[ "$(uname -s)" != "Haiku" ]]; then
		die "this installer must be run on the target Haiku system"
	fi

	if [[ -z "${DRIVER_SOURCE}" ]]; then
		DRIVER_SOURCE="$(find_default_driver)" ||
			die "driver binary not found; pass --driver /path/to/cros_ec_keyboard"
	fi

	[[ -f "${DRIVER_SOURCE}" ]] ||
		die "driver binary not found: ${DRIVER_SOURCE}"

	log "Installing driver from ${DRIVER_SOURCE}"
	run mkdir -p "${DRIVER_BIN_DIR}" "${DRIVER_DEV_DIR}"

	backup_if_present "${DRIVER_BIN_DIR}/cros_ec_keyboard"
	run cp "${DRIVER_SOURCE}" "${DRIVER_BIN_DIR}/cros_ec_keyboard"
	run chmod 0755 "${DRIVER_BIN_DIR}/cros_ec_keyboard"

	remove_devfs_backup_symlinks
	remove_if_present "${DRIVER_DEV_DIR}/0"
	run ln -s "../../../../bin/cros_ec_keyboard" "${DRIVER_DEV_DIR}/0"

	if [[ -n "${PROBE_SOURCE}" ]]; then
		[[ -f "${PROBE_SOURCE}" ]] ||
			die "probe binary not found: ${PROBE_SOURCE}"

		log "Installing probe tool from ${PROBE_SOURCE}"
		run mkdir -p "${USER_BIN_DIR}"
		backup_if_present "${USER_BIN_DIR}/cros_ec_probe"
		run cp "${PROBE_SOURCE}" "${USER_BIN_DIR}/cros_ec_probe"
		run chmod 0755 "${USER_BIN_DIR}/cros_ec_probe"
	fi

	log "Installed local ChromeOS EC keyboard driver"
	log "Reboot Haiku, then run: cros_ec_probe --watch"
}


main "$@"

# end of install_haiku_driver.sh
