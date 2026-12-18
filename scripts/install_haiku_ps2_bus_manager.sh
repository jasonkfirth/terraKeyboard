#!/usr/bin/env bash

#
#     Project: Haiku Terra PS/2 Keyboard Bring-Up
#     -------------------------------------------
#
#     File: install_haiku_ps2_bus_manager.sh
#
#     Purpose:
#
#         Install a tested PS/2 bus-manager override on a Haiku system without
#         replacing packaged system files.
#
#     Responsibilities:
#
#         - copy the patched PS/2 bus manager to the non-packaged override path
#         - back up an existing local override before replacing it
#         - keep the operation reversible
#         - sync the filesystem after installation
#
#     This file intentionally does NOT contain:
#
#         - package installation
#         - automatic reboot logic
#         - PS/2 controller probing
#

set -euo pipefail
IFS=$'\n\t'


SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "${SCRIPT_DIR}/.." && pwd)"

PS2_SOURCE="${PS2_SOURCE:-${REPO_ROOT}/out/haiku-ps2/ps2_terra_keyboard_polling}"
DRY_RUN=0

PS2_TARGET_DIR="/boot/home/config/non-packaged/add-ons/kernel/bus_managers"
PS2_TARGET="${PS2_TARGET_DIR}/ps2"
PS2_BASE_COMMIT="c7bb70de354d1d816785909391e86b349ae5a3b6"
EXPECTED_SHA256=""


log()
{
	printf '[install-ps2] %s\n' "$*"
}


die()
{
	printf '[install-ps2] error: %s\n' "$*" >&2
	exit 1
}


usage()
{
	cat <<'EOF'
Usage:
  scripts/install_haiku_ps2_bus_manager.sh [--ps2 FILE] [--dry-run]

Installs into:
  /boot/home/config/non-packaged/add-ons/kernel/bus_managers/ps2

After installation, reboot Haiku and test the built-in keyboard.
EOF
}


run()
{
	if [[ "${DRY_RUN}" -eq 1 ]]; then
		printf '[install-ps2] dry-run:'
		printf ' %q' "$@"
		printf '\n'
		return
	fi

	"$@"
}


read_build_field()
{
	# Build receipts are data. Never source one as shell code. Reject duplicate
	# keys so validation cannot depend on which parser reads the receipt.
	awk -v key="$1" '
		index($0, key "=") == 1 { count++; value = substr($0, length(key) + 2) }
		END { if (count != 1) exit 1; print value }
	' "${PS2_SOURCE}.build-info"
}


validate_artifact()
{
	local digest elf_header patch_name receipt_key
	[[ "$(uname -m)" == "x86_64" ]] || die "Terra requires x86_64 Haiku"
	[[ -f "${PS2_SOURCE}.build-info" ]] ||
		die "Missing build receipt; rebuild this revision on matching Beta 6 sources"
	command -v sha256sum >/dev/null 2>&1 || die "sha256sum was not found"
	[[ "$(read_build_field format)" == "haiku-ps2-build-info-v1" ]] ||
		die "Unrecognized build receipt"
	[[ "$(read_build_field target_arch)" == "x86_64" &&
		"$(read_build_field build_machine)" == "x86_64" ]] ||
		die "Artifact architecture does not match Terra"
	[[ "$(read_build_field source_commit)" == "${PS2_BASE_COMMIT}" &&
		"$(read_build_field patch_base_commit)" == "${PS2_BASE_COMMIT}" ]] ||
		die "Artifact was not built from the pinned Beta 6 source revision"
	[[ "$(read_build_field build_kernel_release)" == "$(uname -r)" &&
		"$(read_build_field build_kernel_version)" == "$(uname -v)" ]] ||
		die "Build kernel and running kernel differ; rebuild for this kernel"
	EXPECTED_SHA256="$(read_build_field artifact_sha256)"
	[[ "${EXPECTED_SHA256}" =~ ^[[:xdigit:]]{64}$ ]] || die "Invalid artifact hash"
	digest="$(sha256sum -- "${PS2_SOURCE}")"
	[[ "${digest%% *}" == "${EXPECTED_SHA256}" ]] ||
		die "Artifact hash does not match its build receipt"
	# Reject host binaries and relocatable .o files. Haiku's linked x86_64
	# kernel add-ons are little-endian ELF64 shared objects (ET_DYN, EM_X86_64).
	elf_header="$(od -An -tx1 -N20 -- "${PS2_SOURCE}" | tr -d ' \n')"
	[[ "${elf_header:0:14}" == "7f454c46020101" &&
		"${elf_header:32:8}" == "03003e00" ]] ||
		die "Artifact is not a linked x86_64 ELF module"
	for patch_name in ps2_polling_command_wait.patch ps2_keyboard_polling_fallback.patch; do
		case "${patch_name}" in
			ps2_polling_command_wait.patch) receipt_key=command_patch_sha256 ;;
			ps2_keyboard_polling_fallback.patch) receipt_key=keyboard_patch_sha256 ;;
		esac
		digest="$(sha256sum -- "${REPO_ROOT}/patches/haiku/${patch_name}")"
		[[ "${digest%% *}" == "$(read_build_field "${receipt_key}")" ]] ||
			die "Artifact was built with different PS/2 patches; rebuild this revision"
	done
	[[ ! -d "${PS2_TARGET}" ]] || die "Override path is a directory"
}


install_override()
{
	if [[ "${DRY_RUN}" -eq 1 ]]; then
		log "Would stage ${PS2_SOURCE} in ${PS2_TARGET_DIR}"
		log "Would copy any existing override to a unique backup, then rename the staged file"
		return
	fi

	(
		# Keep the active override intact until the complete replacement and
		# its backup exist. The final rename stays on the same filesystem.
		stage="$(mktemp "${PS2_TARGET_DIR}/.ps2-install.XXXXXXXX")"
		trap 'rm -f -- "${stage}"' EXIT
		cp -- "${PS2_SOURCE}" "${stage}"
		chmod 0555 "${stage}"
		stage_digest="$(sha256sum -- "${stage}")"
		[[ "${stage_digest%% *}" == "${EXPECTED_SHA256}" ]] ||
			die "Staged artifact changed during installation"

		if [[ -e "${PS2_TARGET}" || -L "${PS2_TARGET}" ]]; then
			backup_dir="$(mktemp -d "${PS2_TARGET_DIR}/ps2.backup-$(date +%Y%m%d-%H%M%S)-XXXXXXXX")"
			cp -pP -- "${PS2_TARGET}" "${backup_dir}/ps2"
			log "Previous override: ${backup_dir}/ps2"
		fi
		sync
		mv -f -- "${stage}" "${PS2_TARGET}"
	)
}


parse_arguments()
{
	while [[ $# -gt 0 ]]; do
		case "$1" in
			--ps2)
				[[ $# -ge 2 ]] ||
					die "--ps2 requires a file argument"
				PS2_SOURCE="$2"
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

	[[ -f "${PS2_SOURCE}" ]] ||
		die "PS/2 bus manager artifact not found: ${PS2_SOURCE}"
	validate_artifact

	log "Installing PS/2 bus manager from ${PS2_SOURCE}"
	run mkdir -p "${PS2_TARGET_DIR}"
	install_override
	run sync

	if [[ "${DRY_RUN}" -eq 1 ]]; then
		log "Validation passed; dry run made no changes"
	else
		log "Installed local PS/2 bus manager override"
		log "Reboot Haiku to load it"
	fi
}


main "$@"

# end of install_haiku_ps2_bus_manager.sh
