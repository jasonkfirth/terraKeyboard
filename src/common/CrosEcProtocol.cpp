/*
    Project: Haiku ChromeOS EC Port
    --------------------------------

    File: CrosEcProtocol.cpp

    Purpose:

        Implement Linux-independent packet handling for ChromeOS EC host
        commands.

    Responsibilities:

        - build version 3 request packets
        - verify response headers and checksums
        - return a simple parsed payload view to callers

    This file intentionally does NOT contain:

        - transport retries
        - interrupt handling
        - Haiku-specific driver code
*/

#include "CrosEcProtocol.h"

#include <string.h>

namespace CrosEc {

/* ------------------------------------------------------------------------- */
/* Local helpers                                                             */
/* ------------------------------------------------------------------------- */

static bool
HeaderFits(size_t payload_size, size_t buffer_size)
{
	if (buffer_size < kProtocolHeaderBytes)
		return false;

	if (payload_size > buffer_size - kProtocolHeaderBytes)
		return false;

	return true;
}


/*
    Callers check the complete header extent before using these helpers.
    Access individual bytes because transport buffers need not be aligned,
    and the EC wire order is little endian regardless of the host CPU.
*/
static uint16_t
ReadLittleEndian16(const uint8_t* bytes)
{
	return static_cast<uint16_t>(static_cast<uint16_t>(bytes[0])
		| (static_cast<uint16_t>(bytes[1]) << 8));
}


static void
WriteLittleEndian16(uint16_t value, uint8_t* bytes)
{
	bytes[0] = static_cast<uint8_t>(value & 0xff);
	bytes[1] = static_cast<uint8_t>((value >> 8) & 0xff);
}

/* ------------------------------------------------------------------------- */
/* Protocol helpers                                                          */
/* ------------------------------------------------------------------------- */

uint8_t
ComputeChecksum(const uint8_t* bytes, size_t size)
{
	uint8_t checksum = 0;

	for (size_t index = 0; index < size; index++)
		checksum = static_cast<uint8_t>(checksum + bytes[index]);

	return checksum;
}


bool
PrepareHostCommandRequest(const CommandDescriptor& command,
	uint8_t* buffer, size_t buffer_size, size_t& request_size)
{
	/* A failed preparation must not leave a previous packet ready to send. */
	request_size = 0;

	if (buffer == nullptr)
		return false;

	if (command.out_data_size > UINT16_MAX)
		return false;

	if (!HeaderFits(command.out_data_size, buffer_size))
		return false;

	if (command.out_data_size > 0 && command.out_data == nullptr)
		return false;

	/*
	    Copy first so callers may reuse storage within the packet buffer for
	    the payload, including bytes which will become the request header.
	*/
	if (command.out_data_size > 0) {
		memmove(buffer + kProtocolHeaderBytes, command.out_data,
			command.out_data_size);
	}

	buffer[0] = kHostRequestVersion;
	buffer[1] = 0;
	WriteLittleEndian16(command.command, buffer + 2);
	buffer[4] = command.version;
	buffer[5] = 0;
	WriteLittleEndian16(static_cast<uint16_t>(command.out_data_size),
		buffer + 6);

	request_size = kProtocolHeaderBytes + command.out_data_size;
	buffer[1] = static_cast<uint8_t>(
		0 - ComputeChecksum(buffer, request_size));

	return true;
}


bool
ParseHostCommandResponse(const uint8_t* buffer, size_t buffer_size,
	ParsedResponse& response)
{
	/* Invalidate both the old payload view and its successful result. */
	response.result = kResultInvalidResponse;
	response.payload = nullptr;
	response.payload_size = 0;

	if (buffer == nullptr)
		return false;

	if (buffer_size < kProtocolHeaderBytes)
		return false;

	if (buffer[0] != kHostResponseVersion)
		return false;

	if (ReadLittleEndian16(buffer + 6) != 0)
		return false;

	size_t payload_size = ReadLittleEndian16(buffer + 4);
	if (!HeaderFits(payload_size, buffer_size))
		return false;

	/* The transport may supply padding beyond the declared packet length. */
	size_t total_size = kProtocolHeaderBytes + payload_size;
	if (ComputeChecksum(buffer, total_size) != 0)
		return false;

	response.result = ReadLittleEndian16(buffer + 2);
	response.payload = buffer + kProtocolHeaderBytes;
	response.payload_size = payload_size;
	return true;
}


bool
HasSuccessfulResult(const ParsedResponse& response)
{
	return response.result == kResultSuccess;
}


bool
ParseMkbpEventPayload(const uint8_t* buffer, size_t buffer_size,
	MkbpParsedEvent& event)
{
	/* A rejected event must not expose data from the previous FIFO read. */
	event.raw_event_type = 0;
	event.event_type = 0;
	event.has_more_events = false;
	event.payload = nullptr;
	event.payload_size = 0;

	if (buffer == nullptr)
		return false;

	if (buffer_size < 1)
		return false;

	size_t payload_size = buffer_size - 1;
	if (payload_size > kMaxMkbpEventDataBytes)
		return false;

	event.raw_event_type = buffer[0];
	event.event_type = static_cast<uint8_t>(
		buffer[0] & kMkbpEventTypeMask);
	event.has_more_events = (buffer[0] & kMkbpHasMoreEvents) != 0;
	event.payload = buffer + 1;
	event.payload_size = payload_size;
	return true;
}


bool
ReadLittleEndian32(const uint8_t* bytes, size_t size, uint32_t& value)
{
	if (bytes == nullptr)
		return false;

	if (size < kMkbpUint32PayloadBytes)
		return false;

	value = static_cast<uint32_t>(bytes[0])
		| (static_cast<uint32_t>(bytes[1]) << 8)
		| (static_cast<uint32_t>(bytes[2]) << 16)
		| (static_cast<uint32_t>(bytes[3]) << 24);
	return true;
}


bool
WriteLittleEndian32(uint32_t value, uint8_t* bytes, size_t size)
{
	if (bytes == nullptr)
		return false;

	if (size < kMkbpUint32PayloadBytes)
		return false;

	bytes[0] = static_cast<uint8_t>(value & 0xff);
	bytes[1] = static_cast<uint8_t>((value >> 8) & 0xff);
	bytes[2] = static_cast<uint8_t>((value >> 16) & 0xff);
	bytes[3] = static_cast<uint8_t>((value >> 24) & 0xff);
	return true;
}


bool
DecodeMkbpUint32Payload(const MkbpParsedEvent& event,
	uint8_t expected_event_type, uint32_t& value)
{
	if (event.event_type != expected_event_type)
		return false;

	return ReadLittleEndian32(event.payload, event.payload_size, value);
}


bool
HighestSupportedVersion(uint32_t version_mask, uint8_t max_version,
	uint8_t& version)
{
	if (version_mask == 0)
		return false;

	/* A sparse mask does not imply support for the versions between bits. */
	for (uint8_t candidate = 32; candidate > 0; candidate--) {
		uint8_t current = static_cast<uint8_t>(candidate - 1);
		if (current > max_version)
			continue;

		uint32_t current_mask = 1U;
		current_mask <<= current;
		if ((version_mask & current_mask) != 0) {
			version = current;
			return true;
		}
	}

	return false;
}

} /* namespace CrosEc */

/* end of CrosEcProtocol.cpp */
