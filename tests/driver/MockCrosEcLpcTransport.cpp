/*
    Project: Haiku ChromeOS EC Port
    --------------------------------

    File: MockCrosEcLpcTransport.cpp

    Purpose:

        Implement the production LPC class's public boundary without port I/O.

    Responsibilities:

        - present a two-row, two-column matrix to the actual driver decoder
        - expose probe and matrix-read checkpoints to host tests
        - reject unsupported commands explicitly

    This file intentionally does NOT contain:

        - keyboard event translation, queues, or lifecycle policy
        - a compiled or included copy of CrosEcLpcTransport.cpp
*/

#include <cstring>

#include "MockCrosEcLpcTransport.h"
#include "CrosEcLpcTransport.h"

namespace {

std::mutex sTransportLock;
uint8 sMatrix[2] = { 0, 0 };

} /* anonymous namespace */

namespace HaikuTest {

void
ResetTransport()
{
	SetMatrix(0, 0);
}

void
SetMatrix(uint8 first_column, uint8 second_column)
{
	std::lock_guard<std::mutex> locker(sTransportLock);
	DRIVER_CHECK(first_column <= 3 && second_column <= 3);
	sMatrix[0] = first_column;
	sMatrix[1] = second_column;
}

} /* namespace HaikuTest */

void
CrosEcLpcTransport::Reset()
{
	std::lock_guard<std::mutex> locker(sTransportLock);
	fUseMecEmi = false;
	fProbed = false;
}

status_t
CrosEcLpcTransport::Probe()
{
	if (HaikuTest::Point("transport.probe"))
		return B_ERROR;
	std::lock_guard<std::mutex> locker(sTransportLock);
	fProbed = true;
	return B_OK;
}

status_t
CrosEcLpcTransport::QueryMatrixInfo(uint8_t& rows, uint8_t& cols)
{
	HaikuTest::Point("transport.matrix_info");
	rows = 2;
	cols = sizeof(sMatrix);
	return B_OK;
}

status_t
CrosEcLpcTransport::ReadCurrentMatrix(uint8_t* matrix, size_t capacity,
	size_t& actual_size)
{
	if (HaikuTest::Point("transport.matrix")) {
		actual_size = 0;
		return B_ERROR;
	}
	std::lock_guard<std::mutex> locker(sTransportLock);
	DRIVER_CHECK(matrix != nullptr && capacity >= sizeof(sMatrix));
	std::memcpy(matrix, sMatrix, sizeof(sMatrix));
	actual_size = sizeof(sMatrix);
	return B_OK;
}

status_t
CrosEcLpcTransport::ReadLegacyMatrix(uint8_t*, size_t, size_t& actual_size)
{
	actual_size = 0;
	return B_NOT_SUPPORTED;
}

status_t
CrosEcLpcTransport::QueryMkbpEventMask(uint8_t, uint32_t& mask)
{
	mask = 0;
	return B_OK;
}

status_t
CrosEcLpcTransport::ReadCurrentMkbpEventState(uint8_t, uint32_t& state)
{
	state = 0;
	return B_NOT_SUPPORTED;
}

status_t
CrosEcLpcTransport::DetectMkbpEventVersion(uint8_t& version)
{
	version = 0;
	return B_NOT_SUPPORTED;
}

status_t
CrosEcLpcTransport::ReadNextMkbpEvent(uint8_t, uint8_t& event_type,
	bool& has_more_events, uint8_t*, size_t, size_t& payload_size)
{
	event_type = 0;
	has_more_events = false;
	payload_size = 0;
	return B_WOULD_BLOCK;
}

status_t
CrosEcLpcTransport::QueryCommandVersionMask(uint16_t, uint32_t& mask)
{
	mask = 0;
	return B_NOT_SUPPORTED;
}

status_t
CrosEcLpcTransport::ReadMemmap(uint8_t, void*, size_t)
{
	return B_NOT_SUPPORTED;
}

status_t
CrosEcLpcTransport::Command(uint16_t, uint8_t, const void*, size_t,
	void*, size_t, size_t& actual_in_size, uint16_t& result)
{
	actual_in_size = 0;
	result = 1;
	return B_NOT_SUPPORTED;
}

/* end of MockCrosEcLpcTransport.cpp */
