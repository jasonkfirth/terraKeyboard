#!/usr/bin/env bash

#
#     Project: Haiku ChromeOS EC Port
#     --------------------------------
#
#     File: build_haiku_probe_tool.sh
#
#     Purpose:
#
#         Build the Haiku userland diagnostic probe utilities.
#
#     Responsibilities:
#
#         - verify the script is running on Haiku
#         - compile the EC probe utility with the shared EC helper sources
#         - compile the PS/2 status probe utility
#         - compile the keyboard debug-reader utility
#         - place the resulting binary in build/haiku-tools/
#
#     This file intentionally does NOT contain:
#
#         - kernel driver installation
#         - cross-compilation from Linux
#         - hardware probing logic
#

set -euo pipefail
IFS=$'\n\t'


SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "${SCRIPT_DIR}/.." && pwd)"
BUILD_DIR="${REPO_ROOT}/build/haiku-tools"
CROS_EC_OUTPUT="${BUILD_DIR}/cros_ec_probe"
PS2_STATUS_OUTPUT="${BUILD_DIR}/ps2_status_probe"
KEYBOARD_DEBUG_OUTPUT="${BUILD_DIR}/keyboard_debug_reader"
CXX="${CXX:-g++}"


log()
{
	printf '[build-probe] %s\n' "$*"
}


die()
{
	printf '[build-probe] error: %s\n' "$*" >&2
	exit 1
}


main()
{
	if [[ "$(uname -s)" != "Haiku" ]]; then
		die "this tool must be built on Haiku because it uses Haiku ioctl ABI"
	fi

	command -v "${CXX}" >/dev/null 2>&1 ||
		die "C++ compiler not found: ${CXX}"

	mkdir -p "${BUILD_DIR}"

	log "Building ${CROS_EC_OUTPUT}"
	"${CXX}" -std=c++17 -Wall -Wextra -Wpedantic \
		-I"${REPO_ROOT}" \
		-I"${REPO_ROOT}/src" \
		"${REPO_ROOT}/tools/haiku/cros_ec_probe.cpp" \
		"${REPO_ROOT}/src/common/CrosEcProtocol.cpp" \
		"${REPO_ROOT}/src/common/CrosEcMkbpInput.cpp" \
		-o "${CROS_EC_OUTPUT}"

	log "Probe tool: ${CROS_EC_OUTPUT}"

	log "Building ${PS2_STATUS_OUTPUT}"
	"${CXX}" -std=c++17 -Wall -Wextra -Wpedantic \
		-I"${REPO_ROOT}" \
		-I"${REPO_ROOT}/src" \
		"${REPO_ROOT}/tools/haiku/ps2_status_probe.cpp" \
		-o "${PS2_STATUS_OUTPUT}"

	log "Probe tool: ${PS2_STATUS_OUTPUT}"

	log "Building ${KEYBOARD_DEBUG_OUTPUT}"
	"${CXX}" -std=c++17 -Wall -Wextra -Wpedantic \
		-I"${REPO_ROOT}" \
		-I"${REPO_ROOT}/src" \
		-I"${REPO_ROOT}/third_party/upstream/haiku/headers/private/input" \
		"${REPO_ROOT}/tools/haiku/keyboard_debug_reader.cpp" \
		-o "${KEYBOARD_DEBUG_OUTPUT}"

	log "Probe tool: ${KEYBOARD_DEBUG_OUTPUT}"
}


main "$@"

# end of build_haiku_probe_tool.sh
