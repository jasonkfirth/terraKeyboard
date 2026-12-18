/*
    Project: Haiku ChromeOS EC Port
    --------------------------------

    File: CrosEcProtocol.h

    Purpose:

        Provide small helpers for building and validating ChromeOS EC host
        command packets outside of Linux.

    Responsibilities:

        - prepare host protocol version 3 requests
        - validate host protocol version 3 responses
        - keep checksum and header handling in one place
        - parse generic MKBP event envelopes

    This file intentionally does NOT contain:

        - bus transfer code
        - retry logic tied to a specific operating system
        - keyboard matrix decoding
        - operating system event injection
*/

#ifndef HAIKU_CROS_EC_PROTOCOL_H
#define HAIKU_CROS_EC_PROTOCOL_H

#include <stddef.h>
#include <stdint.h>

#include "CrosEcDefs.h"

namespace CrosEc {

/* ------------------------------------------------------------------------- */
/* Request and response descriptions                                         */
/* ------------------------------------------------------------------------- */

struct CommandDescriptor {
	uint16_t command;
	uint8_t version;
	const void* out_data;
	size_t out_data_size;
	size_t expected_in_data_size;
};

struct ParsedResponse {
	uint16_t result;
	const uint8_t* payload;
	size_t payload_size;
};

struct MkbpParsedEvent {
	uint8_t raw_event_type;
	uint8_t event_type;
	bool has_more_events;
	const uint8_t* payload;
	size_t payload_size;
};

/* ------------------------------------------------------------------------- */
/* Protocol helpers                                                          */
/* ------------------------------------------------------------------------- */

uint8_t
ComputeChecksum(const uint8_t* bytes, size_t size);

bool
PrepareHostCommandRequest(const CommandDescriptor& command,
	uint8_t* buffer, size_t buffer_size, size_t& request_size);

bool
ParseHostCommandResponse(const uint8_t* buffer, size_t buffer_size,
	ParsedResponse& response);

bool
HasSuccessfulResult(const ParsedResponse& response);

bool
ParseMkbpEventPayload(const uint8_t* buffer, size_t buffer_size,
	MkbpParsedEvent& event);

bool
ReadLittleEndian32(const uint8_t* bytes, size_t size, uint32_t& value);

bool
WriteLittleEndian32(uint32_t value, uint8_t* bytes, size_t size);

bool
DecodeMkbpUint32Payload(const MkbpParsedEvent& event,
	uint8_t expected_event_type, uint32_t& value);

bool
HighestSupportedVersion(uint32_t version_mask, uint8_t max_version,
	uint8_t& version);

} /* namespace CrosEc */

#endif /* HAIKU_CROS_EC_PROTOCOL_H */

/* end of CrosEcProtocol.h */
