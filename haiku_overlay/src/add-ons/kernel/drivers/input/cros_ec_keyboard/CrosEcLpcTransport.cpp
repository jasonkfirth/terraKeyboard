/*
    Project: Haiku ChromeOS EC Port
    --------------------------------

    File: CrosEcLpcTransport.cpp

    Purpose:

        Implement the LPC bus path for ChromeOS EC host commands on Haiku.

    Responsibilities:

        - read and write EC LPC registers through x86 port I/O
        - read EC packet and memmap bytes through the MEC EMI window
        - provide safe EC memory-map reads for diagnostic tools
        - serialize host protocol version 3 commands
        - fetch keyboard matrix metadata and current EC input state

    This file intentionally does NOT contain:

        - Haiku `/dev` publishing
        - keyboard event queueing
        - Chromebook-specific key layout tables
*/

#include "CrosEcLpcTransport.h"

#include <KernelExport.h>

#include <string.h>

#include <lock.h>
#include <util/AutoLock.h>

#include "CrosEcDebug.h"
#include "CrosEcDefs.h"
#include "CrosEcProtocol.h"

#if defined(__i386__) || defined(__x86_64__)
#	include <arch/x86/arch_cpuasm.h>
#	define HAIKU_CROS_EC_LPC_SUPPORTED 1
#else
#	define HAIKU_CROS_EC_LPC_SUPPORTED 0
#endif

namespace {

static const uint16_t kMecEmiBase = CrosEc::kLpcAddrHostPacket;
/*
    Linux uses EC_MEMMAP_SIZE, 255 bytes, as the exclusive end of the MEC
    window. That leaves EC memmap offsets 0x00 through 0xfe addressable and
    avoids the ACPI I/O buffer limit at 256 bytes.
*/
static const uint16_t kMecWindowEnd = CrosEc::kLpcAddrMemmap
	+ CrosEc::kEcMemmapBytes;
static const uint16_t kMecEmiAddressLow = kMecEmiBase + 2;
static const uint16_t kMecEmiAddressHigh = kMecEmiBase + 3;
static const uint16_t kMecEmiDataBase = kMecEmiBase + 4;
static const uint16_t kMecEmiDataEnd = kMecEmiBase + 7;
static const uint8_t kMecAccessByte = 0x00;
static const uint8_t kMecAccessLongAutoIncrement = 0x03;
static const bigtime_t kCommandReadyTimeoutUs = 500000;
static const bigtime_t kCommandResponseTimeoutUs = 1000000;
static const bigtime_t kCommandResponseSettleUs = 250;

/*
    All instances share the physical EC registers and MEC address latch.
    Hold this lock for a complete command or memmap operation, and for any
    change to the cached probe state. Private bus helpers expect it held.
*/
static mutex sTransportLock = MUTEX_INITIALIZER("cros_ec lpc transport lock");


bool
LpcRangeContains(uint16_t base, size_t capacity, uint16_t address, size_t size)
{
	if (size == 0)
		return true;

	if (address < base)
		return false;

	size_t offset = static_cast<size_t>(address - base);
	if (offset >= capacity)
		return false;

	return size <= capacity - offset;
}


bool
LpcReadRangeAllowed(uint16_t address, size_t size)
{
	if (LpcRangeContains(CrosEc::kLpcAddrHostData, 1, address, size))
		return true;

	if (LpcRangeContains(CrosEc::kLpcAddrHostPacket,
			CrosEc::kLpcHostPacketBytes, address, size)) {
		return true;
	}

	return LpcRangeContains(CrosEc::kLpcAddrMemmap, CrosEc::kEcMemmapBytes,
		address, size);
}


bool
LpcWriteRangeAllowed(uint16_t address, size_t size)
{
	return LpcRangeContains(CrosEc::kLpcAddrHostPacket,
		CrosEc::kLpcHostPacketBytes, address, size);
}


bool
MecWindowContains(uint16_t address, size_t size)
{
	if (size == 0)
		return true;

	if (address < kMecEmiBase || address >= kMecWindowEnd)
		return false;

	return size <= static_cast<size_t>(kMecWindowEnd - address);
}


uint8_t
MecInitialAccessType(uint16_t offset, size_t size)
{
	/*
	    The MEC data ports are a four-byte latch. Long auto-increment
	    access is only safe when the EC address starts on a four-byte
	    boundary and there is at least one full word to transfer.
	*/
	if ((offset & 0x03) != 0 || size < 4)
		return kMecAccessByte;

	return kMecAccessLongAutoIncrement;
}


status_t
ResultToStatus(uint16_t result)
{
	switch (result) {
		case CrosEc::kResultSuccess:
			return B_OK;
		case CrosEc::kResultInvalidCommand:
		case CrosEc::kResultInvalidParam:
		case CrosEc::kResultInvalidVersion:
			return B_BAD_VALUE;
		case CrosEc::kResultAccessDenied:
			return B_PERMISSION_DENIED;
		case CrosEc::kResultInvalidResponse:
		case CrosEc::kResultInvalidChecksum:
			return B_BAD_DATA;
		case CrosEc::kResultInProgress:
		case CrosEc::kResultBusy:
			return B_BUSY;
		case CrosEc::kResultUnavailable:
		case CrosEc::kResultDupUnavailable:
			return B_WOULD_BLOCK;
		case CrosEc::kResultTimeout:
			return B_TIMED_OUT;
		case CrosEc::kResultOverflow:
		case CrosEc::kResultResponseTooBig:
			return B_BUFFER_OVERFLOW;
		case CrosEc::kResultInvalidHeader:
		case CrosEc::kResultRequestTruncated:
		case CrosEc::kResultInvalidHeaderVersion:
		case CrosEc::kResultInvalidHeaderCrc:
		case CrosEc::kResultInvalidDataCrc:
			return B_BAD_DATA;
		case CrosEc::kResultBusError:
			return B_IO_ERROR;
		default:
			return B_ERROR;
	}
}

} /* anonymous namespace */


void
CrosEcLpcTransport::Reset()
{
	MutexLocker locker(sTransportLock);
	fUseMecEmi = false;
	fProbed = false;
}


status_t
CrosEcLpcTransport::Probe()
{
	MutexLocker locker(sTransportLock);
	return _ProbeLocked();
}


status_t
CrosEcLpcTransport::_ProbeLocked()
{
#if !HAIKU_CROS_EC_LPC_SUPPORTED
	return B_NOT_SUPPORTED;
#else
	uint8_t memmap_id[2];

	if (fProbed)
		return B_OK;

	fUseMecEmi = false;

	/*
	    Linux probes the Microchip EMI window first and only falls back to
	    direct LPC memmap access if the EC signature is not visible there.

	    That order matters for bring-up tools because host commands must use
	    the same packet window selected during probing. A diagnostic command
	    sent before probing could otherwise scribble into the direct LPC
	    range on a MEC machine.
	*/
	status_t status = _ReadMecBytes(
		CrosEc::kLpcAddrMemmap + CrosEc::kMemmapIdOffset, memmap_id,
		sizeof(memmap_id));
	if (status != B_OK)
		return status;

	CROS_EC_TRACE("MEC EC memmap id %02x %02x\n",
		memmap_id[0], memmap_id[1]);

	if (memmap_id[0] == 'E' && memmap_id[1] == 'C') {
		fUseMecEmi = true;
		fProbed = true;
		CROS_EC_LOG("using MEC EMI EC memmap\n");
		return B_OK;
	}

	status = _ReadDirectBytes(
		CrosEc::kLpcAddrMemmap + CrosEc::kMemmapIdOffset, memmap_id,
		sizeof(memmap_id));
	if (status != B_OK)
		return status;

	CROS_EC_TRACE("direct EC memmap id %02x %02x\n",
		memmap_id[0], memmap_id[1]);

	if (memmap_id[0] != 'E' || memmap_id[1] != 'C') {
		CROS_EC_LOG("EC memmap signature not found\n");
		return B_ENTRY_NOT_FOUND;
	}

	fProbed = true;
	CROS_EC_LOG("using direct LPC EC memmap\n");
	return B_OK;
#endif
}


status_t
CrosEcLpcTransport::_EnsureProbedLocked()
{
	if (fProbed)
		return B_OK;

	return _ProbeLocked();
}


status_t
CrosEcLpcTransport::ReadMemmap(uint8_t offset, void* data, size_t data_size)
{
#if !HAIKU_CROS_EC_LPC_SUPPORTED
	(void)offset;
	(void)data;
	(void)data_size;
	return B_NOT_SUPPORTED;
#else
	if (data == nullptr && data_size > 0)
		return B_BAD_VALUE;

	if (data_size > CrosEc::kEcMemmapBytes)
		return B_BAD_VALUE;

	if (data_size > static_cast<size_t>(CrosEc::kEcMemmapBytes - offset))
		return B_BAD_VALUE;

	MutexLocker locker(sTransportLock);
	status_t status = _EnsureProbedLocked();
	if (status != B_OK)
		return status;

	return _ReadBytes(static_cast<uint16_t>(CrosEc::kLpcAddrMemmap + offset),
		static_cast<uint8_t*>(data), data_size);
#endif
}


status_t
CrosEcLpcTransport::Command(uint16_t command, uint8_t version,
	const void* out_data, size_t out_data_size, void* in_data,
	size_t in_data_capacity, size_t& actual_in_size, uint16_t& result)
{
	actual_in_size = 0;
	result = CrosEc::kResultError;

#if !HAIKU_CROS_EC_LPC_SUPPORTED
	(void)command;
	(void)version;
	(void)out_data;
	(void)out_data_size;
	(void)in_data;
	(void)in_data_capacity;
	return B_NOT_SUPPORTED;
#else
	/* Reject bad extents before probing can touch the MEC address latch. */
	if (out_data_size > CrosEc::kLpcHostPacketBytes
			- CrosEc::kProtocolHeaderBytes
		|| (out_data == nullptr && out_data_size > 0)
		|| in_data_capacity > CrosEc::kLpcHostPacketBytes
		|| (in_data == nullptr && in_data_capacity > 0)) {
		return B_BAD_VALUE;
	}

	MutexLocker locker(sTransportLock);
	status_t status = _EnsureProbedLocked();
	if (status != B_OK)
		return status;

	/*
	    Terra reports protocol 3 support in the EC memmap and responds to
	    GET_PROTOCOL_INFO over protocol 3.

	    Do not fall back to legacy protocol 2 automatically. A failed packet
	    transfer is transport evidence, not proof that the EC wants the
	    older command path, and the legacy HELLO probe has already been
	    shown to be unsafe on the real C202S bring-up machine.
	*/
	status = _CommandProtocol3(command, version, out_data,
		out_data_size, in_data, in_data_capacity, actual_in_size, result);
	return status;
#endif
}


status_t
CrosEcLpcTransport::_CommandProtocol3(uint16_t command, uint8_t version,
	const void* out_data, size_t out_data_size, void* in_data,
	size_t in_data_capacity, size_t& actual_in_size, uint16_t& result)
{
	actual_in_size = 0;
	result = CrosEc::kResultError;

#if !HAIKU_CROS_EC_LPC_SUPPORTED
	(void)command;
	(void)version;
	(void)out_data;
	(void)out_data_size;
	(void)in_data;
	(void)in_data_capacity;
	return B_NOT_SUPPORTED;
#else
	if (in_data_capacity > CrosEc::kLpcHostPacketBytes)
		return B_BAD_VALUE;

	if (in_data == nullptr && in_data_capacity > 0)
		return B_BAD_VALUE;

	uint8_t request[CrosEc::kLpcHostPacketBytes];
	uint8_t response[CrosEc::kLpcHostPacketBytes];
	size_t request_size = 0;

	CrosEc::CommandDescriptor descriptor;
	descriptor.command = command;
	descriptor.version = version;
	descriptor.out_data = out_data;
	descriptor.out_data_size = out_data_size;
	descriptor.expected_in_data_size = in_data_capacity;

	if (!CrosEc::PrepareHostCommandRequest(descriptor, request,
			sizeof(request), request_size)) {
		return B_BAD_VALUE;
	}

	if (request_size > sizeof(request))
		return B_BAD_VALUE;

	status_t status = _WaitForReady(kCommandReadyTimeoutUs);
	if (status != B_OK)
		return status;

	status = _WriteBytes(CrosEc::kLpcAddrHostPacket, request, request_size);
	if (status != B_OK)
		return status;

	out8(CrosEc::kCommandProtocol3, CrosEc::kLpcAddrHostCmd);

	snooze(kCommandResponseSettleUs);
	status = _WaitForReady(kCommandResponseTimeoutUs);
	if (status != B_OK)
		return status;

	memset(response, 0, sizeof(response));
	uint8_t host_result = 0;
	status = _ReadBytes(CrosEc::kLpcAddrHostData, &host_result,
		sizeof(host_result));
	if (status != B_OK)
		return status;

	if (host_result != CrosEc::kResultSuccess) {
		result = host_result;
		/* UNAVAILABLE is a normal empty FIFO response during polling. */
		CROS_EC_TRACE("command 0x%04x v%u host result %u\n",
			command, version, host_result);
		return ResultToStatus(host_result);
	}

	status = _ReadBytes(CrosEc::kLpcAddrHostPacket, response,
		CrosEc::kProtocolHeaderBytes);
	if (status != B_OK)
		return status;

	/*
	    Only use the unverified length to bound the packet read. Do not
	    expose it to callers or classify a caller-buffer overflow until
	    the complete response passes the portable parser's validation.
	*/
	size_t data_len = static_cast<size_t>(response[4])
		| (static_cast<size_t>(response[5]) << 8);
	if (data_len > sizeof(response) - CrosEc::kProtocolHeaderBytes) {
		CROS_EC_TRACE("command 0x%04x v%u response payload too large %lu\n",
			command, version, static_cast<unsigned long>(data_len));
		return B_BAD_DATA;
	}

	size_t total_size = CrosEc::kProtocolHeaderBytes + data_len;
	if (data_len > 0) {
		status = _ReadBytes(
			CrosEc::kLpcAddrHostPacket + CrosEc::kProtocolHeaderBytes,
			response + CrosEc::kProtocolHeaderBytes, data_len);
		if (status != B_OK)
			return status;
	}

	CrosEc::ParsedResponse parsed_response;
	if (!CrosEc::ParseHostCommandResponse(response, total_size,
			parsed_response)) {
		CROS_EC_TRACE("command 0x%04x v%u bad response "
			"%02x %02x %02x %02x %02x %02x %02x %02x\n",
			command, version, response[0], response[1], response[2],
			response[3], response[4], response[5], response[6],
			response[7]);
		return B_BAD_DATA;
	}

	result = parsed_response.result;
	actual_in_size = parsed_response.payload_size;

	if (parsed_response.payload_size > in_data_capacity) {
		CROS_EC_TRACE("command 0x%04x v%u payload too large %lu\n",
			command, version,
			static_cast<unsigned long>(parsed_response.payload_size));
		return B_BUFFER_OVERFLOW;
	}

	if (parsed_response.payload_size > 0) {
		memcpy(in_data, parsed_response.payload, parsed_response.payload_size);
	}

	return ResultToStatus(parsed_response.result);
#endif
}


status_t
CrosEcLpcTransport::QueryMatrixInfo(uint8_t& rows, uint8_t& cols)
{
	rows = 0;
	cols = 0;

	CrosEc::MkbpInfoParams params;
	params.info_type = CrosEc::kMkbpInfoKeyboard;
	params.event_type = CrosEc::kMkbpEventKeyMatrix;

	uint8_t response[sizeof(CrosEc::MkbpInfoResponse)] = {};

	size_t actual_size = 0;
	uint16_t result = CrosEc::kResultError;
	status_t status = Command(CrosEc::kCmdMkbpInfo, 1, &params, sizeof(params),
		response, sizeof(response), actual_size, result);
	if (status != B_OK) {
		CROS_EC_LOG("MKBP keyboard info failed, status %ld, "
			"result %u, size %lu\n", static_cast<long>(status), result,
			static_cast<unsigned long>(actual_size));
		return status;
	}

	if (actual_size != sizeof(response)) {
		CROS_EC_LOG("MKBP keyboard info invalid response size %lu\n",
			static_cast<unsigned long>(actual_size));
		return B_BAD_DATA;
	}

	/* The wire has two little endian uint32 values and one reserved byte. */
	uint32_t rows32 = 0;
	uint32_t cols32 = 0;
	if (!CrosEc::ReadLittleEndian32(response, sizeof(response), rows32)
		|| !CrosEc::ReadLittleEndian32(response + 4, sizeof(response) - 4,
			cols32)
		|| response[8] != 0) {
		return B_BAD_DATA;
	}

	/* Validate before narrowing so, for example, 264 rows cannot become 8. */
	if (rows32 == 0 || rows32 > CrosEc::kMaxKeyboardRows
		|| cols32 == 0 || cols32 > CrosEc::kMaxKeyboardColumns) {
		CROS_EC_LOG("unsupported MKBP matrix rows=%lu cols=%lu\n",
			static_cast<unsigned long>(rows32), static_cast<unsigned long>(cols32));
		return B_BAD_DATA;
	}

	rows = static_cast<uint8_t>(rows32);
	cols = static_cast<uint8_t>(cols32);
	CROS_EC_LOG("MKBP keyboard info rows=%u cols=%u\n",
		rows, cols);
	return B_OK;
}


status_t
CrosEcLpcTransport::ReadCurrentMatrix(uint8_t* matrix, size_t matrix_capacity,
	size_t& actual_size)
{
	actual_size = 0;

	if (matrix == nullptr || matrix_capacity == 0)
		return B_BAD_VALUE;

	CrosEc::MkbpInfoParams params;
	params.info_type = CrosEc::kMkbpInfoCurrent;
	params.event_type = CrosEc::kMkbpEventKeyMatrix;

	uint16_t result = CrosEc::kResultError;
	return Command(CrosEc::kCmdMkbpInfo, 1, &params, sizeof(params), matrix,
		matrix_capacity, actual_size, result);
}


status_t
CrosEcLpcTransport::ReadLegacyMatrix(uint8_t* matrix, size_t matrix_capacity,
	size_t& actual_size)
{
	actual_size = 0;

	if (matrix == nullptr || matrix_capacity == 0)
		return B_BAD_VALUE;

	uint16_t result = CrosEc::kResultError;
	return Command(CrosEc::kCmdMkbpState, 0, nullptr, 0, matrix,
		matrix_capacity, actual_size, result);
}


status_t
CrosEcLpcTransport::QueryMkbpEventMask(uint8_t event_type, uint32_t& mask)
{
	return _QueryMkbpUint32(CrosEc::kMkbpInfoSupported, event_type, mask);
}


status_t
CrosEcLpcTransport::ReadCurrentMkbpEventState(uint8_t event_type,
	uint32_t& state)
{
	return _QueryMkbpUint32(CrosEc::kMkbpInfoCurrent, event_type, state);
}


status_t
CrosEcLpcTransport::QueryCommandVersionMask(uint16_t command,
	uint32_t& version_mask)
{
	version_mask = 0;

	const uint8_t params[sizeof(CrosEc::GetCommandVersionsParamsV1)] = {
		static_cast<uint8_t>(command & 0xff),
		static_cast<uint8_t>((command >> 8) & 0xff)
	};
	size_t params_size = sizeof(CrosEc::GetCommandVersionsParamsV0);
	uint8_t version = 0;

	if (command > 0xff) {
		params_size = sizeof(CrosEc::GetCommandVersionsParamsV1);
		version = 1;
	}

	uint8_t response[sizeof(CrosEc::GetCommandVersionsResponse)] = {};

	size_t actual_size = 0;
	uint16_t result = CrosEc::kResultError;
	status_t status = Command(CrosEc::kCmdGetCmdVersions, version, params,
		params_size, response, sizeof(response), actual_size, result);
	if (status != B_OK)
		return status;

	if (actual_size != sizeof(response))
		return B_BAD_DATA;

	if (!CrosEc::ReadLittleEndian32(response, actual_size, version_mask))
		return B_BAD_DATA;

	return B_OK;
}


status_t
CrosEcLpcTransport::DetectMkbpEventVersion(uint8_t& version)
{
	version = 0;

	uint32_t version_mask = 0;
	status_t status = QueryCommandVersionMask(CrosEc::kCmdGetNextEvent,
		version_mask);
	if (status != B_OK)
		return status;

	if (!CrosEc::HighestSupportedVersion(version_mask,
			CrosEc::kMaxMkbpEventVersion, version)) {
		return B_NOT_SUPPORTED;
	}

	return B_OK;
}


status_t
CrosEcLpcTransport::ReadNextMkbpEvent(uint8_t version, uint8_t& event_type,
	bool& has_more_events, uint8_t* payload, size_t payload_capacity,
	size_t& payload_size)
{
	event_type = 0;
	has_more_events = false;
	payload_size = 0;

	if (version > CrosEc::kMaxMkbpEventVersion)
		return B_NOT_SUPPORTED;

	/*
	    Linux get_next_event() selects the v0, v1 (also used by v2), or v3
	    response union. These are capacities, not exact event lengths: the
	    EC sends only the data for the returned type. Reserve the full union
	    before issuing this command because reading it consumes a FIFO entry.
	*/
	size_t data_capacity = CrosEc::kMaxMkbpEventDataBytes;
	if (version == 0)
		data_capacity = CrosEc::kMkbpEventDataBytesV0;
	else if (version < 3)
		data_capacity = CrosEc::kMkbpEventDataBytesV1;

	if (payload == nullptr || payload_capacity < data_capacity)
		return B_BAD_VALUE;

	uint8_t response[1 + CrosEc::kMaxMkbpEventDataBytes];
	memset(response, 0, sizeof(response));

	size_t actual_size = 0;
	uint16_t result = CrosEc::kResultError;
	status_t status = Command(CrosEc::kCmdGetNextEvent, version, nullptr, 0,
		response, 1 + data_capacity, actual_size, result);
	if (status != B_OK)
		return status;

	CrosEc::MkbpParsedEvent parsed_event;
	if (!CrosEc::ParseMkbpEventPayload(response, actual_size, parsed_event))
		return B_BAD_DATA;

	if (parsed_event.payload_size > payload_capacity)
		return B_BUFFER_OVERFLOW;

	event_type = parsed_event.event_type;
	has_more_events = parsed_event.has_more_events;
	payload_size = parsed_event.payload_size;
	if (payload_size > 0)
		memcpy(payload, parsed_event.payload, payload_size);

	return B_OK;
}


status_t
CrosEcLpcTransport::_QueryMkbpUint32(uint8_t info_type, uint8_t event_type,
	uint32_t& value)
{
	value = 0;

	CrosEc::MkbpInfoParams params;
	params.info_type = info_type;
	params.event_type = event_type;

	uint8_t response[CrosEc::kMkbpUint32PayloadBytes];
	memset(response, 0, sizeof(response));

	size_t actual_size = 0;
	uint16_t result = CrosEc::kResultError;
	status_t status = Command(CrosEc::kCmdMkbpInfo, 1, &params, sizeof(params),
		response, sizeof(response), actual_size, result);

	if (status != B_OK) {
		/*
		    Older EC firmware can reject MKBP info requests for event
		    classes it does not implement. Treat that as "not present" so
		    keyboard bring-up still works on boards without extra controls.
		*/
		if (result == CrosEc::kResultInvalidCommand
			|| result == CrosEc::kResultInvalidParam
			|| result == CrosEc::kResultInvalidVersion) {
			return B_OK;
		}

		return status;
	}

	if (actual_size != sizeof(response))
		return B_BAD_DATA;

	if (!CrosEc::ReadLittleEndian32(response, actual_size, value))
		return B_BAD_DATA;

	return B_OK;
}


status_t
CrosEcLpcTransport::_WaitForReady(bigtime_t timeout_us)
{
#if !HAIKU_CROS_EC_LPC_SUPPORTED
	(void)timeout_us;
	return B_NOT_SUPPORTED;
#else
	bigtime_t deadline = system_time() + timeout_us;

	while (system_time() < deadline) {
		uint8_t status = in8(CrosEc::kLpcAddrHostCmd);
		if ((status & CrosEc::kLpcStatusBusyMask) == 0)
			return B_OK;

		snooze(50);
	}

	return B_TIMED_OUT;
#endif
}


status_t
CrosEcLpcTransport::_ReadBytes(uint16_t address, uint8_t* buffer,
	size_t size) const
{
	if (buffer == nullptr && size > 0)
		return B_BAD_VALUE;

	if (!LpcReadRangeAllowed(address, size)) {
		CROS_EC_LOG("refusing LPC read address=0x%04x "
			"size=%lu\n", address, static_cast<unsigned long>(size));
		return B_BAD_VALUE;
	}

	if (fUseMecEmi)
		return _ReadMecBytes(address, buffer, size);

	return _ReadDirectBytes(address, buffer, size);
}


status_t
CrosEcLpcTransport::_WriteBytes(uint16_t address, const uint8_t* buffer,
	size_t size) const
{
	if (buffer == nullptr && size > 0)
		return B_BAD_VALUE;

	if (!LpcWriteRangeAllowed(address, size)) {
		CROS_EC_LOG("refusing LPC write address=0x%04x "
			"size=%lu\n", address, static_cast<unsigned long>(size));
		return B_BAD_VALUE;
	}

	if (fUseMecEmi)
		return _WriteMecBytes(address, buffer, size);

	return _WriteDirectBytes(address, buffer, size);
}


status_t
CrosEcLpcTransport::_ReadDirectBytes(uint16_t address, uint8_t* buffer,
	size_t size) const
{
#if HAIKU_CROS_EC_LPC_SUPPORTED
	if (buffer == nullptr && size > 0)
		return B_BAD_VALUE;

	if (!LpcReadRangeAllowed(address, size))
		return B_BAD_VALUE;

	/* The allowed windows keep every address within the 16-bit I/O space. */
	for (size_t index = 0; index < size; index++)
		buffer[index] = in8(static_cast<uint16_t>(address + index));

	return B_OK;
#else
	(void)address;
	(void)buffer;
	(void)size;
	return B_NOT_SUPPORTED;
#endif
}


status_t
CrosEcLpcTransport::_WriteDirectBytes(uint16_t address, const uint8_t* buffer,
	size_t size) const
{
#if HAIKU_CROS_EC_LPC_SUPPORTED
	if (buffer == nullptr && size > 0)
		return B_BAD_VALUE;

	if (!LpcWriteRangeAllowed(address, size))
		return B_BAD_VALUE;

	for (size_t index = 0; index < size; index++)
		out8(buffer[index], static_cast<uint16_t>(address + index));

	return B_OK;
#else
	(void)address;
	(void)buffer;
	(void)size;
	return B_NOT_SUPPORTED;
#endif
}


status_t
CrosEcLpcTransport::_ReadMecBytes(uint16_t address, uint8_t* buffer,
	size_t size) const
{
#if HAIKU_CROS_EC_LPC_SUPPORTED
	if (buffer == nullptr && size > 0)
		return B_BAD_VALUE;

	if (!LpcReadRangeAllowed(address, size))
		return B_BAD_VALUE;

	if (size == 0)
		return B_OK;

	if (!MecWindowContains(address, size)) {
		return _ReadDirectBytes(address, buffer, size);
	}

	uint16_t offset = static_cast<uint16_t>(address - kMecEmiBase);
	uint8_t access_type = MecInitialAccessType(offset, size);
	_SetMecOffset(offset, access_type);

	size_t index = 0;
	uint16_t data_port = static_cast<uint16_t>(kMecEmiDataBase
		+ (offset & 0x03));

	while (index < size) {
		while (data_port <= kMecEmiDataEnd) {
			buffer[index] = in8(data_port);
			data_port++;
			index++;
			offset++;

			if (index == size)
				return B_OK;
		}

		if (access_type != kMecAccessLongAutoIncrement) {
			access_type = kMecAccessLongAutoIncrement;
			_SetMecOffset(offset, access_type);
		}

		data_port = kMecEmiDataBase;
	}

	return B_OK;
#else
	(void)address;
	(void)buffer;
	(void)size;
	return B_NOT_SUPPORTED;
#endif
}


status_t
CrosEcLpcTransport::_WriteMecBytes(uint16_t address, const uint8_t* buffer,
	size_t size) const
{
#if HAIKU_CROS_EC_LPC_SUPPORTED
	if (buffer == nullptr && size > 0)
		return B_BAD_VALUE;

	if (!LpcWriteRangeAllowed(address, size))
		return B_BAD_VALUE;

	if (size == 0)
		return B_OK;

	if (!MecWindowContains(address, size)) {
		return _WriteDirectBytes(address, buffer, size);
	}

	uint16_t offset = static_cast<uint16_t>(address - kMecEmiBase);
	uint8_t access_type = MecInitialAccessType(offset, size);
	_SetMecOffset(offset, access_type);

	size_t index = 0;
	uint16_t data_port = static_cast<uint16_t>(kMecEmiDataBase
		+ (offset & 0x03));

	while (index < size) {
		while (data_port <= kMecEmiDataEnd) {
			out8(buffer[index], data_port);
			data_port++;
			index++;
			offset++;

			if (index == size)
				return B_OK;
		}

		uint8_t next_access_type = kMecAccessLongAutoIncrement;
		if (size - index < 4)
			next_access_type = kMecAccessByte;

		if (next_access_type != access_type
			|| access_type != kMecAccessLongAutoIncrement) {
			access_type = next_access_type;
			_SetMecOffset(offset, access_type);
		}

		data_port = kMecEmiDataBase;
	}

	return B_OK;
#else
	(void)address;
	(void)buffer;
	(void)size;
	return B_NOT_SUPPORTED;
#endif
}


void
CrosEcLpcTransport::_SetMecOffset(uint16_t offset, uint8_t access_type) const
{
#if HAIKU_CROS_EC_LPC_SUPPORTED
	out8(static_cast<uint8_t>((offset & 0x00fc) | access_type),
		kMecEmiAddressLow);
	out8(static_cast<uint8_t>((offset >> 8) & 0x7f), kMecEmiAddressHigh);
#else
	(void)offset;
	(void)access_type;
#endif
}

/* end of CrosEcLpcTransport.cpp */
