/*
    Project: Haiku ChromeOS EC Port
    --------------------------------

    File: CrosEcProtocolTests.cpp

    Purpose:

        Validate ChromeOS EC host command packet construction and response
        parsing.

    Responsibilities:

        - test request header encoding
        - test request checksum handling
        - test response validation and error cases

    This file intentionally does NOT contain:

        - keyboard matrix tests
        - Haiku driver integration tests
        - real transport I/O
*/

#include "CrosEcTestHelpers.h"
#include "TestFramework.h"

#include <limits>
#include <vector>

/* ------------------------------------------------------------------------- */
/* Response validation helpers                                               */
/* ------------------------------------------------------------------------- */

static void
UpdateResponseChecksum(std::vector<uint8_t>& bytes)
{
	/* Keep malformed-header tests independent of checksum rejection. */
	bytes[1] = 0;
	bytes[1] = static_cast<uint8_t>(
		0 - CrosEc::ComputeChecksum(&bytes[0], bytes.size()));
}


static void
AssertInvalidResponse(const CrosEc::ParsedResponse& response)
{
	TEST_ASSERT_EQ(response.result, CrosEc::kResultInvalidResponse);
	TEST_ASSERT(response.payload == nullptr);
	TEST_ASSERT_EQ(response.payload_size, static_cast<size_t>(0));
	TEST_ASSERT(!CrosEc::HasSuccessfulResult(response));
}

/* ------------------------------------------------------------------------- */
/* Request encoding and limits                                               */
/* ------------------------------------------------------------------------- */

TEST_CASE(Protocol_RequestWithPayloadHasValidHeaderAndChecksum)
{
	uint8_t payload[] = { 0x10, 0x20, 0x30 };
	uint8_t bytes[64] = {};
	size_t request_size = 0;

	CrosEc::CommandDescriptor descriptor;
	descriptor.command = CrosEc::kCmdMkbpInfo;
	descriptor.version = 1;
	descriptor.out_data = payload;
	descriptor.out_data_size = sizeof(payload);
	descriptor.expected_in_data_size = 9;

	TEST_ASSERT(CrosEc::PrepareHostCommandRequest(descriptor, bytes,
		sizeof(bytes), request_size));
	TEST_ASSERT_EQ(request_size,
		sizeof(CrosEc::HostRequest) + sizeof(payload));

	const uint8_t expected_header[] = {
		0x03, 0x38, 0x61, 0x00, 0x01, 0x00, 0x03, 0x00
	};
	TEST_ASSERT_EQ(memcmp(bytes, expected_header, sizeof(expected_header)), 0);
	TEST_ASSERT_EQ(CrosEc::ComputeChecksum(bytes, request_size), 0);
	TEST_ASSERT_EQ(bytes[sizeof(CrosEc::HostRequest)], payload[0]);
	TEST_ASSERT_EQ(bytes[sizeof(CrosEc::HostRequest) + 2], payload[2]);
}


TEST_CASE(Protocol_RequestWithoutPayloadHasHeaderOnly)
{
	uint8_t bytes[CrosEc::kProtocolHeaderBytes] = {};
	size_t request_size = 0;

	CrosEc::CommandDescriptor descriptor;
	descriptor.command = CrosEc::kCmdGetNextEvent;
	descriptor.version = 0;
	descriptor.out_data = nullptr;
	descriptor.out_data_size = 0;
	descriptor.expected_in_data_size = 0;

	TEST_ASSERT(CrosEc::PrepareHostCommandRequest(descriptor, bytes,
		sizeof(bytes), request_size));
	TEST_ASSERT_EQ(request_size, sizeof(CrosEc::HostRequest));
	TEST_ASSERT_EQ(CrosEc::ComputeChecksum(bytes, request_size), 0);
	TEST_ASSERT_EQ(bytes[1], 0x96);
}


TEST_CASE(Protocol_RejectsNullPayloadWhenSizeIsNonZero)
{
	uint8_t bytes[64];
	memset(bytes, 0xa5, sizeof(bytes));
	size_t request_size = sizeof(bytes);

	CrosEc::CommandDescriptor descriptor;
	descriptor.command = CrosEc::kCmdMkbpInfo;
	descriptor.version = 1;
	descriptor.out_data = nullptr;
	descriptor.out_data_size = 2;
	descriptor.expected_in_data_size = 0;

	TEST_ASSERT(!CrosEc::PrepareHostCommandRequest(descriptor, bytes,
		sizeof(bytes), request_size));
	TEST_ASSERT_EQ(request_size, static_cast<size_t>(0));
	for (size_t index = 0; index < sizeof(bytes); index++)
		TEST_ASSERT_EQ(bytes[index], 0xa5);
}


TEST_CASE(Protocol_RejectsTooSmallOutputBuffer)
{
	uint8_t bytes[CrosEc::kProtocolHeaderBytes] = {};

	CrosEc::CommandDescriptor descriptor;
	descriptor.command = CrosEc::kCmdMkbpInfo;
	descriptor.version = 1;
	descriptor.out_data = nullptr;
	descriptor.out_data_size = 0;
	descriptor.expected_in_data_size = 0;

	for (size_t size = 0; size < sizeof(bytes); size++) {
		size_t request_size = sizeof(bytes);
		TEST_ASSERT(!CrosEc::PrepareHostCommandRequest(descriptor, bytes,
			size, request_size));
		TEST_ASSERT_EQ(request_size, static_cast<size_t>(0));
	}
}


TEST_CASE(Protocol_RejectsOversizedPayloadBeforeHeaderTruncation)
{
	std::vector<uint8_t> payload(
		static_cast<size_t>(std::numeric_limits<uint16_t>::max()) + 1, 0);
	std::vector<uint8_t> bytes(sizeof(CrosEc::HostRequest) + payload.size(), 0);
	size_t request_size = bytes.size();

	CrosEc::CommandDescriptor descriptor;
	descriptor.command = CrosEc::kCmdMkbpInfo;
	descriptor.version = 1;
	descriptor.out_data = &payload[0];
	descriptor.out_data_size = payload.size();
	descriptor.expected_in_data_size = 0;

	TEST_ASSERT(!CrosEc::PrepareHostCommandRequest(descriptor, &bytes[0],
		bytes.size(), request_size));
	TEST_ASSERT_EQ(request_size, static_cast<size_t>(0));
}


TEST_CASE(Protocol_RequestEncodesLittleEndianFieldsAtUnalignedAddress)
{
	/* Distinct high and low bytes catch host-order command and length writes. */
	const size_t payload_size = 0x0102;
	uint8_t payload[payload_size];
	memset(payload, 0x9a, sizeof(payload));
	alignas(uint32_t) uint8_t storage[CrosEc::kProtocolHeaderBytes
		+ payload_size + 2];
	memset(storage, 0xa5, sizeof(storage));
	uint8_t* bytes = storage + 1;
	size_t request_size = 0;
	CrosEc::CommandDescriptor descriptor = {
		0x1234, 0x56, payload, sizeof(payload), 0
	};

	TEST_ASSERT(CrosEc::PrepareHostCommandRequest(descriptor, bytes,
		sizeof(storage) - 2, request_size));
	TEST_ASSERT_EQ(request_size, CrosEc::kProtocolHeaderBytes + payload_size);
	TEST_ASSERT_EQ(bytes[0], 0x03);
	TEST_ASSERT_EQ(bytes[2], 0x34);
	TEST_ASSERT_EQ(bytes[3], 0x12);
	TEST_ASSERT_EQ(bytes[4], 0x56);
	TEST_ASSERT_EQ(bytes[5], 0x00);
	TEST_ASSERT_EQ(bytes[6], 0x02);
	TEST_ASSERT_EQ(bytes[7], 0x01);
	TEST_ASSERT_EQ(memcmp(bytes + CrosEc::kProtocolHeaderBytes, payload,
		sizeof(payload)), 0);
	TEST_ASSERT_EQ(CrosEc::ComputeChecksum(bytes, request_size), 0);
	TEST_ASSERT_EQ(storage[0], 0xa5);
	TEST_ASSERT_EQ(storage[sizeof(storage) - 1], 0xa5);
}


TEST_CASE(Protocol_RequestAcceptsMaximumWirePayload)
{
	std::vector<uint8_t> payload(std::numeric_limits<uint16_t>::max(), 0xa5);
	std::vector<uint8_t> bytes(CrosEc::kProtocolHeaderBytes + payload.size(), 0);
	size_t request_size = 0;
	CrosEc::CommandDescriptor descriptor = {
		0xffff, 0xff, &payload[0], payload.size(), 0
	};

	TEST_ASSERT(CrosEc::PrepareHostCommandRequest(descriptor, &bytes[0],
		bytes.size(), request_size));
	TEST_ASSERT_EQ(request_size, bytes.size());
	TEST_ASSERT_EQ(bytes[2], 0xff);
	TEST_ASSERT_EQ(bytes[3], 0xff);
	TEST_ASSERT_EQ(bytes[4], 0xff);
	TEST_ASSERT_EQ(bytes[6], 0xff);
	TEST_ASSERT_EQ(bytes[7], 0xff);
	TEST_ASSERT_EQ(memcmp(&bytes[CrosEc::kProtocolHeaderBytes], &payload[0],
		payload.size()), 0);
	TEST_ASSERT_EQ(CrosEc::ComputeChecksum(&bytes[0], bytes.size()), 0);
}


TEST_CASE(Protocol_RequestCopiesOverlappingPayloadBeforeWritingHeader)
{
	const size_t payload_offsets[] = { 0, 8, 9 };
	for (size_t offset : payload_offsets) {
		uint8_t bytes[32];
		for (size_t index = 0; index < sizeof(bytes); index++)
			bytes[index] = static_cast<uint8_t>(0x80 + index);
		uint8_t expected[12];
		memcpy(expected, bytes + offset, sizeof(expected));
		size_t request_size = 0;
		CrosEc::CommandDescriptor descriptor = {
			0x1234, 3, bytes + offset, sizeof(expected), 0
		};

		TEST_ASSERT(CrosEc::PrepareHostCommandRequest(descriptor, bytes,
			sizeof(bytes), request_size));
		TEST_ASSERT_EQ(request_size,
			CrosEc::kProtocolHeaderBytes + sizeof(expected));
		TEST_ASSERT_EQ(memcmp(bytes + CrosEc::kProtocolHeaderBytes, expected,
			sizeof(expected)), 0);
		TEST_ASSERT_EQ(CrosEc::ComputeChecksum(bytes, request_size), 0);
		for (size_t index = request_size; index < sizeof(bytes); index++)
			TEST_ASSERT_EQ(bytes[index], static_cast<uint8_t>(0x80 + index));
	}
}


TEST_CASE(Protocol_RejectsNullRequestBufferAndClearsPreviousSize)
{
	uint8_t bytes[CrosEc::kProtocolHeaderBytes] = {};
	size_t request_size = 0;
	CrosEc::CommandDescriptor descriptor = {};

	TEST_ASSERT(CrosEc::PrepareHostCommandRequest(descriptor, bytes,
		sizeof(bytes), request_size));
	TEST_ASSERT(!CrosEc::PrepareHostCommandRequest(descriptor, nullptr,
		sizeof(bytes), request_size));
	TEST_ASSERT_EQ(request_size, static_cast<size_t>(0));
}


TEST_CASE(Protocol_RejectsTruncatedRequestPayloadWithoutChangingBuffer)
{
	uint8_t payload[] = { 0x11, 0x22, 0x33 };
	uint8_t bytes[CrosEc::kProtocolHeaderBytes + sizeof(payload)];
	memset(bytes, 0xa5, sizeof(bytes));
	size_t request_size = sizeof(bytes);
	CrosEc::CommandDescriptor descriptor = {
		CrosEc::kCmdMkbpInfo, 0, payload, sizeof(payload), 0
	};

	TEST_ASSERT(!CrosEc::PrepareHostCommandRequest(descriptor, bytes,
		sizeof(bytes) - 1, request_size));
	TEST_ASSERT_EQ(request_size, static_cast<size_t>(0));
	for (size_t index = 0; index < sizeof(bytes); index++)
		TEST_ASSERT_EQ(bytes[index], 0xa5);
}


TEST_CASE(Protocol_RejectsSizeTMaximumRequestPayloadBeforeArithmetic)
{
	uint8_t payload = 0x55;
	uint8_t bytes[CrosEc::kProtocolHeaderBytes] = {};
	size_t request_size = sizeof(bytes);
	CrosEc::CommandDescriptor descriptor = {
		CrosEc::kCmdMkbpInfo, 0, &payload,
		std::numeric_limits<size_t>::max(), 0
	};

	TEST_ASSERT(!CrosEc::PrepareHostCommandRequest(descriptor, bytes,
		sizeof(bytes), request_size));
	TEST_ASSERT_EQ(request_size, static_cast<size_t>(0));
	for (size_t index = 0; index < sizeof(bytes); index++)
		TEST_ASSERT_EQ(bytes[index], 0);
}

/* ------------------------------------------------------------------------- */
/* Response decoding and malformed packets                                   */
/* ------------------------------------------------------------------------- */

TEST_CASE(Protocol_ParsesSuccessfulResponse)
{
	uint8_t payload[] = { 0x41, 0x42, 0x43, 0x44 };
	std::vector<uint8_t> bytes = CrosEcTest::BuildHostResponsePacket(
		CrosEc::kResultSuccess, payload, sizeof(payload));
	CrosEc::ParsedResponse response = {};

	TEST_ASSERT(CrosEc::ParseHostCommandResponse(&bytes[0], bytes.size(),
		response));
	TEST_ASSERT_EQ(response.result, CrosEc::kResultSuccess);
	TEST_ASSERT_EQ(response.payload_size, sizeof(payload));
	TEST_ASSERT_EQ(response.payload[0], payload[0]);
	TEST_ASSERT_EQ(response.payload[3], payload[3]);
	TEST_ASSERT(CrosEc::HasSuccessfulResult(response));
}


TEST_CASE(Protocol_RejectsWrongResponseVersion)
{
	uint8_t payload[] = { 0x01 };
	std::vector<uint8_t> bytes = CrosEcTest::BuildHostResponsePacket(
		CrosEc::kResultSuccess, payload, sizeof(payload));
	CrosEc::ParsedResponse response = {};

	TEST_ASSERT(CrosEc::ParseHostCommandResponse(&bytes[0], bytes.size(),
		response));
	bytes[0] = 2;
	UpdateResponseChecksum(bytes);
	TEST_ASSERT_EQ(CrosEc::ComputeChecksum(&bytes[0], bytes.size()), 0);
	TEST_ASSERT(!CrosEc::ParseHostCommandResponse(&bytes[0], bytes.size(),
		response));
	AssertInvalidResponse(response);
}


TEST_CASE(Protocol_RejectsBadChecksum)
{
	uint8_t payload[] = { 0x55, 0xaa };
	std::vector<uint8_t> bytes = CrosEcTest::BuildHostResponsePacket(
		CrosEc::kResultSuccess, payload, sizeof(payload));
	CrosEc::ParsedResponse response = {};

	TEST_ASSERT(CrosEc::ParseHostCommandResponse(&bytes[0], bytes.size(),
		response));
	bytes[CrosEc::kProtocolHeaderBytes] ^= 0x01;
	TEST_ASSERT(!CrosEc::ParseHostCommandResponse(&bytes[0], bytes.size(),
		response));
	AssertInvalidResponse(response);
}


TEST_CASE(Protocol_RejectsTruncatedPayload)
{
	uint8_t payload[] = { 0x11, 0x22, 0x33 };
	std::vector<uint8_t> bytes = CrosEcTest::BuildHostResponsePacket(
		CrosEc::kResultSuccess, payload, sizeof(payload));
	CrosEc::ParsedResponse response = {};

	for (size_t size = CrosEc::kProtocolHeaderBytes; size < bytes.size();
		size++) {
		TEST_ASSERT(CrosEc::ParseHostCommandResponse(&bytes[0], bytes.size(),
			response));
		TEST_ASSERT(!CrosEc::ParseHostCommandResponse(&bytes[0], size,
			response));
		AssertInvalidResponse(response);
	}
}


TEST_CASE(Protocol_RejectsNullAndShortResponseHeaders)
{
	uint8_t payload[] = { 0x01 };
	std::vector<uint8_t> bytes = CrosEcTest::BuildHostResponsePacket(
		CrosEc::kResultSuccess, payload, sizeof(payload));
	CrosEc::ParsedResponse response = {};

	for (size_t size = 0; size < CrosEc::kProtocolHeaderBytes; size++) {
		TEST_ASSERT(CrosEc::ParseHostCommandResponse(&bytes[0], bytes.size(),
			response));
		TEST_ASSERT(!CrosEc::ParseHostCommandResponse(&bytes[0], size,
			response));
		AssertInvalidResponse(response);
	}

	const size_t null_sizes[] = { 0, CrosEc::kProtocolHeaderBytes };
	for (size_t size : null_sizes) {
		TEST_ASSERT(CrosEc::ParseHostCommandResponse(&bytes[0], bytes.size(),
			response));
		TEST_ASSERT(!CrosEc::ParseHostCommandResponse(nullptr, size, response));
		AssertInvalidResponse(response);
	}
}


TEST_CASE(Protocol_RejectsEveryReservedResponseBitWithValidChecksum)
{
	uint8_t payload[] = { 0x55 };
	for (size_t offset = 6; offset < CrosEc::kProtocolHeaderBytes; offset++) {
		for (uint8_t bit = 0; bit < 8; bit++) {
			std::vector<uint8_t> bytes = CrosEcTest::BuildHostResponsePacket(
				CrosEc::kResultSuccess, payload, sizeof(payload));
			CrosEc::ParsedResponse response = {};
			TEST_ASSERT(CrosEc::ParseHostCommandResponse(&bytes[0], bytes.size(),
				response));

			bytes[offset] = static_cast<uint8_t>(1U << bit);
			UpdateResponseChecksum(bytes);
			TEST_ASSERT_EQ(CrosEc::ComputeChecksum(&bytes[0], bytes.size()), 0);
			TEST_ASSERT(!CrosEc::ParseHostCommandResponse(&bytes[0], bytes.size(),
				response));
			AssertInvalidResponse(response);
		}
	}
}


TEST_CASE(Protocol_ResponseDecodesLittleEndianFieldsAtUnalignedAddress)
{
	/* A literal wire fixture keeps this test independent of the packet helper. */
	const uint8_t header[] = {
		0x03, 0xb4, 0x34, 0x12, 0x02, 0x01, 0x00, 0x00
	};
	const size_t payload_size = 0x0102;
	alignas(uint32_t) uint8_t storage[sizeof(header) + payload_size + 2] = {};
	uint8_t* bytes = storage + 1;
	memcpy(bytes, header, sizeof(header));
	/* These payload bytes sum to 256, leaving the header checksum unchanged. */
	bytes[sizeof(header)] = 0x81;
	bytes[sizeof(header) + payload_size - 1] = 0x7f;
	CrosEc::ParsedResponse response = {};

	TEST_ASSERT(CrosEc::ParseHostCommandResponse(bytes, sizeof(storage) - 2,
		response));
	TEST_ASSERT_EQ(response.result, 0x1234);
	TEST_ASSERT(response.payload == bytes + sizeof(header));
	TEST_ASSERT_EQ(response.payload_size, payload_size);
	TEST_ASSERT_EQ(response.payload[0], 0x81);
	TEST_ASSERT_EQ(response.payload[payload_size - 1], 0x7f);
	TEST_ASSERT(!CrosEc::HasSuccessfulResult(response));
}


TEST_CASE(Protocol_ResponseHelperEncodesLittleEndianHeader)
{
	uint8_t payload[0x0102] = {};
	std::vector<uint8_t> bytes = CrosEcTest::BuildHostResponsePacket(
		0x1234, payload, sizeof(payload));
	const uint8_t expected_header[] = {
		0x03, 0xb4, 0x34, 0x12, 0x02, 0x01, 0x00, 0x00
	};

	TEST_ASSERT_EQ(bytes.size(), sizeof(expected_header) + sizeof(payload));
	TEST_ASSERT_EQ(memcmp(&bytes[0], expected_header,
		sizeof(expected_header)), 0);
	TEST_ASSERT_EQ(memcmp(&bytes[sizeof(expected_header)], payload,
		sizeof(payload)), 0);
}


TEST_CASE(Protocol_ParsesHeaderOnlyErrorResponseWithTransportPadding)
{
	std::vector<uint8_t> bytes = CrosEcTest::BuildHostResponsePacket(
		CrosEc::kResultBusy, nullptr, 0);
	CrosEc::ParsedResponse response = {};

	TEST_ASSERT(CrosEc::ParseHostCommandResponse(&bytes[0], bytes.size(),
		response));
	TEST_ASSERT_EQ(response.result, CrosEc::kResultBusy);
	TEST_ASSERT_EQ(response.payload_size, static_cast<size_t>(0));
	TEST_ASSERT(!CrosEc::HasSuccessfulResult(response));

	bytes.resize(CrosEc::kLpcHostPacketBytes, 0xa5);
	TEST_ASSERT(CrosEc::ParseHostCommandResponse(&bytes[0], bytes.size(),
		response));
	TEST_ASSERT_EQ(response.result, CrosEc::kResultBusy);
	TEST_ASSERT_EQ(response.payload_size, static_cast<size_t>(0));
	TEST_ASSERT(response.payload == &bytes[CrosEc::kProtocolHeaderBytes]);
}


TEST_CASE(Protocol_ResponseAcceptsMaximumWirePayloadAndRejectsTruncation)
{
	std::vector<uint8_t> payload(std::numeric_limits<uint16_t>::max(), 0xa5);
	std::vector<uint8_t> bytes = CrosEcTest::BuildHostResponsePacket(
		CrosEc::kResultSuccess, &payload[0], payload.size());
	CrosEc::ParsedResponse response = {};

	TEST_ASSERT(CrosEc::ParseHostCommandResponse(&bytes[0], bytes.size(),
		response));
	TEST_ASSERT_EQ(response.payload_size, payload.size());
	TEST_ASSERT_EQ(memcmp(response.payload, &payload[0], payload.size()), 0);
	TEST_ASSERT(!CrosEc::ParseHostCommandResponse(&bytes[0], bytes.size() - 1,
		response));
	AssertInvalidResponse(response);
}


TEST_CASE(Protocol_ResponseHelperRejectsInvalidPayloadArguments)
{
	uint8_t payload = 0x55;
	const size_t invalid_sizes[] = {
		static_cast<size_t>(std::numeric_limits<uint16_t>::max()) + 1,
		std::numeric_limits<size_t>::max()
	};
	for (size_t size : invalid_sizes) {
		bool rejected = false;
		try {
			CrosEcTest::BuildHostResponsePacket(CrosEc::kResultSuccess,
				&payload, size);
		} catch (const std::length_error&) {
			rejected = true;
		}
		TEST_ASSERT(rejected);
	}

	bool rejected = false;
	try {
		CrosEcTest::BuildHostResponsePacket(CrosEc::kResultSuccess, nullptr, 1);
	} catch (const std::invalid_argument&) {
		rejected = true;
	}
	TEST_ASSERT(rejected);
}


TEST_CASE(Protocol_HasSuccessfulResultOnlyForSuccess)
{
	CrosEc::ParsedResponse response = {};
	response.result = CrosEc::kResultSuccess;
	TEST_ASSERT(CrosEc::HasSuccessfulResult(response));

	response.result = CrosEc::kResultError;
	TEST_ASSERT(!CrosEc::HasSuccessfulResult(response));
}

/* ------------------------------------------------------------------------- */
/* MKBP envelopes and little endian payloads                                  */
/* ------------------------------------------------------------------------- */

TEST_CASE(Protocol_ParsesMkbpEventTypeAndMoreFlag)
{
	uint8_t event_bytes[] = {
		static_cast<uint8_t>(CrosEc::kMkbpHasMoreEvents
			| CrosEc::kMkbpEventButton),
		0x05, 0x00, 0x00, 0x00
	};
	CrosEc::MkbpParsedEvent event = {};

	TEST_ASSERT(CrosEc::ParseMkbpEventPayload(event_bytes,
		sizeof(event_bytes), event));
	TEST_ASSERT_EQ(event.raw_event_type, event_bytes[0]);
	TEST_ASSERT_EQ(event.event_type, CrosEc::kMkbpEventButton);
	TEST_ASSERT(event.has_more_events);
	TEST_ASSERT_EQ(event.payload_size, CrosEc::kMkbpUint32PayloadBytes);
	TEST_ASSERT_EQ(event.payload[0], 0x05);
}


TEST_CASE(Protocol_RejectsMalformedMkbpEnvelopesAndClearsPreviousEvent)
{
	uint8_t bytes[CrosEc::kMaxMkbpEventDataBytes + 2] = {
		static_cast<uint8_t>(CrosEc::kMkbpHasMoreEvents
			| CrosEc::kMkbpEventSwitch),
		0x11, 0x22, 0x33, 0x44
	};
	struct InvalidEnvelope {
		const uint8_t* data;
		size_t size;
	};
	const InvalidEnvelope invalid[] = {
		{ nullptr, 0 },
		{ nullptr, 5 },
		{ bytes, 0 },
		{ bytes, sizeof(bytes) },
		{ bytes, std::numeric_limits<size_t>::max() }
	};
	CrosEc::MkbpParsedEvent event = {};

	for (const InvalidEnvelope& envelope : invalid) {
		TEST_ASSERT(CrosEc::ParseMkbpEventPayload(bytes, 5, event));
		TEST_ASSERT(!CrosEc::ParseMkbpEventPayload(envelope.data,
			envelope.size, event));
		TEST_ASSERT_EQ(event.raw_event_type, 0);
		TEST_ASSERT_EQ(event.event_type, 0);
		TEST_ASSERT(!event.has_more_events);
		TEST_ASSERT(event.payload == nullptr);
		TEST_ASSERT_EQ(event.payload_size, static_cast<size_t>(0));

		uint32_t value = 0x12345678;
		TEST_ASSERT(!CrosEc::DecodeMkbpUint32Payload(event, event.event_type,
			value));
		TEST_ASSERT_EQ(value, 0x12345678U);
	}
}


TEST_CASE(Protocol_ParsesMaximumMkbpEnvelopeWithUnknownEventType)
{
	uint8_t bytes[CrosEc::kMaxMkbpEventDataBytes + 1];
	memset(bytes, 0x5a, sizeof(bytes));
	bytes[0] = 0xff;
	CrosEc::MkbpParsedEvent event = {};

	/* The generic envelope parser must preserve types added by newer firmware. */
	TEST_ASSERT(CrosEc::ParseMkbpEventPayload(bytes, sizeof(bytes), event));
	TEST_ASSERT_EQ(event.raw_event_type, 0xff);
	TEST_ASSERT_EQ(event.event_type, 0x7f);
	TEST_ASSERT(event.has_more_events);
	TEST_ASSERT(event.payload == bytes + 1);
	TEST_ASSERT_EQ(event.payload_size, CrosEc::kMaxMkbpEventDataBytes);
	TEST_ASSERT_EQ(event.payload[event.payload_size - 1], 0x5a);
}


TEST_CASE(Protocol_DecodesMkbpUint32Payload)
{
	uint8_t event_bytes[] = {
		CrosEc::kMkbpEventSwitch,
		0x03, 0x00, 0x00, 0x80
	};
	CrosEc::MkbpParsedEvent event = {};
	uint32_t value = 0;

	TEST_ASSERT(CrosEc::ParseMkbpEventPayload(event_bytes,
		sizeof(event_bytes), event));
	TEST_ASSERT(CrosEc::DecodeMkbpUint32Payload(event,
		CrosEc::kMkbpEventSwitch, value));
	TEST_ASSERT_EQ(value, 0x80000003U);
}


TEST_CASE(Protocol_ReadsLittleEndian32)
{
	uint8_t bytes[] = { 0xef, 0xbe, 0xad, 0xde };
	uint32_t value = 0;

	TEST_ASSERT(CrosEc::ReadLittleEndian32(bytes, sizeof(bytes), value));
	TEST_ASSERT_EQ(value, 0xdeadbeefU);
}


TEST_CASE(Protocol_RejectsShortLittleEndian32)
{
	uint8_t bytes[] = { 0xef, 0xbe, 0xad };
	uint32_t value = 0x12345678;

	for (size_t size = 0; size <= sizeof(bytes); size++) {
		TEST_ASSERT(!CrosEc::ReadLittleEndian32(bytes, size, value));
		TEST_ASSERT_EQ(value, 0x12345678U);
		TEST_ASSERT(!CrosEc::WriteLittleEndian32(0x11223344, bytes, size));
		TEST_ASSERT_EQ(bytes[0], 0xef);
		TEST_ASSERT_EQ(bytes[1], 0xbe);
		TEST_ASSERT_EQ(bytes[2], 0xad);
	}
}


TEST_CASE(Protocol_RejectsShortMkbpUint32Payload)
{
	uint8_t event_bytes[] = {
		CrosEc::kMkbpEventButton,
		0x01, 0x02, 0x03
	};
	CrosEc::MkbpParsedEvent event = {};
	uint32_t value = 0x12345678;

	TEST_ASSERT(CrosEc::ParseMkbpEventPayload(event_bytes,
		sizeof(event_bytes), event));
	TEST_ASSERT(!CrosEc::DecodeMkbpUint32Payload(event,
		CrosEc::kMkbpEventButton, value));
	TEST_ASSERT_EQ(value, 0x12345678U);
}


TEST_CASE(Protocol_RejectsWrongMkbpTypeAndNullPayloadWithoutChangingValue)
{
	uint8_t bytes[] = {
		CrosEc::kMkbpEventSwitch, 0x11, 0x22, 0x33, 0x44
	};
	CrosEc::MkbpParsedEvent event = {};
	uint32_t value = 0x12345678;

	TEST_ASSERT(CrosEc::ParseMkbpEventPayload(bytes, sizeof(bytes), event));
	TEST_ASSERT(!CrosEc::DecodeMkbpUint32Payload(event,
		CrosEc::kMkbpEventButton, value));
	TEST_ASSERT_EQ(value, 0x12345678U);
	event.payload = nullptr;
	TEST_ASSERT(!CrosEc::DecodeMkbpUint32Payload(event,
		CrosEc::kMkbpEventSwitch, value));
	TEST_ASSERT_EQ(value, 0x12345678U);
}


TEST_CASE(Protocol_ParsesPayloadlessMkbpEvent)
{
	uint8_t event_bytes[] = { CrosEc::kMkbpEventHostEvent64 };
	CrosEc::MkbpParsedEvent event = {};

	TEST_ASSERT(CrosEc::ParseMkbpEventPayload(event_bytes,
		sizeof(event_bytes), event));
	TEST_ASSERT_EQ(event.event_type, CrosEc::kMkbpEventHostEvent64);
	TEST_ASSERT_EQ(event.payload_size, static_cast<size_t>(0));
	TEST_ASSERT(!event.has_more_events);
}


TEST_CASE(Protocol_WritesLittleEndian32)
{
	uint8_t bytes[4] = {};

	TEST_ASSERT(CrosEc::WriteLittleEndian32(0x12345678, bytes,
		sizeof(bytes)));
	TEST_ASSERT_EQ(bytes[0], 0x78);
	TEST_ASSERT_EQ(bytes[1], 0x56);
	TEST_ASSERT_EQ(bytes[2], 0x34);
	TEST_ASSERT_EQ(bytes[3], 0x12);
}


TEST_CASE(Protocol_RejectsNullLittleEndian32Buffers)
{
	uint32_t value = 0x12345678;
	const size_t sizes[] = { 0, CrosEc::kMkbpUint32PayloadBytes };
	for (size_t size : sizes) {
		TEST_ASSERT(!CrosEc::ReadLittleEndian32(nullptr, size, value));
		TEST_ASSERT_EQ(value, 0x12345678U);
		TEST_ASSERT(!CrosEc::WriteLittleEndian32(value, nullptr, size));
	}
}


TEST_CASE(Protocol_LittleEndian32AccessesOnlyFourUnalignedBytes)
{
	alignas(uint32_t) uint8_t storage[10];
	memset(storage, 0xa5, sizeof(storage));
	uint8_t* bytes = storage + 1;
	uint32_t value = 0;

	TEST_ASSERT(CrosEc::WriteLittleEndian32(0xfedcba98, bytes,
		sizeof(storage) - 2));
	TEST_ASSERT_EQ(bytes[0], 0x98);
	TEST_ASSERT_EQ(bytes[1], 0xba);
	TEST_ASSERT_EQ(bytes[2], 0xdc);
	TEST_ASSERT_EQ(bytes[3], 0xfe);
	TEST_ASSERT_EQ(storage[0], 0xa5);
	for (size_t index = 5; index < sizeof(storage); index++)
		TEST_ASSERT_EQ(storage[index], 0xa5);
	TEST_ASSERT(CrosEc::ReadLittleEndian32(bytes, sizeof(storage) - 2, value));
	TEST_ASSERT_EQ(value, 0xfedcba98U);
}

/* ------------------------------------------------------------------------- */
/* Command version negotiation                                               */
/* ------------------------------------------------------------------------- */

TEST_CASE(Protocol_SelectsHighestSupportedVersionAtOrBelowCap)
{
	uint8_t version = 0;

	TEST_ASSERT(CrosEc::HighestSupportedVersion(0x0b, 3, version));
	TEST_ASSERT_EQ(version, 3);

	TEST_ASSERT(CrosEc::HighestSupportedVersion(0x0b, 2, version));
	TEST_ASSERT_EQ(version, 1);
}


TEST_CASE(Protocol_RejectsVersionMasksWithNoSupportedBitBelowCap)
{
	uint8_t version = 0xff;

	TEST_ASSERT(!CrosEc::HighestSupportedVersion(0x30, 3, version));
	TEST_ASSERT_EQ(version, 0xff);
	TEST_ASSERT(!CrosEc::HighestSupportedVersion(0x80000000U, 30, version));
	TEST_ASSERT_EQ(version, 0xff);
	TEST_ASSERT(!CrosEc::HighestSupportedVersion(0xfffffffeU, 0, version));
	TEST_ASSERT_EQ(version, 0xff);
}


TEST_CASE(Protocol_SelectsSparseVersionsAcrossFullMaskAndCapRange)
{
	struct VersionChoice {
		uint8_t cap;
		uint8_t expected;
	};
	/* Firmware advertises versions 0, 2, 7, and 31 only. */
	const uint32_t mask = 0x80000085U;
	const VersionChoice choices[] = {
		{ 0, 0 }, { 1, 0 }, { 2, 2 }, { 6, 2 }, { 7, 7 },
		{ 30, 7 }, { 31, 31 }, { 32, 31 }, { 255, 31 }
	};
	uint8_t version = 0xff;

	for (const VersionChoice& choice : choices) {
		TEST_ASSERT(CrosEc::HighestSupportedVersion(mask, choice.cap, version));
		TEST_ASSERT_EQ(version, choice.expected);
	}
}


TEST_CASE(Protocol_SelectsEachSingleVersionOnlyWhenCapAllowsIt)
{
	for (uint8_t supported = 0; supported < 32; supported++) {
		uint32_t mask = 1U;
		mask <<= supported;
		for (uint16_t cap = 0; cap <= UINT8_MAX; cap++) {
			uint8_t version = 0xff;
			bool found = CrosEc::HighestSupportedVersion(mask,
				static_cast<uint8_t>(cap), version);
			TEST_ASSERT_EQ(found, supported <= cap);
			if (found)
				TEST_ASSERT_EQ(version, supported);
			else
				TEST_ASSERT_EQ(version, 0xff);
		}
	}
}


TEST_CASE(Protocol_SelectsVersionZeroWhenThatIsAllFirmwareSupports)
{
	uint8_t version = 0xff;

	TEST_ASSERT(CrosEc::HighestSupportedVersion(0x01, 3, version));
	TEST_ASSERT_EQ(version, 0);
}


TEST_CASE(Protocol_RejectsEmptyVersionMask)
{
	uint8_t version = 0xff;

	TEST_ASSERT(!CrosEc::HighestSupportedVersion(0, 3, version));
	TEST_ASSERT_EQ(version, 0xff);
}

/* end of CrosEcProtocolTests.cpp */
