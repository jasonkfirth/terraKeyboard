#!/usr/bin/env bash

#
#     Project: Haiku ChromeOS EC Port
#     --------------------------------
#
#     File: bootstrap_build.sh
#
#     Purpose:
#
#         Install host prerequisites, fetch upstream Haiku sources, and
#         attempt the builds that are currently realistic for this repository.
#
#     Responsibilities:
#
#         - install documented host packages on supported platforms
#         - clone or update the Haiku and buildtools repositories
#         - build Haiku's custom jam when buildtools are available
#         - compile the portable EC core in this repository
#         - attempt Haiku-specific object builds when running on Haiku
#
#     This file intentionally does NOT contain:
#
#         - a full end-to-end Haiku image build
#         - Chromebook transport auto-detection
#         - a fake success path for unfinished driver code
#

set -euo pipefail
IFS=$'\n\t'


# --------------------------------------------------------------------------- #
# Configuration                                                               #
# --------------------------------------------------------------------------- #

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "${SCRIPT_DIR}/.." && pwd)"

DOWNLOAD_ROOT="${REPO_ROOT}/third_party/upstream"
HAIKU_SOURCE_DIR="${DOWNLOAD_ROOT}/haiku"
BUILDTOOLS_SOURCE_DIR="${DOWNLOAD_ROOT}/buildtools"
BUILD_ROOT="${REPO_ROOT}/build"
HOST_BUILD_DIR="${BUILD_ROOT}/host"
HAIKU_BUILD_DIR="${BUILD_ROOT}/haiku"
GENERATED_DIR="${BUILD_ROOT}/generated.x86_64"

HAIKU_REMOTE_URL="${HAIKU_REMOTE_URL:-https://review.haiku-os.org/haiku.git}"
BUILDTOOLS_REMOTE_URL="${BUILDTOOLS_REMOTE_URL:-https://review.haiku-os.org/buildtools.git}"
CXX="${CXX:-c++}"

DO_INSTALL=1
DO_DOWNLOAD=1
DO_BUILD=1
DO_CONFIGURE_CROSS_TOOLS=0
DO_RUN_TESTS=0


# --------------------------------------------------------------------------- #
# Logging                                                                     #
# --------------------------------------------------------------------------- #

log()
{
	printf '[bootstrap] %s\n' "$*"
}


warn()
{
	printf '[bootstrap] warning: %s\n' "$*" >&2
}


die()
{
	printf '[bootstrap] error: %s\n' "$*" >&2
	exit 1
}


# --------------------------------------------------------------------------- #
# Utility helpers                                                             #
# --------------------------------------------------------------------------- #

have_command()
{
	command -v "$1" >/dev/null 2>&1
}


run_with_sudo_if_needed()
{
    if [[ "${EUID:-$(id -u)}" -eq 0 ]]; then
        "$@"
        return
    fi

    if have_command sudo; then
        sudo "$@"
        return
    fi

    die "command requires root privileges and sudo is not available: $*"
}


detect_platform()
{
	local system

	system="$(uname -s)"
	case "${system}" in
		Linux)
			if [[ -f /etc/os-release ]]; then
				# shellcheck disable=SC1091
				. /etc/os-release
				case "${ID:-}" in
					ubuntu|debian|linuxmint|pop|elementary)
						printf 'debian\n'
						return
						;;
				esac
			fi
			printf 'linux-unknown\n'
			;;
		Haiku)
			printf 'haiku\n'
			;;
		*)
			printf 'unsupported\n'
			;;
	esac
}


clone_or_update_repo()
{
	local remote_url="$1"
	local target_dir="$2"

	if [[ -d "${target_dir}/.git" ]]; then
		log "Updating $(basename "${target_dir}")"
		git -C "${target_dir}" pull --ff-only
		return
	fi

	log "Cloning ${remote_url} into ${target_dir}"
	mkdir -p "$(dirname "${target_dir}")"
	git clone "${remote_url}" "${target_dir}"
}


usage()
{
	cat <<'EOF'
Usage:
  scripts/bootstrap_build.sh [options]

Options:
  --skip-install
      Do not install host packages.

  --skip-download
      Do not clone or update upstream Haiku sources.

  --skip-build
      Do not build anything after installation and download.

  --configure-cross-tools
      On supported Linux hosts, run Haiku's configure script to prepare
      cross-tools inside build/generated.x86_64.

  --run-tests
      Build and run the host-side portable EC test suite after the build
      steps complete.

  --help
      Show this help text.

What this script does:
  1. Installs documented prerequisite packages on Debian-like Linux or Haiku.
  2. Downloads the Haiku and buildtools repositories.
  3. Builds Haiku's custom jam from buildtools.
  4. Compiles the portable EC core in src/common/.
  5. On Haiku only, attempts object builds for the input add-on and driver
     skeleton as a first syntax and header smoke test.
  6. Optionally runs the host-side test suite.

What this script does not do:
  - finish the ChromeOS EC transport implementation
  - produce a working driver package yet
  - infer the Chromebook touchpad driver automatically
EOF
}


parse_arguments()
{
	while [[ $# -gt 0 ]]; do
		case "$1" in
			--skip-install)
				DO_INSTALL=0
				;;
			--skip-download)
				DO_DOWNLOAD=0
				;;
			--skip-build)
				DO_BUILD=0
				;;
			--configure-cross-tools)
				DO_CONFIGURE_CROSS_TOOLS=1
				;;
			--run-tests)
				DO_RUN_TESTS=1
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


# --------------------------------------------------------------------------- #
# Package installation                                                        #
# --------------------------------------------------------------------------- #

install_packages_debian()
{
	log "Installing Debian or Ubuntu host prerequisites"

	run_with_sudo_if_needed apt-get update
	run_with_sudo_if_needed apt-get install -y \
		git nasm bc autoconf automake texinfo flex bison gawk \
		build-essential unzip wget zip less zlib1g-dev libzstd-dev \
		xorriso libtool gcc-multilib python3 curl ca-certificates
}


install_packages_haiku()
{
	log "Installing Haiku host prerequisites"

	#
	# These package names follow the current Haiku build prerequisite
	# documentation for pkgman hosts. The compiler and build utilities are
	# included as explicit command requirements so the script can also build
	# the local smoke-test objects.
	#
	pkgman install -y \
		cmd:python3 cmd:xorriso devel:libzstd \
		cmd:git cmd:g++ cmd:make cmd:curl
}


install_host_packages()
{
	local platform

	platform="$(detect_platform)"
	case "${platform}" in
		debian)
			install_packages_debian
			;;
		haiku)
			install_packages_haiku
			;;
		linux-unknown)
			warn "automatic package installation is only scripted for Debian-like Linux"
			warn "see https://www.haiku-os.org/guides/building/pre-reqs/ for the package list for your distribution"
			;;
		*)
			warn "unsupported host platform for automatic package installation"
			;;
	esac
}


# --------------------------------------------------------------------------- #
# Source download                                                             #
# --------------------------------------------------------------------------- #

download_required_sources()
{
	if ! have_command git; then
		die "git is required to download upstream sources"
	fi

	clone_or_update_repo "${HAIKU_REMOTE_URL}" "${HAIKU_SOURCE_DIR}"
	clone_or_update_repo "${BUILDTOOLS_REMOTE_URL}" "${BUILDTOOLS_SOURCE_DIR}"
}


# --------------------------------------------------------------------------- #
# Build helpers                                                               #
# --------------------------------------------------------------------------- #

build_haiku_jam()
{
	if [[ ! -d "${BUILDTOOLS_SOURCE_DIR}/jam" ]]; then
		warn "buildtools/jam was not found, skipping jam build"
		return
	fi

	if ! have_command make; then
		warn "make is not available, skipping jam build"
		return
	fi

	log "Building Haiku jam"
	make -C "${BUILDTOOLS_SOURCE_DIR}/jam"
}


build_portable_common_objects()
{
	if ! have_command "${CXX}"; then
		die "C++ compiler not found: ${CXX}"
	fi

	log "Compiling the portable EC core"
	mkdir -p "${HOST_BUILD_DIR}"

	"${CXX}" -std=c++17 -Wall -Wextra -Wpedantic \
		-I"${REPO_ROOT}/src/common" \
		-c "${REPO_ROOT}/src/common/CrosEcProtocol.cpp" \
		-o "${HOST_BUILD_DIR}/CrosEcProtocol.o"

	"${CXX}" -std=c++17 -Wall -Wextra -Wpedantic \
		-I"${REPO_ROOT}/src/common" \
		-c "${REPO_ROOT}/src/common/CrosEcKeyboardMatrix.cpp" \
		-o "${HOST_BUILD_DIR}/CrosEcKeyboardMatrix.o"

	"${CXX}" -std=c++17 -Wall -Wextra -Wpedantic \
		-I"${REPO_ROOT}/src/common" \
		-c "${REPO_ROOT}/src/common/CrosEcMkbpInput.cpp" \
		-o "${HOST_BUILD_DIR}/CrosEcMkbpInput.o"
}


attempt_haiku_object_builds()
{
	local platform

	platform="$(detect_platform)"
	if [[ "${platform}" != "haiku" ]]; then
		log "Skipping Haiku-specific object builds because the host is not Haiku"
		return
	fi

	if ! have_command "${CXX}"; then
		warn "C++ compiler not found, skipping Haiku-specific object builds"
		return
	fi

	log "Attempting Haiku-specific object builds"
	mkdir -p "${HAIKU_BUILD_DIR}"

	"${CXX}" -std=c++17 -Wall -Wextra -Wpedantic \
		-I"${REPO_ROOT}/src" \
		-c "${REPO_ROOT}/src/haiku/input_server/CrosEcKeyboardInputDevice.cpp" \
		-o "${HAIKU_BUILD_DIR}/CrosEcKeyboardInputDevice.o"

	"${CXX}" -std=c++17 -Wall -Wextra -Wpedantic \
		-I"${REPO_ROOT}/src" \
		-c "${REPO_ROOT}/src/haiku/kernel/CrosEcDriverSkeleton.cpp" \
		-o "${HAIKU_BUILD_DIR}/CrosEcDriverSkeleton.o"
}


attempt_cross_tools_configure()
{
	local platform

	platform="$(detect_platform)"
	if [[ "${platform}" != "debian" ]]; then
		warn "--configure-cross-tools is currently only scripted for Debian-like Linux"
		return
	fi

	if [[ ! -x "${HAIKU_SOURCE_DIR}/configure" ]]; then
		warn "Haiku configure script is not present, skipping cross-tools configure"
		return
	fi

	if [[ ! -d "${BUILDTOOLS_SOURCE_DIR}" ]]; then
		warn "buildtools source tree is missing, skipping cross-tools configure"
		return
	fi

	log "Preparing Haiku cross-tools configuration in ${GENERATED_DIR}"
	mkdir -p "${GENERATED_DIR}"

	(
		cd "${GENERATED_DIR}"
		"${HAIKU_SOURCE_DIR}/configure" \
			--cross-tools-source "${BUILDTOOLS_SOURCE_DIR}" \
			--build-cross-tools x86_64
	)
}


run_builds()
{
	build_haiku_jam
	build_portable_common_objects
	attempt_haiku_object_builds

	if [[ "${DO_CONFIGURE_CROSS_TOOLS}" -eq 1 ]]; then
		attempt_cross_tools_configure
	fi

	if [[ "${DO_RUN_TESTS}" -eq 1 ]]; then
		"${REPO_ROOT}/scripts/run_tests.sh"
	fi
}


# --------------------------------------------------------------------------- #
# Main                                                                        #
# --------------------------------------------------------------------------- #

main()
{
	parse_arguments "$@"

	log "Repository root: ${REPO_ROOT}"
	log "Detected host platform: $(detect_platform)"

	if [[ "${DO_INSTALL}" -eq 1 ]]; then
		install_host_packages
	fi

	if [[ "${DO_DOWNLOAD}" -eq 1 ]]; then
		download_required_sources
	fi

	if [[ "${DO_BUILD}" -eq 1 ]]; then
		run_builds
	fi

	log "Bootstrap sequence completed"
}


main "$@"

# end of bootstrap_build.sh
