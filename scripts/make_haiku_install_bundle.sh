#!/usr/bin/env bash

#
#     Project: Haiku ChromeOS EC Port
#     --------------------------------
#
#     File: make_haiku_install_bundle.sh
#
#     Purpose:
#
#         Create a small archive that can be copied to the target Chromebook
#         for real Haiku hardware testing.
#
#     Responsibilities:
#
#         - collect the linked driver artifact
#         - include the Haiku installer and probe build script
#         - include the Haiku package creation script
#         - include source files needed to build probe utilities on Haiku
#         - write a short checklist for the target machine
#
#     This file intentionally does NOT contain:
#
#         - remote copy logic
#         - package repository generation
#         - driver signing or upstream packaging
#

set -euo pipefail
IFS=$'\n\t'


SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "${SCRIPT_DIR}/.." && pwd)"
BUNDLE_ROOT="${REPO_ROOT}/out/haiku-cros-ec-install"
ARCHIVE="${REPO_ROOT}/out/haiku-cros-ec-install.tar.gz"
DRIVER_SOURCE="${DRIVER_SOURCE:-${REPO_ROOT}/out/haiku-driver/cros_ec_keyboard}"


log()
{
	printf '[bundle] %s\n' "$*"
}


die()
{
	printf '[bundle] error: %s\n' "$*" >&2
	exit 1
}


main()
{
	[[ -f "${DRIVER_SOURCE}" ]] ||
		die "driver artifact not found: ${DRIVER_SOURCE}; run scripts/build_haiku_driver.sh first"

	rm -rf "${BUNDLE_ROOT}"
	mkdir -p \
		"${BUNDLE_ROOT}/docs" \
		"${BUNDLE_ROOT}/patches/haiku" \
		"${BUNDLE_ROOT}/scripts" \
		"${BUNDLE_ROOT}/tools/haiku" \
		"${BUNDLE_ROOT}/src/common" \
		"${BUNDLE_ROOT}/src/haiku/shared" \
		"${BUNDLE_ROOT}/third_party/upstream/haiku/headers/private/input"

	cp "${DRIVER_SOURCE}" "${BUNDLE_ROOT}/cros_ec_keyboard"
	cp "${REPO_ROOT}/scripts/install_haiku_driver.sh" \
		"${BUNDLE_ROOT}/scripts/install_haiku_driver.sh"
	cp "${REPO_ROOT}/scripts/build_haiku_probe_tool.sh" \
		"${BUNDLE_ROOT}/scripts/build_haiku_probe_tool.sh"
	cp "${REPO_ROOT}/scripts/build_haiku_ps2_bus_manager.sh" \
		"${BUNDLE_ROOT}/scripts/build_haiku_ps2_bus_manager.sh"
	cp "${REPO_ROOT}/scripts/install_haiku_ps2_bus_manager.sh" \
		"${BUNDLE_ROOT}/scripts/install_haiku_ps2_bus_manager.sh"
	cp "${REPO_ROOT}/scripts/make_haiku_driver_package.sh" \
		"${BUNDLE_ROOT}/scripts/make_haiku_driver_package.sh"
	cp "${REPO_ROOT}/patches/haiku/ps2_polling_command_wait.patch" \
		"${BUNDLE_ROOT}/patches/haiku/ps2_polling_command_wait.patch"
	cp "${REPO_ROOT}/patches/haiku/ps2_keyboard_polling_fallback.patch" \
		"${BUNDLE_ROOT}/patches/haiku/ps2_keyboard_polling_fallback.patch"
	cp "${REPO_ROOT}/tools/haiku/cros_ec_probe.cpp" \
		"${BUNDLE_ROOT}/tools/haiku/cros_ec_probe.cpp"
	cp "${REPO_ROOT}/tools/haiku/ps2_status_probe.cpp" \
		"${BUNDLE_ROOT}/tools/haiku/ps2_status_probe.cpp"
	cp "${REPO_ROOT}/tools/haiku/keyboard_debug_reader.cpp" \
		"${BUNDLE_ROOT}/tools/haiku/keyboard_debug_reader.cpp"
	cp "${REPO_ROOT}/src/common/CrosEcDefs.h" \
		"${BUNDLE_ROOT}/src/common/CrosEcDefs.h"
	cp "${REPO_ROOT}/src/common/CrosEcProtocol.h" \
		"${BUNDLE_ROOT}/src/common/CrosEcProtocol.h"
	cp "${REPO_ROOT}/src/common/CrosEcProtocol.cpp" \
		"${BUNDLE_ROOT}/src/common/CrosEcProtocol.cpp"
	cp "${REPO_ROOT}/src/common/CrosEcMkbpInput.h" \
		"${BUNDLE_ROOT}/src/common/CrosEcMkbpInput.h"
	cp "${REPO_ROOT}/src/common/CrosEcMkbpInput.cpp" \
		"${BUNDLE_ROOT}/src/common/CrosEcMkbpInput.cpp"
	cp "${REPO_ROOT}/src/haiku/shared/CrosEcDeviceInterface.h" \
		"${BUNDLE_ROOT}/src/haiku/shared/CrosEcDeviceInterface.h"
	cp "${REPO_ROOT}/third_party/upstream/haiku/headers/private/input/keyboard_mouse_driver.h" \
		"${BUNDLE_ROOT}/third_party/upstream/haiku/headers/private/input/keyboard_mouse_driver.h"
	cp "${REPO_ROOT}/docs/real_hardware_checklist.md" \
		"${BUNDLE_ROOT}/docs/real_hardware_checklist.md"
	cp "${REPO_ROOT}/docs/terra_ps2_keyboard_success.md" \
		"${BUNDLE_ROOT}/docs/terra_ps2_keyboard_success.md"

	chmod 0755 \
		"${BUNDLE_ROOT}/cros_ec_keyboard" \
		"${BUNDLE_ROOT}/scripts/install_haiku_driver.sh" \
		"${BUNDLE_ROOT}/scripts/build_haiku_probe_tool.sh" \
		"${BUNDLE_ROOT}/scripts/build_haiku_ps2_bus_manager.sh" \
		"${BUNDLE_ROOT}/scripts/install_haiku_ps2_bus_manager.sh" \
		"${BUNDLE_ROOT}/scripts/make_haiku_driver_package.sh"

	cat > "${BUNDLE_ROOT}/README_INSTALL.txt" <<'EOF'
ChromeOS EC Haiku hardware test bundle
======================================

On the target Haiku Chromebook:

1. Open Terminal in this directory.
2. If a compiler is installed, build the probe tool:

   ./scripts/build_haiku_probe_tool.sh

3. Install the driver and, if it was built, the probe tool:

   ./scripts/install_haiku_driver.sh \
     --driver ./cros_ec_keyboard \
     --probe ./build/haiku-tools/cros_ec_probe

   If the probe tool was not built, install only the driver:

   ./scripts/install_haiku_driver.sh --driver ./cros_ec_keyboard

4. Reboot.

5. After reboot, test:

   /boot/home/config/non-packaged/bin/cros_ec_probe --watch

6. If the driver works on the target hardware, build a distributable .hpkg:

   ./scripts/make_haiku_driver_package.sh \
     --driver ./cros_ec_keyboard \
     --probe ./build/haiku-tools/cros_ec_probe

See docs/real_hardware_checklist.md for the full bring-up checklist.

To back out the driver, remove:

  /boot/home/config/non-packaged/add-ons/kernel/drivers/bin/cros_ec_keyboard
  /boot/home/config/non-packaged/add-ons/kernel/drivers/dev/input/keyboard/cros_ec/0

Then reboot again.
EOF

	tar -C "${BUNDLE_ROOT}/.." -czf "${ARCHIVE}" \
		"$(basename "${BUNDLE_ROOT}")"

	log "Bundle directory: ${BUNDLE_ROOT}"
	log "Bundle archive: ${ARCHIVE}"
}


main "$@"

# end of make_haiku_install_bundle.sh
