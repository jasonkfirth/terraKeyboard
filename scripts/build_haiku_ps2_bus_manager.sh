#!/usr/bin/env bash

#
#     Project: Haiku ChromeOS EC Port
#     --------------------------------
#
#     File: build_haiku_ps2_bus_manager.sh
#
#     Purpose:
#
#         Build Haiku's PS/2 bus manager from the checked-out Haiku source
#         tree and copy the resulting binary to a neutral artifact directory.
#
#     Responsibilities:
#
#         - verify the script is running on Haiku
#         - apply local PS/2 command-wait and keyboard-polling patches when
#           needed
#         - invoke Haiku's jam target for the PS/2 bus manager
#         - copy the linked bus manager to out/haiku-ps2/
#         - record the binary, source and build-host identity beside the artifact
#
#     This file intentionally does NOT contain:
#
#         - installation into the boot path
#         - reboot logic
#         - PS/2 hardware probing
#

set -euo pipefail
IFS=$'\n\t'


SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "${SCRIPT_DIR}/.." && pwd)"

HAIKU_TOP="${HAIKU_TOP:-${REPO_ROOT}/third_party/upstream/haiku}"
TARGET_ARCH="${TARGET_ARCH:-x86_64}"
ARTIFACT_DIR="${ARTIFACT_DIR:-${REPO_ROOT}/out/haiku-ps2}"
ARTIFACT_NAME="${ARTIFACT_NAME:-ps2_terra_keyboard_polling}"
PS2_PATCH_FILE="${PS2_PATCH_FILE:-${REPO_ROOT}/patches/haiku/ps2_polling_command_wait.patch}"
PS2_KEYBOARD_POLL_PATCH_FILE="${PS2_KEYBOARD_POLL_PATCH_FILE:-${REPO_ROOT}/patches/haiku/ps2_keyboard_polling_fallback.patch}"
PS2_UPGRADE_PATCH_FILE="${PS2_UPGRADE_PATCH_FILE:-${REPO_ROOT}/patches/haiku/PS2_legacy_polling_upgrade.patch}"
PS2_BASE_COMMIT="c7bb70de354d1d816785909391e86b349ae5a3b6"
PS2_SOURCE_DIR="src/add-ons/kernel/bus_managers/ps2"


log()
{
	printf '[build-ps2] %s\n' "$*"
}


die()
{
	printf '[build-ps2] error: %s\n' "$*" >&2
	exit 1
}


apply_ps2_patches()
{
	local patch_file
	for patch_file in "${PS2_PATCH_FILE}" "${PS2_KEYBOARD_POLL_PATCH_FILE}" \
		"${PS2_UPGRADE_PATCH_FILE}"; do
		[[ -f "${patch_file}" ]] || die "PS/2 patch file not found: ${patch_file}"
	done

	# Check the complete route in a disposable copy. The clean patches depend
	# on one another; git apply --check with two filenames is not a sequential
	# series check. Never compensate for a mismatch with zero-context matching.
	(
		stage="$(mktemp -d "${TMPDIR:-/tmp}/haiku-PS2-build.XXXXXXXX")"
		trap 'rm -rf -- "${stage}"' EXIT
		mkdir -p "${stage}/${PS2_SOURCE_DIR}"
		cp -p "${HAIKU_TOP}/${PS2_SOURCE_DIR}/ps2_common.cpp" \
			"${HAIKU_TOP}/${PS2_SOURCE_DIR}/ps2_common.h" \
			"${HAIKU_TOP}/${PS2_SOURCE_DIR}/ps2_dev.cpp" \
			"${HAIKU_TOP}/${PS2_SOURCE_DIR}/ps2_keyboard.cpp" \
			"${stage}/${PS2_SOURCE_DIR}/"

		if git -C "${stage}" apply --reverse --check \
			"${PS2_KEYBOARD_POLL_PATCH_FILE}" 2>/dev/null; then
			git -C "${stage}" apply --reverse "${PS2_KEYBOARD_POLL_PATCH_FILE}"
			git -C "${stage}" apply --reverse --check "${PS2_PATCH_FILE}" ||
				die "Partially patched PS/2 sources; inspect before building"
			log "Hardened PS/2 patches already applied"
			return
		fi

		selected_patches=()
		if git -C "${stage}" apply --check --whitespace=error-all \
			"${PS2_UPGRADE_PATCH_FILE}" 2>/dev/null; then
			selected_patches=("${PS2_UPGRADE_PATCH_FILE}")
		else
			git -C "${stage}" apply --check --whitespace=error-all \
				"${PS2_PATCH_FILE}" || die "Unrecognized PS/2 source snapshot"
			git -C "${stage}" apply "${PS2_PATCH_FILE}"
			git -C "${stage}" apply --check --whitespace=error-all \
				"${PS2_KEYBOARD_POLL_PATCH_FILE}" || die "Keyboard patch preflight failed"
			selected_patches=("${PS2_PATCH_FILE}" "${PS2_KEYBOARD_POLL_PATCH_FILE}")
		fi

		for patch_file in "${selected_patches[@]}"; do
			log "Applying PS/2 patch ${patch_file}"
			git -C "${HAIKU_TOP}" apply --check --whitespace=error-all "${patch_file}"
			git -C "${HAIKU_TOP}" apply "${patch_file}"
		done
	)
}


file_sha256()
{
	local digest
	digest="$(sha256sum -- "$1")"
	printf '%s' "${digest%% *}"
}


print_file_hash()
{
	local digest
	digest="$(file_sha256 "$2")"
	[[ "${digest}" =~ ^[[:xdigit:]]{64}$ ]] || die "Invalid SHA-256 for $2"
	printf '%s=%s\n' "$1" "${digest}"
}


write_build_info()
{
	local artifact source_commit source_file source_key receipt
	artifact="$1"
	source_commit="$(git -C "${HAIKU_TOP}" rev-parse --verify HEAD 2>/dev/null || true)"
	[[ -n "${source_commit}" ]] || source_commit="unknown"
	receipt="$(mktemp "${artifact}.build-info.XXXXXXXX")"

	# Plain data, not a shell script. 'patch_base_commit' identifies this patch
	# series, not the provenance of an unversioned source directory. Record that
	# distinction so an installer can reject an unknown or mismatched build.
	{
		printf 'format=haiku-ps2-build-info-v1\n'
		print_file_hash artifact_sha256 "${artifact}"
		printf 'target_arch=%s\n' "${TARGET_ARCH}"
		printf 'build_machine=%s\n' "$(uname -m)"
		printf 'build_kernel_release=%s\n' "$(uname -r)"
		printf 'build_kernel_version=%s\n' "$(uname -v)"
		printf 'built_utc=%s\n' "$(date -u '+%Y-%m-%dT%H:%M:%SZ')"
		printf 'patch_base_commit=%s\n' "${PS2_BASE_COMMIT}"
		printf 'source_commit=%s\n' "${source_commit}"
		for source_file in ps2_common.cpp ps2_common.h ps2_dev.cpp ps2_keyboard.cpp; do
			source_key="${source_file//./_}"
			print_file_hash "source_${source_key}_sha256" \
				"${HAIKU_TOP}/${PS2_SOURCE_DIR}/${source_file}"
		done
		print_file_hash command_patch_sha256 "${PS2_PATCH_FILE}"
		print_file_hash keyboard_patch_sha256 "${PS2_KEYBOARD_POLL_PATCH_FILE}"
		print_file_hash legacy_upgrade_patch_sha256 "${PS2_UPGRADE_PATCH_FILE}"
	} > "${receipt}"
	mv -f -- "${receipt}" "${artifact}.build-info"
}


main()
{
	if [[ "$(uname -s)" != "Haiku" ]]; then
		die "this tool must be run on Haiku because it builds a Haiku kernel add-on"
	fi

	if [[ ! -d "${HAIKU_TOP}" ]]; then
		die "Haiku source tree not found: ${HAIKU_TOP}"
	fi

	command -v jam >/dev/null 2>&1 ||
		die "jam was not found in PATH"
	command -v git >/dev/null 2>&1 || die "git was not found in PATH"
	command -v sha256sum >/dev/null 2>&1 || die "sha256sum was not found in PATH"
	[[ "${TARGET_ARCH}" == "x86_64" && "$(uname -m)" == "x86_64" ]] ||
		die "The Terra PS/2 artifact requires a native x86_64 build"

	apply_ps2_patches

	log "Building ps2 bus manager"
	(
		cd "${HAIKU_TOP}"
		# This script accepts an absolute source path, but Jam's HAIKU_TOP is
		# a relative-path build variable. Do not leak the shell setting into Jam.
		unset HAIKU_TOP
		jam -q ps2
	)

	local built_ps2
	built_ps2="${HAIKU_TOP}/generated/objects/haiku/${TARGET_ARCH}/release"
	built_ps2="${built_ps2}/add-ons/kernel/bus_managers/ps2/ps2"

	if [[ ! -x "${built_ps2}" ]]; then
		die "ps2 bus manager was not produced: ${built_ps2}"
	fi

	mkdir -p "${ARTIFACT_DIR}"
	cp -f "${built_ps2}" "${ARTIFACT_DIR}/${ARTIFACT_NAME}"
	chmod 0755 "${ARTIFACT_DIR}/${ARTIFACT_NAME}"
	write_build_info "${ARTIFACT_DIR}/${ARTIFACT_NAME}"

	log "Artifact: ${ARTIFACT_DIR}/${ARTIFACT_NAME}"
	log "Build info: ${ARTIFACT_DIR}/${ARTIFACT_NAME}.build-info"
}


main "$@"

# end of build_haiku_ps2_bus_manager.sh
