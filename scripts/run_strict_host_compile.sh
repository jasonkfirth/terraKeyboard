#!/usr/bin/env bash

#
#     Project: Haiku ChromeOS EC Port
#     --------------------------------
#
#     File: run_strict_host_compile.sh
#
#     Purpose:
#
#         Compile the host-side EC test binary with a strict MSYS2 warning
#         profile and treat warnings as build failures.
#
#     Responsibilities:
#
#         - select local MSYS2 C++ compilers
#         - build the portable EC sources and host tests
#         - enable warnings that catch portability, truncation, shadowing,
#           format, and analyzer issues
#         - run the resulting host test binary after a clean compile
#
#     This file intentionally does NOT contain:
#
#         - Haiku kernel driver builds
#         - package generation
#         - live hardware probing
#

set -euo pipefail
IFS=$'\n\t'


# --------------------------------------------------------------------------- #
# Configuration                                                               #
# --------------------------------------------------------------------------- #

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "${SCRIPT_DIR}/.." && pwd)"
# Each concurrent run needs its own output directory. Relative overrides are
# relative to the caller's working directory, before main changes to the repo.
BUILD_DIR="${STRICT_HOST_BUILD_DIR:-${BUILD_DIR:-${REPO_ROOT}/build/strict-compile}}"

CXX="${CXX:-}"
CLANGXX="${CLANGXX:-}"
STRICT_HOST_SKIP_CLANG="${STRICT_HOST_SKIP_CLANG:-0}"
CLANG_BUILT=0
CLANG_AVAILABLE=0

GCC_CXXFLAGS=(
	-std=c++17
	-O2
	-Wall
	-Wextra
	-Wpedantic
	-Wconversion
	-Wsign-conversion
	-Wshadow
	-Wold-style-cast
	-Wcast-align=strict
	-Wcast-qual
	-Wdouble-promotion
	-Wformat=2
	-Wformat-overflow=2
	-Wformat-truncation=2
	-Wformat-signedness
	-Wnull-dereference
	-Warray-bounds=2
	-Wduplicated-cond
	-Wduplicated-branches
	-Wlogical-op
	-Wuseless-cast
	-Wnon-virtual-dtor
	-Woverloaded-virtual
	-Wsuggest-override
	-Wzero-as-null-pointer-constant
	-Wmissing-declarations
	-Wmissing-include-dirs
	-Wredundant-decls
	-Wredundant-tags
	-Wswitch-enum
	-Wundef
	-Wwrite-strings
	-Wdate-time
	-Walloca
	-Wvla
	-Wextra-semi
	-Wdeprecated-copy
	-Wdeprecated-copy-dtor
	-Wshift-overflow=2
	-Wstrict-overflow=5
	-Wstringop-overflow=4
	-Wstringop-overread
	-Wplacement-new=2
	-Wcatch-value=3
	-Wconditionally-supported
	-fanalyzer
	-Werror
	-I"${REPO_ROOT}/src"
	-I"${REPO_ROOT}/tests/host"
)

CLANG_CXXFLAGS=(
	-std=c++17
	-Weverything
	-Werror
	-Wno-c++98-compat
	-Wno-c++98-compat-pedantic
	-Wno-pre-c++17-compat
	-Wno-padded
	-Wno-weak-vtables
	-Wno-global-constructors
	-Wno-exit-time-destructors
	-Wno-unsafe-buffer-usage
	-Wno-unsafe-buffer-usage-in-libc-call
	-I"${REPO_ROOT}/src"
	-I"${REPO_ROOT}/tests/host"
)

SOURCES=(
	"${REPO_ROOT}/src/common/CrosEcProtocol.cpp"
	"${REPO_ROOT}/src/common/CrosEcKeyboardMatrix.cpp"
	"${REPO_ROOT}/src/common/CrosEcMkbpInput.cpp"
	"${REPO_ROOT}/tests/host/TestMain.cpp"
	"${REPO_ROOT}/tests/host/CrosEcProtocolTests.cpp"
	"${REPO_ROOT}/tests/host/CrosEcKeyboardMatrixTests.cpp"
	"${REPO_ROOT}/tests/host/CrosEcKeyStreamTests.cpp"
	"${REPO_ROOT}/tests/host/CrosEcMkbpInputTests.cpp"
	"${REPO_ROOT}/tests/host/CrosEcPipelineTests.cpp"
)


# --------------------------------------------------------------------------- #
# Logging                                                                     #
# --------------------------------------------------------------------------- #

log()
{
	printf '[strict-compile] %s\n' "$*"
}


die()
{
	printf '[strict-compile] error: %s\n' "$*" >&2
	exit 1
}


# --------------------------------------------------------------------------- #
# Compiler detection                                                          #
# --------------------------------------------------------------------------- #

resolve_compiler()
{
	local compiler
	local compiler_dir

	compiler="$(type -P -- "$1")" || return 1
	[[ -f "${compiler}" && -x "${compiler}" ]] || return 1
	compiler_dir="$(cd -- "$(dirname -- "${compiler}")" && pwd)" || return 1
	printf '%s/%s\n' "${compiler_dir}" "$(basename -- "${compiler}")"
}


select_compiler()
{
	local candidate

	if [[ -n "${CXX}" ]]; then
		if candidate="$(resolve_compiler "${CXX}")"; then
			CXX="${candidate}"
			return
		fi

		die "requested compiler was not found: ${CXX}"
	fi

	for candidate in g++ /ucrt64/bin/g++ /mingw64/bin/g++ /usr/bin/g++; do
		if CXX="$(resolve_compiler "${candidate}")"; then
			return
		fi
	done

	die "GCC C++ compiler not found; set CXX to one executable or install g++"
}


select_clang_compiler()
{
	local candidate

	if [[ "${STRICT_HOST_SKIP_CLANG}" == "1" ]]; then
		log "Clang pass skipped (STRICT_HOST_SKIP_CLANG=1)"
		return
	fi

	if [[ -n "${CLANGXX}" ]]; then
		if candidate="$(resolve_compiler "${CLANGXX}")"; then
			CLANGXX="${candidate}"
			CLANG_AVAILABLE=1
			return
		fi

		die "requested Clang compiler was not found: ${CLANGXX}"
	fi

	for candidate in clang++ /clang64/bin/clang++ /ucrt64/bin/clang++ \
		/usr/bin/clang++; do
		if CLANGXX="$(resolve_compiler "${candidate}")"; then
			CLANG_AVAILABLE=1
			return
		fi
	done

	log "Clang not found; skipping -Weverything pass"
}


# --------------------------------------------------------------------------- #
# Build and test                                                              #
# --------------------------------------------------------------------------- #

prepare_build_dir()
{
	mkdir -p "${BUILD_DIR}"
	BUILD_DIR="$(cd -- "${BUILD_DIR}" && pwd)"
	TEST_BINARY="${BUILD_DIR}/cros_ec_tests_strict.exe"
	LOG_FILE="${BUILD_DIR}/compile.log"
	TEST_LOG_FILE="${BUILD_DIR}/tests.log"
	CLANG_TEST_BINARY="${BUILD_DIR}/cros_ec_tests_clang_everything.exe"
	CLANG_LOG_FILE="${BUILD_DIR}/clang-everything.log"
	CLANG_TEST_LOG_FILE="${BUILD_DIR}/clang-tests.log"
	TOOL_LOG_FILE="${BUILD_DIR}/tools.log"

	# Clear this run's logs even if compiler detection or the GCC pass fails.
	# An empty Clang log alone does not mean it ran; tools.log records skips.
	local file
	for file in "${LOG_FILE}" "${TEST_LOG_FILE}" "${CLANG_LOG_FILE}" \
		"${CLANG_TEST_LOG_FILE}" "${TOOL_LOG_FILE}"; do
		: > "${file}"
	done

	export TMPDIR="${BUILD_DIR}/tmp"
	export TMP="${TMPDIR}"
	export TEMP="${TMPDIR}"

	mkdir -p "${TMPDIR}"
}


build_tests()
(
	local status

	# Keep the selected compiler's tools and runtime DLLs first for this pass.
	# A subshell prevents GCC's directory from changing Clang's environment.
	export PATH="$(dirname -- "${CXX}"):${PATH}"

	log "Using compiler: ${CXX}" | tee -a "${TOOL_LOG_FILE}"
	"${CXX}" --version >> "${TOOL_LOG_FILE}" 2>&1
	log "Compile log: ${LOG_FILE}"
	rm -f -- "${TEST_BINARY}"

	if "${CXX}" "${GCC_CXXFLAGS[@]}" "${SOURCES[@]}" -o "${TEST_BINARY}" \
		> "${LOG_FILE}" 2>&1; then
		status=0
	else
		status=$?
		cat "${LOG_FILE}" >&2
		log "GCC compile failed (exit ${status})"
		return "${status}"
	fi

	if [[ -s "${LOG_FILE}" ]]; then
		cat "${LOG_FILE}" >&2
		return 1
	fi
	[[ -x "${TEST_BINARY}" ]] || die "GCC did not produce the test binary"
)


run_tests()
(
	export PATH="$(dirname -- "${CXX}"):${PATH}"
	log "Running strict host test binary"
	"${TEST_BINARY}" "$@" 2>&1 | tee "${TEST_LOG_FILE}"
)


build_clang_tests()
(
	local status

	export PATH="$(dirname -- "${CLANGXX}"):${PATH}"

	#
	# Clang's -Weverything includes project-policy warnings such as C++98
	# compatibility, structure padding, global constructors in test
	# registration, and its opt-in unsafe-buffer migration warning.  Those
	# are not useful failure modes for this systems-code test binary, so this
	# pass keeps -Weverything enabled and disables only those policy checks.
	#
	log "Using Clang compiler: ${CLANGXX}" | tee -a "${TOOL_LOG_FILE}"
	"${CLANGXX}" --version >> "${TOOL_LOG_FILE}" 2>&1
	log "Compile log: ${CLANG_LOG_FILE}"
	rm -f -- "${CLANG_TEST_BINARY}"

	if "${CLANGXX}" "${CLANG_CXXFLAGS[@]}" "${SOURCES[@]}" \
		-o "${CLANG_TEST_BINARY}" > "${CLANG_LOG_FILE}" 2>&1; then
		status=0
	else
		status=$?
		cat "${CLANG_LOG_FILE}" >&2
		log "Clang compile failed (exit ${status})"
		return "${status}"
	fi

	if [[ -s "${CLANG_LOG_FILE}" ]]; then
		cat "${CLANG_LOG_FILE}" >&2
		return 1
	fi
	[[ -x "${CLANG_TEST_BINARY}" ]] || die "Clang did not produce the test binary"
)


run_clang_tests()
(
	# File existence cannot prove that Clang built anything in this run.
	if [[ "${CLANG_BUILT}" == "1" ]]; then
		export PATH="$(dirname -- "${CLANGXX}"):${PATH}"
		log "Running Clang -Weverything host test binary"
		"${CLANG_TEST_BINARY}" "$@" 2>&1 | tee "${CLANG_TEST_LOG_FILE}"
	fi
)


main()
{
	prepare_build_dir
	log "Build output: ${BUILD_DIR}"
	case "${STRICT_HOST_SKIP_CLANG}" in
		0|1) ;;
		*) die "STRICT_HOST_SKIP_CLANG must be 0 or 1" ;;
	esac
	# Resolve both executables before changing directories or PATH. Explicit
	# relative executable paths therefore have the same meaning as in the shell.
	select_compiler
	select_clang_compiler > "${TOOL_LOG_FILE}"
	cat "${TOOL_LOG_FILE}"
	cd -- "${REPO_ROOT}"
	build_tests
	run_tests "$@"
	if [[ "${CLANG_AVAILABLE}" == "1" ]]; then
		build_clang_tests
		CLANG_BUILT=1
	fi
	run_clang_tests "$@"
}


main "$@"

# end of run_strict_host_compile.sh
