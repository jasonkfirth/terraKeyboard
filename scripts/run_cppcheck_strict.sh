#!/usr/bin/env bash

#
#     Project: Haiku ChromeOS EC Port
#     --------------------------------
#
#     File: run_cppcheck_strict.sh
#
#     Purpose:
#
#         Run a strict Cppcheck pass over the C++ translation units for the
#         portable EC code, Haiku-facing driver code, host tests, diagnostic
#         tools, and the patched Haiku PS/2 bus manager files.
#
#     Responsibilities:
#
#         - find a usable Cppcheck executable
#         - build the source-file list used by the analysis pass
#         - run Cppcheck with exhaustive and inconclusive checks enabled
#         - keep host-analysis-only suppressions explicit and narrow
#
#     This file intentionally does NOT contain:
#
#         - compiler builds
#         - Haiku package generation
#         - any live hardware probing
#

set -euo pipefail
IFS=$'\n\t'


# --------------------------------------------------------------------------- #
# Configuration                                                               #
# --------------------------------------------------------------------------- #

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "${SCRIPT_DIR}/.." && pwd)"
# Use a different directory for each concurrent run. Relative overrides are
# resolved against the caller's working directory before changing to the repo.
BUILD_DIR="${CPPCHECK_BUILD_DIR:-${BUILD_DIR:-${REPO_ROOT}/build/lint}}"
# Point this at a patched module checkout to analyze the sources being built.
# Relative overrides are resolved against the caller's working directory.
DEFAULT_PS2_SOURCE_DIR="${REPO_ROOT}/third_party/upstream/haiku/src/add-ons/kernel/bus_managers/ps2"
PS2_SOURCE_DIR="${PS2_SOURCE_DIR:-${DEFAULT_PS2_SOURCE_DIR}}"

CPPCHECK="${CPPCHECK:-}"

SOURCE_ROOTS=(
	"haiku_overlay"
	"src"
	"tests"
	"tools"
)

INCLUDE_DIRS=(
	"src"
	"src/common"
	"src/haiku/shared"
	"tests"
	"tests/host"
	"haiku_overlay/src/add-ons/kernel/drivers/input/cros_ec_keyboard"
	"third_party/upstream/haiku/build/config_headers"
	"third_party/upstream/haiku/headers/os"
	"third_party/upstream/haiku/headers/os/drivers"
	"third_party/upstream/haiku/headers/private/kernel"
	"third_party/upstream/haiku/headers/private/shared"
	"third_party/upstream/haiku/headers/private/input"
	"third_party/upstream/haiku/headers/private/system"
)


# --------------------------------------------------------------------------- #
# Logging                                                                     #
# --------------------------------------------------------------------------- #

log()
{
	printf '[cppcheck] %s\n' "$*"
}


die()
{
	printf '[cppcheck] error: %s\n' "$*" >&2
	exit 1
}


# --------------------------------------------------------------------------- #
# Tool detection                                                              #
# --------------------------------------------------------------------------- #

resolve_cppcheck()
{
	local executable
	local executable_dir

	executable="$(type -P -- "$1")" || return 1
	[[ -f "${executable}" && -x "${executable}" ]] || return 1
	executable_dir="$(cd -- "$(dirname -- "${executable}")" && pwd)" || return 1
	printf '%s/%s\n' "${executable_dir}" "$(basename -- "${executable}")"
}


select_cppcheck()
{
	local candidate

	if [[ -n "${CPPCHECK}" ]]; then
		if candidate="$(resolve_cppcheck "${CPPCHECK}")"; then
			CPPCHECK="${candidate}"
			return
		fi

		die "requested Cppcheck executable was not found: ${CPPCHECK}"
	fi

	for candidate in cppcheck /ucrt64/bin/cppcheck /mingw64/bin/cppcheck \
		/clang64/bin/cppcheck /c/msys64/ucrt64/bin/cppcheck; do
		if CPPCHECK="$(resolve_cppcheck "${candidate}")"; then
			return
		fi
	done

	die "Cppcheck was not found; install mingw-w64-ucrt-x86_64-cppcheck or set CPPCHECK"
}


# --------------------------------------------------------------------------- #
# Source list                                                                 #
# --------------------------------------------------------------------------- #

select_ps2_sources()
{
	[[ -d "${PS2_SOURCE_DIR}" ]] || die "missing PS/2 source directory: ${PS2_SOURCE_DIR}"
	PS2_SOURCE_DIR="$(cd -- "${PS2_SOURCE_DIR}" && pwd -P)"
	# MSYS converts command arguments for native Windows tools, but not paths
	# stored inside --file-list. Use an absolute Windows path there and for the
	# matching include directory; quoted array entries preserve embedded spaces.
	case "${OSTYPE}" in
		msys*|cygwin*) PS2_SOURCE_DIR="$(cygpath -am -- "${PS2_SOURCE_DIR}")" ;;
	esac
	EXTRA_SOURCES=(
		"${PS2_SOURCE_DIR}/ps2_common.cpp"
		"${PS2_SOURCE_DIR}/ps2_dev.cpp"
		"${PS2_SOURCE_DIR}/ps2_keyboard.cpp"
	)
}


prepare_build_dir()
{
	mkdir -p "${BUILD_DIR}"
	BUILD_DIR="$(cd -- "${BUILD_DIR}" && pwd)"
	FILE_LIST="${BUILD_DIR}/cppcheck-files.txt"
	LOG_FILE="${BUILD_DIR}/cppcheck-strict.log"
	PROGRESS_LOG_FILE="${BUILD_DIR}/cppcheck-progress.log"
	TOOL_LOG_FILE="${BUILD_DIR}/cppcheck-tool.log"
	: > "${FILE_LIST}"
	: > "${LOG_FILE}"
	: > "${PROGRESS_LOG_FILE}"
	: > "${TOOL_LOG_FILE}"
}


write_source_file_list()
{
	local root
	local source

	for root in "${SOURCE_ROOTS[@]}"; do
		[[ -d "${root}" ]] || die "missing source directory: ${root}"
		# Driver and transport simulators use incompatible host API shims and
		# are checked by their own harnesses. PS2PollingTests.cpp is included
		# by a generated PS/2 fixture, not compiled as a standalone native unit.
		# Keep those configurations out of this native whole-program pass.
		find "${root}" \( -path 'tests/driver' -o -path 'tests/transport' \
			-o -path 'tests/PS2PollingTests.cpp' \) -prune -o \
			-type f -name '*.cpp' -print >> "${FILE_LIST}"
	done

	for source in "${EXTRA_SOURCES[@]}"; do
		[[ -f "${source}" ]] || die "missing required source: ${source}"
		printf '%s\n' "${source}" >> "${FILE_LIST}"
	done

	LC_ALL=C sort -u -o "${FILE_LIST}" "${FILE_LIST}"

	if [[ ! -s "${FILE_LIST}" ]]; then
		die "no source files found"
	fi
}


# --------------------------------------------------------------------------- #
# Analysis                                                                    #
# --------------------------------------------------------------------------- #

run_cppcheck()
{
	local args
	local include_dir
	local status

	args=(
		--enable=all
		--inconclusive
		--check-level=exhaustive
		--std=c++17
		--language=c++
		--platform=unix64
		--inline-suppr
		--force
		--error-exitcode=1
		--template=gcc
		"--relative-paths=${REPO_ROOT}"
		-D__x86_64__
		-UCROS_EC_DRIVER_TEST
		-DB_PRIx32=
		-DB_PRId32=
		-DB_PRId64=
		--suppress=missingIncludeSystem
		'--suppress=constParameterCallback:src/haiku/kernel/CrosEcDriverSkeleton.cpp'
		'--suppress=uninitMemberVarNoCtor:haiku_overlay/src/add-ons/kernel/drivers/input/cros_ec_keyboard/CrosEcKeyboardDriver.cpp'
		--suppress=checkersReport
		"--file-list=${FILE_LIST}"
	)

	#
	# A host checkout lacks the installed Haiku system and generated headers.
	# Ignore unavailable angle-bracket includes, but keep missing quoted project
	# includes visible. The callback exception above retains Haiku's device_hooks
	# signature. checkersReport is an informational checker-count summary.
	# No diagnostic category is suppressed across the upstream headers.
	#
	# DriverState has one instance, sDriverState, whose explicit aggregate
	# initializer supplies every member, including the condition-variable
	# pointers and queue objects. Cppcheck 2.21 reports the declarations as
	# uninitMemberVarNoCtor despite that initializer. Suppress only that ID in
	# that translation unit; actual uninitialized-use diagnostics stay enabled.
	#
	# The B_PRI* macros are normally string fragments used inside Haiku
	# printf format strings. Cppcheck's command-line macro handling drops
	# the string-literal quotes on this host, so defining them as empty
	# keeps the adjacent C string literals valid without suppressing
	# unknown-macro diagnostics globally.
	#

	# Patch snapshots can contain just the changed module files. Resolve their
	# headers first, then use the bundled module for unchanged dependencies such
	# as ps2_service.h. The fallback never adds vendor translation units.
	args+=("-I${PS2_SOURCE_DIR}")
	for include_dir in "${INCLUDE_DIRS[@]}"; do
		[[ -d "${include_dir}" ]] || die "missing include directory: ${include_dir}"
		args+=("-I${REPO_ROOT}/${include_dir}")
	done
	if [[ ! "${PS2_SOURCE_DIR}" -ef "${DEFAULT_PS2_SOURCE_DIR}" ]]; then
		[[ -d "${DEFAULT_PS2_SOURCE_DIR}" ]] \
			|| die "missing PS/2 fallback headers: ${DEFAULT_PS2_SOURCE_DIR}"
		args+=("-I${DEFAULT_PS2_SOURCE_DIR}")
	fi

	log "Using: ${CPPCHECK}" | tee "${TOOL_LOG_FILE}"
	"${CPPCHECK}" --version >> "${TOOL_LOG_FILE}" 2>&1
	log "PS/2 sources and headers: ${PS2_SOURCE_DIR}" | tee -a "${TOOL_LOG_FILE}"
	if [[ ! "${PS2_SOURCE_DIR}" -ef "${DEFAULT_PS2_SOURCE_DIR}" ]]; then
		log "Unchanged PS/2 fallback headers: ${DEFAULT_PS2_SOURCE_DIR}" \
			| tee -a "${TOOL_LOG_FILE}"
	fi
	log "Source files: $(wc -l < "${FILE_LIST}")"
	log "Log: ${LOG_FILE}"

	# pipefail preserves the analyzer's failure when tee succeeds. Save stdout
	# separately because Cppcheck also puts invocation errors and progress there.
	if "${CPPCHECK}" "${args[@]}" 2> "${LOG_FILE}" \
		| tee "${PROGRESS_LOG_FILE}"; then
		status=0
	else
		status=$?
		cat "${LOG_FILE}" >&2
		log "Cppcheck failed (exit ${status}); log: ${LOG_FILE}"
		return "${status}"
	fi

	if [[ -s "${LOG_FILE}" ]]; then
		cat "${LOG_FILE}" >&2
		return 1
	fi

	log "Strict Cppcheck pass completed cleanly"
}


main()
{
	prepare_build_dir
	select_cppcheck
	select_ps2_sources
	export PATH="$(dirname -- "${CPPCHECK}"):${PATH}"
	cd -- "${REPO_ROOT}"
	write_source_file_list
	run_cppcheck
}


main "$@"

# end of run_cppcheck_strict.sh
