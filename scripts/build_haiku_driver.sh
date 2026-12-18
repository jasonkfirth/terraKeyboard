#!/usr/bin/env bash

#
#     Project: Haiku ChromeOS EC Port
#     --------------------------------
#
#     File: build_haiku_driver.sh
#
#     Purpose:
#
#         Stage the ChromeOS EC keyboard driver into a Haiku tree and ask
#         Haiku's own build system to build that driver target.
#
#     Responsibilities:
#
#         - prepare the Haiku tree with the staged driver sources
#         - optionally run Haiku's configure step for cross-tools
#         - locate a usable jam binary
#         - repair stale Haiku build-package extraction when needed
#         - remove stale source-root object files from interrupted builds
#         - invoke jam for the `cros_ec_keyboard` target
#         - copy the linked driver to an artifact directory
#
#     This file intentionally does NOT contain:
#
#         - package installation
#         - hardware probing
#         - runtime driver deployment onto a Haiku system
#

set -euo pipefail
IFS=$'\n\t'


# --------------------------------------------------------------------------- #
# Configuration                                                               #
# --------------------------------------------------------------------------- #

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "${SCRIPT_DIR}/.." && pwd)"

HAIKU_TOP="${HAIKU_TOP:-${REPO_ROOT}/third_party/upstream/haiku}"
BUILDTOOLS_TOP="${BUILDTOOLS_TOP:-${REPO_ROOT}/third_party/upstream/buildtools}"
TARGET_ARCH="${TARGET_ARCH:-x86_64}"
ARTIFACT_DIR="${ARTIFACT_DIR:-${REPO_ROOT}/out/haiku-driver}"

DO_CONFIGURE=0


# --------------------------------------------------------------------------- #
# Logging                                                                     #
# --------------------------------------------------------------------------- #

log()
{
	printf '[build-haiku] %s\n' "$*"
}


die()
{
	printf '[build-haiku] error: %s\n' "$*" >&2
	exit 1
}


# --------------------------------------------------------------------------- #
# Utility helpers                                                             #
# --------------------------------------------------------------------------- #

require_command()
{
	command -v "$1" >/dev/null 2>&1 || die "required command not found: $1"
}


check_zstd_dependency()
{
	if [[ "${HAIKU_DISABLE_ZSTD:-}" == "1" ]]; then
		return 0
	fi

	if [[ -f /usr/include/zstd.h ]] || [[ -f /usr/local/include/zstd.h ]]; then
		return 0
	fi

	if command -v pkg-config >/dev/null 2>&1 && pkg-config --exists --silence-errors libzstd; then
		return 0
	fi

	if command -v dpkg-query >/dev/null 2>&1 && \
		dpkg-query -W -f='${Status}\n' libzstd-dev 2>/dev/null | \
		grep -q 'install ok installed'; then
		return 0
	fi

	die "Missing zstd development package (libzstd-dev).
Install it first:
  sudo apt-get update && sudo apt-get install -y libzstd-dev
or for Haiku hosts:
  pkgman install -y devel:libzstd

The project's bootstrap script also installs this dependency when run without
--skip-install:
  ./scripts/bootstrap_build.sh"
}


repair_kernel_toolchain_package_if_needed()
{
	local package_base
	local package_dir
	local develop_lib_dir

	package_base="${HAIKU_TOP}/generated/build_packages"
	package_dir="$(ls -d "${package_base}"/gcc_syslibs_devel-*-"${TARGET_ARCH}" 2>/dev/null | head -n 1 || true)"
	if [[ -z "${package_dir}" ]]; then
		return
	fi

	develop_lib_dir="${package_dir}/develop/lib"
	if [[ -L "${develop_lib_dir}/libsupc++-kernel.a" \
		|| -L "${develop_lib_dir}/libgcc-kernel.a" \
		|| ! -f "${develop_lib_dir}/libsupc++-kernel.a" \
		|| ! -f "${develop_lib_dir}/libgcc-kernel.a" ]]; then
		log "Removing stale gcc_syslibs_devel extraction so Haiku can rebuild it"
		rm -rf "${package_dir}"
	fi
}


clean_source_root_build_leftovers()
{
	local found
	local leftover

	found=0
	while IFS= read -r -d '' leftover; do
		if [[ "${found}" -eq 0 ]]; then
			log "Removing stale source-root Haiku build leftovers"
			found=1
		fi

		rm -f -- "${leftover}"
	done < <(
		find "${HAIKU_TOP}" -maxdepth 1 -type f \
			\( -name '*.o' \
			-o -name '*.so' \
			-o -name 'cros_ec_keyboard' \
			-o -name 'cros_ec_keyboard_probe' \
			-o -name 'kernel_x86_64' \
			-o -name 'kernel.so' \
			-o -name 'linkhack.so' \) \
			-print0
	)
}


copy_driver_artifact()
{
	local candidate
	local driver_path
	local generated_driver_path
	local target_name

	target_name="$1"
	generated_driver_path="${HAIKU_TOP}/generated/objects/haiku/${TARGET_ARCH}/release"
	generated_driver_path="${generated_driver_path}/add-ons/kernel/drivers/input/cros_ec_keyboard/${target_name}"
	driver_path=""
	for candidate in \
		"${HAIKU_TOP}/${target_name}" \
		"${generated_driver_path}"; do
		if [[ -x "${candidate}" ]]; then
			driver_path="${candidate}"
			break
		fi
	done

	if [[ ! -x "${driver_path}" ]]; then
		die "driver binary was not produced at a known Haiku build path"
	fi

	mkdir -p "${ARTIFACT_DIR}"
	cp -f "${driver_path}" "${ARTIFACT_DIR}/${target_name}"
	chmod 0755 "${ARTIFACT_DIR}/${target_name}"
	log "Driver artifact: ${ARTIFACT_DIR}/${target_name}"
}


usage()
{
	cat <<'EOF'
Usage:
  scripts/build_haiku_driver.sh [--configure]

Options:
  --configure
      Run Haiku's configure script for the selected target architecture before
      invoking jam.
EOF
}


parse_arguments()
{
	while [[ $# -gt 0 ]]; do
		case "$1" in
			--configure)
				DO_CONFIGURE=1
				;;
			--help)
				usage
				exit 0
				;;
			*)
				die "unknown argument: $1"
				;;
		esac
		shift
	done
}


find_jam()
{
	if command -v jam >/dev/null 2>&1; then
		command -v jam
		return 0
	fi

	local candidate
	candidate="$(
		find "${BUILDTOOLS_TOP}/jam" "${HAIKU_TOP}" \
			-type f \( -name 'jam' -o -name 'jam.exe' -o -name 'jam0' -o -name 'jam0.exe' \) \
			2>/dev/null | head -n 1 || true
	)"

	if [[ -n "${candidate}" ]]; then
		printf '%s\n' "${candidate}"
		return 0
	fi

	return 1
}


configure_haiku_tree()
{
	if [[ ! -x "${HAIKU_TOP}/configure" ]]; then
		die "missing Haiku configure script: ${HAIKU_TOP}/configure"
	fi

	if [[ ! -d "${BUILDTOOLS_TOP}" ]]; then
		die "missing buildtools tree: ${BUILDTOOLS_TOP}"
	fi

	log "Running Haiku configure for ${TARGET_ARCH}"
	(
		cd "${HAIKU_TOP}"
		./configure --cross-tools-source "${BUILDTOOLS_TOP}" --build-cross-tools "${TARGET_ARCH}"
	)
}


# --------------------------------------------------------------------------- #
# Main                                                                        #
# --------------------------------------------------------------------------- #

main()
{
	parse_arguments "$@"

	if [[ ! -d "${HAIKU_TOP}" ]]; then
		die "Haiku source tree not found: ${HAIKU_TOP}"
	fi

	"${REPO_ROOT}/scripts/prepare_haiku_tree.sh"

	if [[ "${DO_CONFIGURE}" -eq 1 ]]; then
		configure_haiku_tree
	fi

	local jam_binary
	jam_binary="$(find_jam)" || die "could not locate a jam binary"

	check_zstd_dependency
	repair_kernel_toolchain_package_if_needed
	clean_source_root_build_leftovers

	log "Building cros_ec_keyboard and cros_ec_keyboard_probe with ${jam_binary}"
	export PATH="${HAIKU_TOP}:${HAIKU_TOP}/generated/objects/linux/${TARGET_ARCH}/common/tools/rc:${HAIKU_TOP}/generated/objects/linux/${TARGET_ARCH}/common/tools:${PATH}"
	(
		cd "${HAIKU_TOP}"
		[[ -x "${jam_binary}" ]] || die "jam binary is not executable: ${jam_binary}"
		"${jam_binary}" -q cros_ec_keyboard cros_ec_keyboard_probe
	)

	copy_driver_artifact cros_ec_keyboard
	copy_driver_artifact cros_ec_keyboard_probe
}


main "$@"

# end of build_haiku_driver.sh
