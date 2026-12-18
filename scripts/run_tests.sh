#!/usr/bin/env bash

#
#     Project: Haiku ChromeOS EC Port
#     --------------------------------
#
#     File: run_tests.sh
#
#     Purpose:
#
#         Build and run the host-side ChromeOS EC test suite.
#
#     Responsibilities:
#
#         - locate a usable host C++ compiler
#         - compile the portable EC sources and test files
#         - execute all tests or a selected subset
#
#     This file intentionally does NOT contain:
#
#         - package installation logic
#         - real hardware integration tests
#         - Haiku kernel module build rules
#

set -euo pipefail
IFS=$'\n\t'


# --------------------------------------------------------------------------- #
# Configuration                                                               #
# --------------------------------------------------------------------------- #

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "${SCRIPT_DIR}/.." && pwd)"
# Give concurrent diagnostics separate output directories. Resolve relative
# overrides before changing to the repository for reproducible source paths.
BUILD_DIR="${HOST_TEST_BUILD_DIR:-${BUILD_DIR:-${REPO_ROOT}/build/tests/host}}"

CXX="${CXX:-}"
CXXFLAGS=(
	-std=c++17
	-Wall
	-Wextra
	-Wpedantic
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
	printf '[tests] %s\n' "$*"
}


die()
{
	printf '[tests] error: %s\n' "$*" >&2
	exit 1
}


# --------------------------------------------------------------------------- #
# Compiler detection                                                          #
# --------------------------------------------------------------------------- #

have_command()
{
	command -v "$1" >/dev/null 2>&1
}


prepare_temp_dir()
{
	local temp_dir

	mkdir -p "${BUILD_DIR}"
	BUILD_DIR="$(cd -- "${BUILD_DIR}" && pwd)"
	TEST_BINARY="${BUILD_DIR}/cros_ec_tests"
	temp_dir="${BUILD_DIR}/tmp"
	mkdir -p "${temp_dir}"

	export TMPDIR="${temp_dir}"
	export TMP="${temp_dir}"
	export TEMP="${temp_dir}"
}


select_compiler()
{
	if [[ -n "${CXX}" ]]; then
		if ! have_command "${CXX}"; then
			die "requested compiler was not found: ${CXX}"
		fi
		return
	fi

	for candidate in c++ g++ clang++; do
		if have_command "${candidate}"; then
			CXX="${candidate}"
			return
		fi
	done

	for candidate in /mingw64/bin/g++ /ucrt64/bin/g++ /clang64/bin/clang++; do
		if [[ -x "${candidate}" ]]; then
			CXX="${candidate}"
			return
		fi
	done

	die "no suitable C++ compiler found; set CXX or install c++, g++, or clang++"
}


# --------------------------------------------------------------------------- #
# Build and run                                                               #
# --------------------------------------------------------------------------- #

build_tests()
{
	local compiler_dir

	select_compiler
	CXX="$(type -P -- "${CXX}")"
	[[ -f "${CXX}" && -x "${CXX}" ]] || die "compiler is not executable: ${CXX}"
	compiler_dir="$(cd -- "$(dirname -- "${CXX}")" && pwd)"
	CXX="${compiler_dir}/$(basename -- "${CXX}")"
	export PATH="${compiler_dir}:${PATH}"
	prepare_temp_dir
	cd -- "${REPO_ROOT}"

	log "Using compiler: ${CXX}"
	log "Building host test binary"

	"${CXX}" "${CXXFLAGS[@]}" "${SOURCES[@]}" -o "${TEST_BINARY}"
}


run_tests()
{
	log "Running host test suite"
	"${TEST_BINARY}" "$@"
}


main()
{
	build_tests
	run_tests "$@"
}


main "$@"

# end of run_tests.sh
