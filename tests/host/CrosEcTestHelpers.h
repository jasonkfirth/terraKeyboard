/*
    Project: Haiku ChromeOS EC Port
    --------------------------------

    File: CrosEcTestHelpers.h

    Purpose:

        Provide small reusable helpers for host-side ChromeOS EC tests.

    Responsibilities:

        - construct valid fake EC response packets
        - build keyboard layouts for matrix tests
        - collect decoded matrix changes from the shared decoder

    This file intentionally does NOT contain:

        - operating system specific code
        - transport mocks for real hardware buses
        - Haiku input_server APIs
*/

#ifndef HAIKU_CROS_EC_TEST_HELPERS_H
#define HAIKU_CROS_EC_TEST_HELPERS_H

#include <string.h>

#include <stdexcept>
#include <vector>

#include "../../src/common/CrosEcKeyboardMatrix.h"
#include "../../src/common/CrosEcProtocol.h"
#include "../../src/haiku/shared/CrosEcDeviceInterface.h"

namespace CrosEcTest {

/* ------------------------------------------------------------------------- */
/* Packet helpers                                                            */
/* ------------------------------------------------------------------------- */

inline std::vector<uint8_t>
BuildHostResponsePacket(uint16_t result, const uint8_t* payload,
	size_t payload_size)
{
	/* Reject invalid fixtures before allocation, narrowing, or copying. */
	if (payload_size > UINT16_MAX)
		throw std::length_error("EC response payload exceeds the wire limit");
	if (payload_size > 0 && payload == nullptr)
		throw std::invalid_argument("EC response payload is missing");

	std::vector<uint8_t> bytes(CrosEc::kProtocolHeaderBytes + payload_size, 0);
	bytes[0] = CrosEc::kHostResponseVersion;
	bytes[2] = static_cast<uint8_t>(result & 0xff);
	bytes[3] = static_cast<uint8_t>((result >> 8) & 0xff);
	bytes[4] = static_cast<uint8_t>(payload_size & 0xff);
	bytes[5] = static_cast<uint8_t>((payload_size >> 8) & 0xff);

	if (payload_size > 0)
		memcpy(&bytes[CrosEc::kProtocolHeaderBytes], payload, payload_size);

	bytes[1] = static_cast<uint8_t>(
		0 - CrosEc::ComputeChecksum(&bytes[0], bytes.size()));
	return bytes;
}

/* ------------------------------------------------------------------------- */
/* Keyboard layout helpers                                                   */
/* ------------------------------------------------------------------------- */

inline uint8_t
ComputeRowShift(uint8_t columns)
{
	uint8_t shift = 0;
	uint8_t value = 1;

	while (value < columns) {
		value <<= 1;
		shift++;
	}

	return shift;
}


inline size_t
MatrixIndex(uint8_t row, uint8_t col, uint8_t columns)
{
	return (static_cast<size_t>(row) << ComputeRowShift(columns)) | col;
}


inline CrosEc::KeyboardMatrixLayout
MakeKeyboardLayout(uint8_t rows, uint8_t cols, bool ghost_filter_enabled)
{
	CrosEc::KeyboardMatrixLayout layout;
	memset(&layout, 0, sizeof(layout));

	layout.rows = rows;
	layout.cols = cols;
	layout.ghost_filter_enabled = ghost_filter_enabled;
	layout.keycode_count = CrosEc::kMaxKeyboardKeys;
	return layout;
}


inline void
SetKeycode(CrosEc::KeyboardMatrixLayout& layout, uint8_t row, uint8_t col,
	uint16_t scan_code)
{
	layout.keycodes[MatrixIndex(row, col, layout.cols)] = scan_code;
}

/* ------------------------------------------------------------------------- */
/* Matrix sink                                                               */
/* ------------------------------------------------------------------------- */

class CollectingSink {
public:
	// cppcheck-suppress functionConst
	CrosEc::KeyboardMatrixSink Sink()
	{
		CrosEc::KeyboardMatrixSink sink = {
			this,
			CollectingSink::HandleChange,
			CollectingSink::HandleSync
		};
		return sink;
	}

	operator CrosEc::KeyboardMatrixSink()
	{
		return Sink();
	}

	std::vector<CrosEc::KeyboardMatrixChange> changes;
	int sync_count = 0;

private:
	static void HandleChange(void* cookie,
		const CrosEc::KeyboardMatrixChange& change)
	{
		CollectingSink* sink = static_cast<CollectingSink*>(cookie);
		if (sink != nullptr)
			sink->changes.push_back(change);
	}

	static void HandleSync(void* cookie)
	{
		CollectingSink* sink = static_cast<CollectingSink*>(cookie);
		if (sink != nullptr)
			sink->sync_count++;
	}
};

/* ------------------------------------------------------------------------- */
/* Raw event dispatch helper                                                 */
/* ------------------------------------------------------------------------- */

inline bool
DispatchRawKeyboardEvent(const HaikuCrosEc::RawEvent& event,
	CrosEc::KeyboardMatrixDecoder& decoder, CollectingSink& sink)
{
	if (event.event_type != CrosEc::kMkbpEventKeyMatrix)
		return false;

	CrosEc::KeyboardMatrixSink matrix_sink = sink.Sink();
	return decoder.ProcessMatrixState(event.payload, event.payload_size,
		matrix_sink);
}

} /* namespace CrosEcTest */

#endif /* HAIKU_CROS_EC_TEST_HELPERS_H */

/* end of CrosEcTestHelpers.h */
