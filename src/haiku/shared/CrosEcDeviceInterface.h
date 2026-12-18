/*
    Project: Haiku ChromeOS EC Port
    --------------------------------

    File: CrosEcDeviceInterface.h

    Purpose:

        Define the small kernel-userland interface used between the Haiku EC
        driver, debug tools, and the input_server keyboard path.

    Responsibilities:

        - describe the raw MKBP event payload returned by the driver
        - define the request structure for arbitrary host commands
        - expose EC input capability state for hardware bring-up
        - keep the `/dev` interface stable while internals evolve

    This file intentionally does NOT contain:

        - Haiku driver hook implementations
        - keyboard message translation
        - transport-specific state
*/

#ifndef HAIKU_CROS_EC_DEVICE_INTERFACE_H
#define HAIKU_CROS_EC_DEVICE_INTERFACE_H

#include <stddef.h>
#include <stdint.h>

#if defined(__has_include)
#	if __has_include("CrosEcDefs.h")
#		include "CrosEcDefs.h"
#	else
#		include "../../common/CrosEcDefs.h"
#	endif
#else
#	include "../../common/CrosEcDefs.h"
#endif

namespace HaikuCrosEc {

/* ------------------------------------------------------------------------- */
/* Device naming                                                             */
/* ------------------------------------------------------------------------- */

inline constexpr const char kKeyboardDevicePath[] =
	"/dev/input/keyboard/cros_ec/0";

/* ------------------------------------------------------------------------- */
/* IOCTL codes                                                               */
/* ------------------------------------------------------------------------- */

/*
    These are placeholder opcodes for the out-of-tree bring-up phase.
    When the driver is integrated into a Haiku source tree, these can be
    rebased onto the standard driver opcode ranges.
*/
enum IoctlCode {
	kIoctlGetMatrixInfo = 0x63724501,
	kIoctlRunCommand = 0x63724502,
	kIoctlWaitForEvent = 0x63724503,
	kIoctlGetDeviceInfo = 0x63724504,
	kIoctlReadMemmap = 0x63724505
};

enum DeviceFeature {
	kDeviceFeatureKeyboardMatrix = 1U << 0,
	kDeviceFeatureButtons = 1U << 1,
	kDeviceFeatureSwitches = 1U << 2,
	kDeviceFeatureMkbpEventFifo = 1U << 3
};

/* ------------------------------------------------------------------------- */
/* Shared request and response structures                                    */
/* ------------------------------------------------------------------------- */

struct MatrixInfo {
	uint8_t rows;
	uint8_t cols;
	uint8_t reserved[2];
};

struct DeviceInfo {
	uint32_t feature_flags;
	uint8_t rows;
	uint8_t cols;
	uint8_t mkbp_event_version;
	uint8_t has_mkbp_event_fifo;
	uint32_t supported_buttons;
	uint32_t supported_switches;
	uint32_t current_buttons;
	uint32_t current_switches;
};

struct RawEvent {
	uint64_t timestamp_us;
	uint8_t event_type;
	uint8_t payload_size;
	uint8_t reserved[2];
	uint8_t payload[CrosEc::kMaxMkbpEventDataBytes];
};

struct WaitForEventRequest {
	uint32_t timeout_ms;
	RawEvent event;
};

struct RunCommandRequest {
	uint16_t command;
	uint8_t version;
	uint8_t reserved0;
	uint32_t out_size;
	uint32_t in_size;
	uint32_t result;
	uint8_t data[256];
};

struct ReadMemmapRequest {
	uint32_t offset;
	uint32_t size;
	uint8_t data[256];
};

} /* namespace HaikuCrosEc */

#endif /* HAIKU_CROS_EC_DEVICE_INTERFACE_H */

/* end of CrosEcDeviceInterface.h */
