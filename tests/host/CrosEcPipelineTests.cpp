/*
    Project: Haiku ChromeOS EC Port
    --------------------------------

    File: CrosEcPipelineTests.cpp

    Purpose:

        Exercise the staged host-side keyboard path from parsed EC response
        data to raw events and then into the matrix decoder.

    Responsibilities:

        - test `EC_CMD_GET_NEXT_EVENT` style payload dispatch
        - test conversion into the shared raw event structure
        - verify non-keyboard events are ignored cleanly

    This file intentionally does NOT contain:

        - kernel driver tests
        - Haiku input_server delivery tests
        - hardware transport tests
*/

#include "CrosEcTestHelpers.h"
#include "TestFramework.h"

#include "../../src/common/CrosEcMkbpInput.h"

namespace {

uint32_t
Bit(uint8_t index)
{
	uint32_t mask = 1U;
	mask <<= index;
	return mask;
}


bool
ParseGetNextEventIntoRawEvent(const std::vector<uint8_t>& response_bytes,
	HaikuCrosEc::RawEvent& raw_event)
{
	CrosEc::ParsedResponse response = {};
	if (!CrosEc::ParseHostCommandResponse(response_bytes.data(),
			response_bytes.size(), response)) {
		return false;
	}

	if (response.payload_size < 1)
		return false;

	CrosEc::MkbpParsedEvent mkbp_event = {};
	if (!CrosEc::ParseMkbpEventPayload(response.payload,
			response.payload_size, mkbp_event)) {
		return false;
	}

	memset(&raw_event, 0, sizeof(raw_event));
	raw_event.event_type = mkbp_event.event_type;
	if (mkbp_event.payload_size > CrosEc::kMaxMkbpEventDataBytes)
		return false;

	raw_event.payload_size = static_cast<uint8_t>(mkbp_event.payload_size);
	if (raw_event.payload_size > 0) {
		memcpy(raw_event.payload, mkbp_event.payload,
			mkbp_event.payload_size);
	}

	return true;
}

} /* anonymous namespace */

TEST_CASE(Pipeline_GetNextEventResponseFeedsKeyboardDecoder)
{
	CrosEc::KeyboardMatrixDecoder decoder;
	decoder.Clear();
	CrosEc::KeyboardMatrixLayout layout =
		CrosEcTest::MakeKeyboardLayout(3, 3, true);
	CrosEcTest::SetKeycode(layout, 0, 1, 99);
	TEST_ASSERT(decoder.SetLayout(layout));

	CrosEcTest::CollectingSink sink;
	HaikuCrosEc::RawEvent raw_event = {};

	uint8_t payload[] = {
		CrosEc::kMkbpEventKeyMatrix,
		0x00, 0x01, 0x00
	};
	std::vector<uint8_t> response = CrosEcTest::BuildHostResponsePacket(
		CrosEc::kResultSuccess, payload, sizeof(payload));

	TEST_ASSERT(ParseGetNextEventIntoRawEvent(response, raw_event));
	TEST_ASSERT_EQ(raw_event.event_type, CrosEc::kMkbpEventKeyMatrix);
	TEST_ASSERT_EQ(raw_event.payload_size, 3);
	TEST_ASSERT(CrosEcTest::DispatchRawKeyboardEvent(raw_event, decoder, sink));
	TEST_ASSERT_EQ(sink.changes.size(), static_cast<size_t>(1));
	TEST_ASSERT_EQ(sink.changes[0].scan_code, 99);
	TEST_ASSERT(sink.changes[0].pressed);
}


TEST_CASE(Pipeline_NonKeyboardEventIsIgnoredByKeyboardDispatch)
{
	CrosEc::KeyboardMatrixDecoder decoder;
	decoder.Clear();
	CrosEc::KeyboardMatrixLayout layout =
		CrosEcTest::MakeKeyboardLayout(3, 3, true);
	CrosEcTest::SetKeycode(layout, 0, 0, 9);
	TEST_ASSERT(decoder.SetLayout(layout));

	CrosEcTest::CollectingSink sink;
	HaikuCrosEc::RawEvent raw_event = {};

	raw_event.event_type = CrosEc::kMkbpEventButton;
	raw_event.payload_size = 4;
	raw_event.payload[0] = 1;

	TEST_ASSERT(!CrosEcTest::DispatchRawKeyboardEvent(raw_event, decoder, sink));
	TEST_ASSERT_EQ(sink.changes.size(), static_cast<size_t>(0));
	TEST_ASSERT_EQ(sink.sync_count, 0);
}


TEST_CASE(Pipeline_ButtonEventFeedsMkbpInputStateTracker)
{
	HaikuCrosEc::RawEvent raw_event = {};
	uint8_t payload[] = {
		CrosEc::kMkbpEventButton,
		static_cast<uint8_t>(Bit(CrosEc::kButtonPower)
			| Bit(CrosEc::kButtonVolumeUp)),
		0x00,
		0x00,
		0x00
	};
	std::vector<uint8_t> response = CrosEcTest::BuildHostResponsePacket(
		CrosEc::kResultSuccess, payload, sizeof(payload));
	CrosEc::MkbpInputStateTracker tracker;
	tracker.Reset();
	uint32_t value = 0;
	uint32_t masked_value = 0;

	tracker.SetSupportedMasks(CrosEc::KnownMkbpButtonMask(), 0);

	TEST_ASSERT(ParseGetNextEventIntoRawEvent(response, raw_event));
	TEST_ASSERT_EQ(raw_event.event_type, CrosEc::kMkbpEventButton);
	TEST_ASSERT(CrosEc::ReadLittleEndian32(raw_event.payload,
		raw_event.payload_size, value));
	TEST_ASSERT(tracker.UpdateState(raw_event.event_type, value,
		masked_value));
	TEST_ASSERT_EQ(masked_value,
		Bit(CrosEc::kButtonPower) | Bit(CrosEc::kButtonVolumeUp));
	TEST_ASSERT_EQ(tracker.CurrentButtons(), masked_value);
}


TEST_CASE(Pipeline_SwitchEventKeepsEcLidOpenPolarity)
{
	HaikuCrosEc::RawEvent raw_event = {};
	uint8_t payload[] = {
		CrosEc::kMkbpEventSwitch,
		static_cast<uint8_t>(Bit(CrosEc::kSwitchLidOpen)
			| Bit(CrosEc::kSwitchBaseAttached)),
		0x00,
		0x00,
		0x00
	};
	std::vector<uint8_t> response = CrosEcTest::BuildHostResponsePacket(
		CrosEc::kResultSuccess, payload, sizeof(payload));
	CrosEc::MkbpInputStateTracker tracker;
	tracker.Reset();
	uint32_t value = 0;
	uint32_t masked_value = 0;

	tracker.SetSupportedMasks(0, CrosEc::KnownMkbpSwitchMask());

	TEST_ASSERT(ParseGetNextEventIntoRawEvent(response, raw_event));
	TEST_ASSERT_EQ(raw_event.event_type, CrosEc::kMkbpEventSwitch);
	TEST_ASSERT(CrosEc::ReadLittleEndian32(raw_event.payload,
		raw_event.payload_size, value));
	TEST_ASSERT(tracker.UpdateState(raw_event.event_type, value,
		masked_value));
	TEST_ASSERT_EQ(masked_value,
		Bit(CrosEc::kSwitchLidOpen) | Bit(CrosEc::kSwitchBaseAttached));
	TEST_ASSERT_EQ(tracker.CurrentSwitches(), masked_value);
}


TEST_CASE(Pipeline_RejectsShortGetNextEventResponse)
{
	HaikuCrosEc::RawEvent raw_event = {};
	std::vector<uint8_t> response = CrosEcTest::BuildHostResponsePacket(
		CrosEc::kResultSuccess, nullptr, 0);

	TEST_ASSERT(!ParseGetNextEventIntoRawEvent(response, raw_event));
}


TEST_CASE(Pipeline_RejectsEventPayloadThatExceedsRawEventCapacity)
{
	HaikuCrosEc::RawEvent raw_event = {};
	std::vector<uint8_t> payload(CrosEc::kMaxMkbpEventDataBytes + 2, 0);

	payload[0] = CrosEc::kMkbpEventKeyMatrix;
	std::vector<uint8_t> response = CrosEcTest::BuildHostResponsePacket(
		CrosEc::kResultSuccess, &payload[0], payload.size());

	TEST_ASSERT(!ParseGetNextEventIntoRawEvent(response, raw_event));
}


TEST_CASE(Pipeline_RejectsEmptyGetNextEventResponse)
{
	HaikuCrosEc::RawEvent raw_event = {};
	std::vector<uint8_t> response;

	TEST_ASSERT(!ParseGetNextEventIntoRawEvent(response, raw_event));
}

/* end of CrosEcPipelineTests.cpp */
