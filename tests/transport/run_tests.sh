#!/usr/bin/env bash

#
#     Project: Haiku ChromeOS EC Port
#     --------------------------------
#
#     File: run_tests.sh
#
#     Purpose:
#
#         Build and run the LPC transport simulator with a host compiler.
#
#     Responsibilities:
#
#         - compile the production transport against test-only kernel stubs
#         - keep simulator artifacts separate from other host test builds
#         - forward test selection arguments and propagate failures
#
#     This file intentionally does NOT contain:
#
#         - real hardware access
#         - package installation or deployment
#         - Haiku kernel ABI validation
#

set -euo pipefail
IFS=$'\n\t'


# --------------------------------------------------------------------------- #
# Configuration                                                               #
# --------------------------------------------------------------------------- #

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "${SCRIPT_DIR}/../.." && pwd)"
TRANSPORT_DIR="${REPO_ROOT}/haiku_overlay/src/add-ons/kernel/drivers/input/cros_ec_keyboard"
BUILD_DIR="${TRANSPORT_TEST_BUILD_DIR:-${REPO_ROOT}/build/tests/transport}"
CXX="${CXX:-}"

CXXFLAGS=(
	-std=c++17
	-O2
	-Wall
	-Wextra
	-Wpedantic
	-Werror
	-Wconversion
	-Wsign-conversion
	-Wshadow
	-Wcast-align
	-Wold-style-cast
	-DHAIKU_CROS_EC_TRANSPORT_TEST=1
	-DHAIKU_CROS_EC_TRACE_PROTOCOL=0
	-I"${SCRIPT_DIR}/stubs"
	-I"${REPO_ROOT}/src/common"
	-I"${REPO_ROOT}/tests/host"
	-I"${TRANSPORT_DIR}"
)

SOURCES=(
	"${REPO_ROOT}/src/common/CrosEcProtocol.cpp"
	"${TRANSPORT_DIR}/CrosEcLpcTransport.cpp"
	"${SCRIPT_DIR}/CrosEcLpcTransportTests.cpp"
	"${REPO_ROOT}/tests/host/TestMain.cpp"
)


# --------------------------------------------------------------------------- #
# Compiler detection and build                                                #
# --------------------------------------------------------------------------- #

die()
{
	printf '[transport-tests] error: %s\n' "$*" >&2
	exit 1
}


select_compiler()
{
	local candidate
	local compiler_dir

	if [[ -z "${CXX}" ]]; then
		for candidate in g++ clang++ c++ /ucrt64/bin/g++ \
			/mingw64/bin/g++ /clang64/bin/clang++; do
			if command -v "${candidate}" >/dev/null 2>&1; then
				CXX="${candidate}"
				break
			fi
		done
	fi

	[[ -n "${CXX}" ]] || die "no C++ compiler found; set CXX to g++ or clang++"
	CXX="$(type -P -- "${CXX}")" || die "requested compiler was not found"
	[[ -f "${CXX}" && -x "${CXX}" ]] || die "compiler is not executable: ${CXX}"
	compiler_dir="$(cd -- "$(dirname -- "${CXX}")" && pwd)"
	CXX="${compiler_dir}/$(basename -- "${CXX}")"
	# Windows compilers and test binaries may depend on DLLs beside the compiler.
	export PATH="${compiler_dir}:${PATH}"
}


main()
{
	select_compiler
	# Resolve relative overrides before changing to the repository directory.
	mkdir -p "${BUILD_DIR}"
	BUILD_DIR="$(cd -- "${BUILD_DIR}" && pwd)"
	mkdir -p "${BUILD_DIR}/tmp"
	export TMPDIR="${BUILD_DIR}/tmp"
	export TMP="${TMPDIR}"
	export TEMP="${TMPDIR}"
	local test_binary="${BUILD_DIR}/cros_ec_lpc_tests"
	cd -- "${REPO_ROOT}"

	printf '[transport-tests] Using compiler: %s\n' "${CXX}"
	"${CXX}" "${CXXFLAGS[@]}" "${SOURCES[@]}" -o "${test_binary}"
	"${test_binary}" "$@"
}


main "$@"

# end of run_tests.sh
