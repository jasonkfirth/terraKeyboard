#!/usr/bin/env bash

#
#     Project: Haiku ChromeOS EC Port
#     --------------------------------
#
#     File: prepare_haiku_tree.sh
#
#     Purpose:
#
#         Stage the ChromeOS EC keyboard driver sources into a local Haiku
#         source tree in the layout expected by Haiku's build system.
#
#     Responsibilities:
#
#         - copy the overlay driver sources into the Haiku tree
#         - copy the Linux-independent common EC helpers alongside the driver
#         - patch Haiku's input driver Jamfile to include the new driver
#
#     This file intentionally does NOT contain:
#
#         - package installation
#         - source cloning
#         - actual jam builds
#

set -euo pipefail
IFS=$'\n\t'


# --------------------------------------------------------------------------- #
# Configuration                                                               #
# --------------------------------------------------------------------------- #

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "${SCRIPT_DIR}/.." && pwd)"

HAIKU_TOP="${HAIKU_TOP:-${REPO_ROOT}/third_party/upstream/haiku}"
OVERLAY_DIR="${REPO_ROOT}/haiku_overlay/src/add-ons/kernel/drivers/input/cros_ec_keyboard"
TARGET_DIR="${HAIKU_TOP}/src/add-ons/kernel/drivers/input/cros_ec_keyboard"
INPUT_JAMFILE="${HAIKU_TOP}/src/add-ons/kernel/drivers/input/Jamfile"
INCLUDE_LINE='SubInclude HAIKU_TOP src add-ons kernel drivers input cros_ec_keyboard ;'


# --------------------------------------------------------------------------- #
# Logging                                                                     #
# --------------------------------------------------------------------------- #

log()
{
	printf '[prepare-haiku] %s\n' "$*"
}


die()
{
	printf '[prepare-haiku] error: %s\n' "$*" >&2
	exit 1
}


# --------------------------------------------------------------------------- #
# File staging                                                                #
# --------------------------------------------------------------------------- #

copy_file()
{
	local source_path="$1"
	local target_path="$2"

	if [[ ! -f "${source_path}" ]]; then
		die "missing source file: ${source_path}"
	fi

	cp -f "${source_path}" "${target_path}"
}


stage_driver_sources()
{
	mkdir -p "${TARGET_DIR}"

	copy_file "${OVERLAY_DIR}/Jamfile" \
		"${TARGET_DIR}/Jamfile"
	copy_file "${OVERLAY_DIR}/CrosEcLpcTransport.h" \
		"${TARGET_DIR}/CrosEcLpcTransport.h"
	copy_file "${OVERLAY_DIR}/CrosEcDebug.h" \
		"${TARGET_DIR}/CrosEcDebug.h"
	copy_file "${OVERLAY_DIR}/CrosEcLpcTransport.cpp" \
		"${TARGET_DIR}/CrosEcLpcTransport.cpp"
	copy_file "${OVERLAY_DIR}/CrosEcKeyboardDriver.cpp" \
		"${TARGET_DIR}/CrosEcKeyboardDriver.cpp"
	copy_file "${OVERLAY_DIR}/CrosEcProbeDriver.cpp" \
		"${TARGET_DIR}/CrosEcProbeDriver.cpp"

	copy_file "${REPO_ROOT}/src/common/CrosEcDefs.h" \
		"${TARGET_DIR}/CrosEcDefs.h"
	copy_file "${REPO_ROOT}/src/common/CrosEcProtocol.h" \
		"${TARGET_DIR}/CrosEcProtocol.h"
	copy_file "${REPO_ROOT}/src/common/CrosEcProtocol.cpp" \
		"${TARGET_DIR}/CrosEcProtocol.cpp"
	copy_file "${REPO_ROOT}/src/common/CrosEcKeyboardMatrix.h" \
		"${TARGET_DIR}/CrosEcKeyboardMatrix.h"
	copy_file "${REPO_ROOT}/src/common/CrosEcKeyStream.h" \
		"${TARGET_DIR}/CrosEcKeyStream.h"
	copy_file "${REPO_ROOT}/src/common/CrosEcKeyboardMatrix.cpp" \
		"${TARGET_DIR}/CrosEcKeyboardMatrix.cpp"
	copy_file "${REPO_ROOT}/src/common/CrosEcMkbpInput.h" \
		"${TARGET_DIR}/CrosEcMkbpInput.h"
	copy_file "${REPO_ROOT}/src/common/CrosEcMkbpInput.cpp" \
		"${TARGET_DIR}/CrosEcMkbpInput.cpp"
	copy_file "${REPO_ROOT}/src/haiku/shared/CrosEcDeviceInterface.h" \
		"${TARGET_DIR}/CrosEcDeviceInterface.h"
}


patch_input_jamfile()
{
	if [[ ! -f "${INPUT_JAMFILE}" ]]; then
		die "missing Haiku input driver Jamfile: ${INPUT_JAMFILE}"
	fi

	if grep -Fq "${INCLUDE_LINE}" "${INPUT_JAMFILE}"; then
		return
	fi

	log "Patching Haiku input driver Jamfile"

	local temp_file
	temp_file="$(mktemp)"

	awk -v include_line="${INCLUDE_LINE}" '
		BEGIN {
			inserted = 0
		}
		$0 == "SubInclude HAIKU_TOP src add-ons kernel drivers input hyperv_hid ;" {
			print include_line
			inserted = 1
		}
		{ print }
		END {
			if (!inserted)
				print include_line
		}
	' "${INPUT_JAMFILE}" > "${temp_file}"

	mv "${temp_file}" "${INPUT_JAMFILE}"
}


# --------------------------------------------------------------------------- #
# Main                                                                        #
# --------------------------------------------------------------------------- #

main()
{
	if [[ ! -d "${HAIKU_TOP}" ]]; then
		die "Haiku source tree not found: ${HAIKU_TOP}"
	fi

	stage_driver_sources
	patch_input_jamfile

	log "Staged cros_ec keyboard driver into ${TARGET_DIR}"
}


main "$@"

# end of prepare_haiku_tree.sh
