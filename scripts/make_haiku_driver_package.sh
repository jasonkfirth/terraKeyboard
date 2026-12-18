#!/usr/bin/env bash

#
#     Project: Haiku ChromeOS EC Port
#     --------------------------------
#
#     File: make_haiku_driver_package.sh
#
#     Purpose:
#
#         Create a distributable Haiku package for the ChromeOS EC keyboard
#         driver after the driver has been built.
#
#     Responsibilities:
#
#         - stage the kernel driver in Haiku's packaged driver layout
#         - publish the matching input keyboard driver symlink
#         - optionally include the diagnostic probe utility
#         - generate the package metadata consumed by Haiku packagefs
#         - invoke Haiku's package tool to create an .hpkg archive
#
#     This file intentionally does NOT contain:
#
#         - driver compilation
#         - package repository generation
#         - runtime installation or reboot logic
#

set -euo pipefail
IFS=$'\n\t'


# --------------------------------------------------------------------------- #
# Configuration                                                               #
# --------------------------------------------------------------------------- #

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "${SCRIPT_DIR}/.." && pwd)"

PACKAGE_NAME="${PACKAGE_NAME:-haiku_cros_ec_keyboard}"
PACKAGE_VERSION="${PACKAGE_VERSION:-0.1.0-1}"
TARGET_ARCH="${TARGET_ARCH:-x86_64}"
PACKAGE_SUMMARY="${PACKAGE_SUMMARY:-ChromeOS EC keyboard driver for Haiku}"
PACKAGE_LICENSE="${PACKAGE_LICENSE:-MIT}"
PACKAGE_VENDOR="${PACKAGE_VENDOR:-Haiku ChromeOS EC Port}"
PACKAGE_PACKAGER="${PACKAGE_PACKAGER:-Haiku ChromeOS EC Port contributors}"
HAIKU_REQUIREMENT="${HAIKU_REQUIREMENT:-haiku >= R1~beta5}"

DRIVER_SOURCE="${DRIVER_SOURCE:-${REPO_ROOT}/out/haiku-driver/cros_ec_keyboard}"
PROBE_SOURCE="${PROBE_SOURCE:-${REPO_ROOT}/build/haiku-tools/cros_ec_probe}"
INCLUDE_PROBE=auto

PACKAGE_DIR="${PACKAGE_DIR:-${REPO_ROOT}/out/haiku-package}"
OUTPUT_PACKAGE_WAS_SET=0

if [[ -n "${OUTPUT_PACKAGE:-}" ]]; then
	OUTPUT_PACKAGE_WAS_SET=1
else
	OUTPUT_PACKAGE="${REPO_ROOT}/out/${PACKAGE_NAME}-${PACKAGE_VERSION}-${TARGET_ARCH}.hpkg"
fi


# --------------------------------------------------------------------------- #
# Logging                                                                     #
# --------------------------------------------------------------------------- #

log()
{
	printf '[package-cros-ec] %s\n' "$*"
}


die()
{
	printf '[package-cros-ec] error: %s\n' "$*" >&2
	exit 1
}


# --------------------------------------------------------------------------- #
# Argument parsing                                                            #
# --------------------------------------------------------------------------- #

usage()
{
	cat <<'EOF'
Usage:
  scripts/make_haiku_driver_package.sh [options]

Options:
  --driver FILE
      Driver binary to package. Defaults to out/haiku-driver/cros_ec_keyboard.

  --probe FILE
      Probe utility to include. Defaults to build/haiku-tools/cros_ec_probe
      when that file exists.

  --without-probe
      Package only the kernel driver.

  --version VERSION
      Package version. Defaults to 0.1.0-1.

  --arch ARCH
      Package architecture. Defaults to x86_64.

  --output FILE
      Output .hpkg path.

Environment:
  PACKAGE_NAME, PACKAGE_VERSION, TARGET_ARCH, PACKAGE_LICENSE,
  PACKAGE_VENDOR, PACKAGE_PACKAGER, HAIKU_REQUIREMENT
EOF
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
				INCLUDE_PROBE=1
				shift 2
				;;
			--without-probe)
				INCLUDE_PROBE=0
				shift
				;;
			--version)
				[[ $# -ge 2 ]] ||
					die "--version requires a version argument"
				PACKAGE_VERSION="$2"
				if [[ "${OUTPUT_PACKAGE_WAS_SET}" -eq 0 ]]; then
					OUTPUT_PACKAGE="${REPO_ROOT}/out/${PACKAGE_NAME}-${PACKAGE_VERSION}-${TARGET_ARCH}.hpkg"
				fi
				shift 2
				;;
			--arch)
				[[ $# -ge 2 ]] ||
					die "--arch requires an architecture argument"
				TARGET_ARCH="$2"
				if [[ "${OUTPUT_PACKAGE_WAS_SET}" -eq 0 ]]; then
					OUTPUT_PACKAGE="${REPO_ROOT}/out/${PACKAGE_NAME}-${PACKAGE_VERSION}-${TARGET_ARCH}.hpkg"
				fi
				shift 2
				;;
			--output)
				[[ $# -ge 2 ]] ||
					die "--output requires a file argument"
				OUTPUT_PACKAGE="$2"
				OUTPUT_PACKAGE_WAS_SET=1
				shift 2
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


# --------------------------------------------------------------------------- #
# Package staging                                                             #
# --------------------------------------------------------------------------- #

have_command()
{
	command -v "$1" >/dev/null 2>&1
}


should_include_probe()
{
	case "${INCLUDE_PROBE}" in
		0)
			return 1
			;;
		1)
			[[ -f "${PROBE_SOURCE}" ]] ||
				die "probe binary not found: ${PROBE_SOURCE}"
			return 0
			;;
		auto)
			[[ -f "${PROBE_SOURCE}" ]]
			return
			;;
		*)
			die "invalid INCLUDE_PROBE value: ${INCLUDE_PROBE}"
			;;
	esac
}


stage_package_files()
{
	local system_root

	[[ -f "${DRIVER_SOURCE}" ]] ||
		die "driver binary not found: ${DRIVER_SOURCE}"

	system_root="${PACKAGE_DIR}/system"
	rm -rf "${PACKAGE_DIR}"
	mkdir -p \
		"${system_root}/add-ons/kernel/drivers/bin" \
		"${system_root}/add-ons/kernel/drivers/dev/input/keyboard/cros_ec"

	cp "${DRIVER_SOURCE}" \
		"${system_root}/add-ons/kernel/drivers/bin/cros_ec_keyboard"
	chmod 0755 "${system_root}/add-ons/kernel/drivers/bin/cros_ec_keyboard"

	(
		cd "${system_root}/add-ons/kernel/drivers/dev/input/keyboard/cros_ec"
		ln -s "../../../../bin/cros_ec_keyboard" "0"
	)

	if should_include_probe; then
		mkdir -p "${system_root}/bin"
		cp "${PROBE_SOURCE}" "${system_root}/bin/cros_ec_probe"
		chmod 0755 "${system_root}/bin/cros_ec_probe"
	fi
}


write_package_info()
{
	local info_path
	local probe_provides
	local provides_version

	info_path="${PACKAGE_DIR}/.PackageInfo"
	probe_provides=""
	provides_version="${PACKAGE_VERSION%%-*}"

	if should_include_probe; then
		probe_provides=$'\n\tcmd:cros_ec_probe = '"${provides_version}"
	fi

	cat > "${info_path}" <<EOF
name			${PACKAGE_NAME}
version			${PACKAGE_VERSION}
architecture	${TARGET_ARCH}
summary			"${PACKAGE_SUMMARY}"
description		"Installs the ChromeOS EC keyboard driver for Haiku.

This package is intended for tested x86_64 Chromebook hardware that exposes
the ChromeOS EC through the LPC transport path. The driver publishes
/dev/input/keyboard/cros_ec/0 through Haiku's normal keyboard input driver
layout."

packager		"${PACKAGE_PACKAGER}"
vendor			"${PACKAGE_VENDOR}"

copyrights		"2026 Haiku ChromeOS EC Port contributors"
licenses		"${PACKAGE_LICENSE}"

provides {
	${PACKAGE_NAME} = ${provides_version}${probe_provides}
}

requires {
	${HAIKU_REQUIREMENT}
}
EOF
}


create_package()
{
	mkdir -p "$(dirname -- "${OUTPUT_PACKAGE}")"
	rm -f "${OUTPUT_PACKAGE}"

	log "Creating ${OUTPUT_PACKAGE}"
	package create -C "${PACKAGE_DIR}/system" \
		-i "${PACKAGE_DIR}/.PackageInfo" \
		"${OUTPUT_PACKAGE}"
}


# --------------------------------------------------------------------------- #
# Main                                                                        #
# --------------------------------------------------------------------------- #

main()
{
	parse_arguments "$@"

	have_command package ||
		die "Haiku package tool not found: package"

	stage_package_files
	write_package_info
	create_package

	log "Package artifact: ${OUTPUT_PACKAGE}"
}


main "$@"

# end of make_haiku_driver_package.sh
