/*
    Project: Haiku ChromeOS EC Port
    --------------------------------

    File: CrosEcDefs.h

    Purpose:

        Define the ChromeOS Embedded Controller packet layouts and the
        MKBP constants needed by the Haiku input bring-up path.

    Responsibilities:

        - document EC host protocol version 3 packet headers
        - declare MKBP event and info constants used by EC input devices
        - provide small, Linux-independent protocol structures

    This file intentionally does NOT contain:

        - transport code
        - Haiku driver entry points
        - keyboard mapping tables
*/

#ifndef HAIKU_CROS_EC_DEFS_H
#define HAIKU_CROS_EC_DEFS_H

#include <stddef.h>
#include <stdint.h>

namespace CrosEc {

/* ------------------------------------------------------------------------- */
/* Host command protocol constants                                           */
/* ------------------------------------------------------------------------- */

static const uint8_t kHostRequestVersion = 3;
static const uint8_t kHostResponseVersion = 3;

static const size_t kProtocolHeaderBytes = 8;
static const size_t kMaxKeyboardRows = 8;
static const size_t kMaxKeyboardColumns = 18;
static const size_t kMaxKeyboardKeys = kMaxKeyboardRows * kMaxKeyboardColumns;
static const size_t kMaxKeyboardScanCodes = kMaxKeyboardRows * 32;
/* GET_NEXT_EVENT v1 and v2 share the 16-byte data union from Linux. */
static const size_t kMkbpEventDataBytesV0 = 13;
static const size_t kMkbpEventDataBytesV1 = 16;
static const size_t kMaxMkbpEventDataBytes = 18;
static const uint8_t kMaxMkbpEventVersion = 3;
static const size_t kMkbpUint32PayloadBytes = 4;
static const size_t kMkbpUint64PayloadBytes = 8;
static const size_t kLpcHostPacketBytes = 0x100;

/* ------------------------------------------------------------------------- */
/* LPC transport constants                                                   */
/* ------------------------------------------------------------------------- */

static const uint16_t kLpcAddrHostData = 0x0200;
static const uint16_t kLpcAddrHostCmd = 0x0204;
static const uint16_t kLpcAddrHostPacket = 0x0800;
static const uint16_t kLpcAddrMemmap = 0x0900;

static const uint8_t kCommandProtocol3 = 0xda;

static const uint8_t kLpcCmdDataReady = 0x01;
static const uint8_t kLpcCmdPending = 0x02;
static const uint8_t kLpcCmdBusy = 0x04;
static const uint8_t kLpcStatusBusyMask = kLpcCmdPending | kLpcCmdBusy;

/*
    Linux exposes EC_MEMMAP_SIZE as 255 bytes for this LPC path.  Keep the
    upper byte out of the generic read window so a bad extent cannot make the
    driver wander past the firmware-owned memmap region.
*/
static const size_t kEcMemmapBytes = 0x00ff;

static const uint8_t kMemmapIdOffset = 0x20;

/* ------------------------------------------------------------------------- */
/* Command constants                                                         */
/* ------------------------------------------------------------------------- */

static const uint16_t kCmdHello = 0x0001;
static const uint16_t kCmdMkbpInfo = 0x0061;
static const uint16_t kCmdMkbpState = 0x0060;
static const uint16_t kCmdGetNextEvent = 0x0067;
static const uint16_t kCmdGetProtocolInfo = 0x000b;
static const uint16_t kCmdGetCmdVersions = 0x0008;

/* ------------------------------------------------------------------------- */
/* Result codes                                                              */
/* ------------------------------------------------------------------------- */

enum ResultCode {
	kResultSuccess = 0,
	kResultInvalidCommand = 1,
	kResultError = 2,
	kResultInvalidParam = 3,
	kResultAccessDenied = 4,
	kResultInvalidResponse = 5,
	kResultInvalidVersion = 6,
	kResultInvalidChecksum = 7,
	kResultInProgress = 8,
	kResultUnavailable = 9,
	kResultTimeout = 10,
	kResultOverflow = 11,
	kResultInvalidHeader = 12,
	kResultRequestTruncated = 13,
	kResultResponseTooBig = 14,
	kResultBusError = 15,
	kResultBusy = 16,
	kResultInvalidHeaderVersion = 17,
	kResultInvalidHeaderCrc = 18,
	kResultInvalidDataCrc = 19,
	kResultDupUnavailable = 20
};

/* ------------------------------------------------------------------------- */
/* MKBP constants                                                            */
/* ------------------------------------------------------------------------- */

enum MkbpInfoType {
	kMkbpInfoKeyboard = 0,
	kMkbpInfoSupported = 1,
	kMkbpInfoCurrent = 2
};

enum MkbpEventType {
	kMkbpEventKeyMatrix = 0,
	kMkbpEventHostEvent = 1,
	kMkbpEventSensorFifo = 2,
	kMkbpEventButton = 3,
	kMkbpEventSwitch = 4,
	kMkbpEventFingerprint = 5,
	kMkbpEventSysrq = 6,
	kMkbpEventHostEvent64 = 7,
	kMkbpEventCecEvent = 8,
	kMkbpEventCecMessage = 9,
	kMkbpEventPeripheralCharger = 12
};

static const uint8_t kMkbpHasMoreEventsShift = 7;
static const uint8_t kMkbpHasMoreEvents = 1U << kMkbpHasMoreEventsShift;
static const uint8_t kMkbpEventTypeMask = kMkbpHasMoreEvents - 1;

enum ButtonBitIndex {
	kButtonPower = 0,
	kButtonVolumeUp = 1,
	kButtonVolumeDown = 2,
	kButtonRecovery = 3,
	kButtonBrightnessUp = 4,
	kButtonBrightnessDown = 5,
	kButtonScreenLock = 6
};

enum SwitchBitIndex {
	kSwitchLidOpen = 0,
	kSwitchTabletMode = 1,
	kSwitchBaseAttached = 2,
	kSwitchFrontProximity = 3
};

/* ------------------------------------------------------------------------- */
/* Packed protocol structures                                                */
/* ------------------------------------------------------------------------- */

/*
    These layouts document the wire sizes; raw packet buffers are encoded and
    decoded byte by byte. All multibyte fields use little endian wire order.

    HostRequest:  0 version, 1 checksum, 2-3 command, 4 command version,
                  5 reserved (zero), 6-7 payload length.
    HostResponse: 0 version, 1 checksum, 2-3 result, 4-5 payload length,
                  6-7 reserved (zero).
*/
#pragma pack(push, 1)

struct HostRequest {
	uint8_t struct_version;
	uint8_t checksum;
	uint16_t command;
	uint8_t command_version;
	uint8_t reserved;
	uint16_t data_len;
};

struct HostResponse {
	uint8_t struct_version;
	uint8_t checksum;
	uint16_t result;
	uint16_t data_len;
	uint16_t reserved;
};

struct MkbpInfoParams {
	uint8_t info_type;
	uint8_t event_type;
};

struct MkbpInfoResponse {
	uint32_t rows;
	uint32_t cols;
	uint8_t reserved;
};

struct GetCommandVersionsParamsV0 {
	uint8_t command;
};

struct GetCommandVersionsParamsV1 {
	uint16_t command;
};

struct GetCommandVersionsResponse {
	uint32_t version_mask;
};

struct ProtocolInfoResponse {
	uint32_t protocol_versions;
	uint16_t max_request_packet_size;
	uint16_t max_response_packet_size;
	uint32_t flags;
};

struct MkbpEvent {
	uint8_t event_type;
	uint8_t data[kMaxMkbpEventDataBytes];
};

#pragma pack(pop)

/* Catch packing changes before they alter packet lengths used by callers. */
static_assert(sizeof(HostRequest) == kProtocolHeaderBytes,
	"HostRequest must match the 8-byte wire header");
static_assert(sizeof(HostResponse) == kProtocolHeaderBytes,
	"HostResponse must match the 8-byte wire header");
static_assert(sizeof(MkbpInfoParams) == 2,
	"MkbpInfoParams must match the 2-byte wire payload");
static_assert(sizeof(MkbpInfoResponse) == 9,
	"MkbpInfoResponse must match the 9-byte wire payload");
static_assert(sizeof(GetCommandVersionsParamsV0) == 1,
	"GetCommandVersionsParamsV0 must match the 1-byte wire payload");
static_assert(sizeof(GetCommandVersionsParamsV1) == 2,
	"GetCommandVersionsParamsV1 must match the 2-byte wire payload");
static_assert(sizeof(GetCommandVersionsResponse) == 4,
	"GetCommandVersionsResponse must match the 4-byte wire payload");
static_assert(sizeof(ProtocolInfoResponse) == 12,
	"ProtocolInfoResponse must match the 12-byte wire payload");
static_assert(sizeof(MkbpEvent) == 1 + kMaxMkbpEventDataBytes,
	"MkbpEvent must contain its type and fixed data capacity");

} /* namespace CrosEc */

#endif /* HAIKU_CROS_EC_DEFS_H */

/* end of CrosEcDefs.h */
