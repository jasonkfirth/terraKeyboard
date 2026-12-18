/*
    Project: Haiku ChromeOS EC Port
    --------------------------------

    File: CrosEcLpcTransportTests.cpp

    Purpose:

        Exercise the production LPC transport with simulated kernel services
        and x86 port I/O on a development host.

    Responsibilities:

        - preserve packet, query, and FIFO regressions without EC hardware
        - check transport lock ownership and read/write boundaries
        - verify that empty FIFO polling leaves protocol tracing disabled

    This file intentionally does NOT contain:

        - real port I/O or sleeping
        - MEC EMI data-window emulation
        - Haiku ABI or concurrent-queue validation
*/

#include "TestFramework.h"
#include "CrosEcTestHelpers.h"
#include "CrosEcLpcTransport.h"
#include "CrosEcDebug.h"
#include <lock.h>
#include <stdint.h>

#if !defined(HAIKU_CROS_EC_TRANSPORT_TEST)
#	error This suite requires the transport test stubs.
#endif

#if !defined(__i386__) && !defined(__x86_64__)
#	error The LPC simulator requires an x86 or x86_64 compiler target.
#endif

/* ------------------------------------------------------------------------- */
/* Simulated kernel and direct LPC state                                     */
/* ------------------------------------------------------------------------- */

/*
    Tests run serially. This state models the direct LPC packet window and
    forces the MEC signature probe to fall back to direct access. Lock-depth
    assertions check ownership at each I/O operation, not real concurrency.
    The 65536-byte array represents all possible 16-bit x86 port addresses.
*/

static uint8_t sPorts[65536];
static uint8_t sRequest[CrosEc::kLpcHostPacketBytes];
static std::vector<uint8_t> sReply;
static uint8_t sHostResult;
static bool sResponseReady;
static unsigned int sPortOperations;
static unsigned int sLogMessages;
static size_t sPacketBytesRead;
static int sLockDepth;


void
MockLock(mutex&)
{
	TEST_ASSERT_EQ(sLockDepth, 0);
	sLockDepth++;
}


void
MockUnlock(mutex&)
{
	TEST_ASSERT_EQ(sLockDepth, 1);
	sLockDepth--;
}


bigtime_t
system_time()
{
	/* Advance the same 50 microseconds as the transport's ready-poll delay. */
	static bigtime_t now = 0;
	now += 50;
	return now;
}


status_t
snooze(bigtime_t)
{
	return B_OK;
}


void
FakeDprintf(const char*, ...)
{
	sLogMessages++;
}


uint8_t
in8(uint16_t address)
{
	TEST_ASSERT_EQ(sLockDepth, 1);
	sPortOperations++;
	if (address == CrosEc::kLpcAddrHostCmd)
		return 0;
	if (address == CrosEc::kLpcAddrHostData)
		return sHostResult;
	if (address == CrosEc::kLpcAddrMemmap + CrosEc::kMemmapIdOffset)
		return 'E';
	if (address == CrosEc::kLpcAddrMemmap + CrosEc::kMemmapIdOffset + 1)
		return 'C';
	if (sResponseReady && address >= CrosEc::kLpcAddrHostPacket
		&& address < CrosEc::kLpcAddrHostPacket + CrosEc::kLpcHostPacketBytes) {
		size_t offset = address - CrosEc::kLpcAddrHostPacket;
		TEST_ASSERT(offset < sReply.size());
		sPacketBytesRead++;
		return sReply[offset];
	}
	return sPorts[address];
}


void
out8(uint8_t value, uint16_t address)
{
	TEST_ASSERT_EQ(sLockDepth, 1);
	sPortOperations++;
	if (address == CrosEc::kLpcAddrHostCmd) {
		TEST_ASSERT_EQ(value, CrosEc::kCommandProtocol3);
		memcpy(sRequest, sPorts + CrosEc::kLpcAddrHostPacket, sizeof(sRequest));
		sResponseReady = true;
	} else {
		sPorts[address] = value;
	}
}

/* ------------------------------------------------------------------------- */
/* Fixture setup and response helpers                                        */
/* ------------------------------------------------------------------------- */

static void
ResetFixture(CrosEcLpcTransport& transport)
{
	TEST_ASSERT_EQ(sLockDepth, 0);
	memset(sPorts, 0, sizeof(sPorts));
	memset(sRequest, 0, sizeof(sRequest));
	sReply.clear();
	sHostResult = CrosEc::kResultSuccess;
	sResponseReady = false;
	sPortOperations = 0;
	sLogMessages = 0;
	sPacketBytesRead = 0;
	transport.Reset();
}


static void
FixChecksum()
{
	sReply[1] = 0;
	sReply[1] = static_cast<uint8_t>(
		0 - CrosEc::ComputeChecksum(&sReply[0], sReply.size()));
}


static status_t
ReadReply(CrosEcLpcTransport& transport, uint8_t* output,
	size_t capacity, size_t& actual, uint16_t& result)
{
	return transport.Command(CrosEc::kCmdGetProtocolInfo, 0, nullptr, 0,
		output, capacity, actual, result);
}

/* ------------------------------------------------------------------------- */
/* Transport regressions                                                     */
/* ------------------------------------------------------------------------- */

TEST_CASE(Lpc_OverflowPublishesValidatedLengthAndResultWithoutCopying)
{
	CrosEcLpcTransport transport;
	ResetFixture(transport);
	uint8_t payload[] = { 1, 2, 3, 4 };
	sReply = CrosEcTest::BuildHostResponsePacket(0x1234, payload, sizeof(payload));
	uint8_t output[] = { 0xa5, 0xa5 };
	size_t actual = 99;
	uint16_t result = 99;
	TEST_ASSERT_EQ(ReadReply(transport, output, sizeof(output), actual, result),
		B_BUFFER_OVERFLOW);
	TEST_ASSERT_EQ(actual, sizeof(payload));
	TEST_ASSERT_EQ(result, 0x1234);
	TEST_ASSERT_EQ(output[0], 0xa5);
	TEST_ASSERT_EQ(output[1], 0xa5);
	TEST_ASSERT_EQ(sPacketBytesRead, sReply.size());
}


TEST_CASE(Lpc_BadChecksumTakesPrecedenceOverCallerOverflow)
{
	CrosEcLpcTransport transport;
	ResetFixture(transport);
	uint8_t payload[] = { 1, 2, 3, 4 };
	sReply = CrosEcTest::BuildHostResponsePacket(0x1234, payload, sizeof(payload));
	sReply[CrosEc::kProtocolHeaderBytes] ^= 1;
	uint8_t output[] = { 0xa5, 0xa5 };
	size_t actual = 99;
	uint16_t result = 99;
	TEST_ASSERT_EQ(ReadReply(transport, output, sizeof(output), actual, result),
		B_BAD_DATA);
	TEST_ASSERT_EQ(actual, static_cast<size_t>(0));
	TEST_ASSERT_EQ(result, CrosEc::kResultError);
	TEST_ASSERT_EQ(output[0], 0xa5);
	TEST_ASSERT_EQ(output[1], 0xa5);
	TEST_ASSERT_EQ(sPacketBytesRead, sReply.size());
}


TEST_CASE(Lpc_MalformedHeadersDoNotPublishOutput)
{
	for (size_t offset : { size_t(0), size_t(6), size_t(7) }) {
		CrosEcLpcTransport transport;
		ResetFixture(transport);
		uint8_t payload[] = { 1, 2, 3, 4 };
		sReply = CrosEcTest::BuildHostResponsePacket(0, payload, sizeof(payload));
		sReply[offset] ^= 1;
		FixChecksum();
		uint8_t output[] = { 0xa5 };
		size_t actual = 99;
		uint16_t result = 99;
		TEST_ASSERT_EQ(ReadReply(transport, output, sizeof(output), actual, result),
			B_BAD_DATA);
		TEST_ASSERT_EQ(actual, static_cast<size_t>(0));
		TEST_ASSERT_EQ(result, CrosEc::kResultError);
		TEST_ASSERT_EQ(output[0], 0xa5);
	}
}


TEST_CASE(Lpc_RejectsUntrustedLengthBeyondPacketWindow)
{
	for (uint16_t length : { uint16_t(249), uint16_t(0x0100), uint16_t(0xffff) }) {
		CrosEcLpcTransport transport;
		ResetFixture(transport);
		sReply = CrosEcTest::BuildHostResponsePacket(0, nullptr, 0);
		sReply[4] = static_cast<uint8_t>(length & 0xff);
		sReply[5] = static_cast<uint8_t>(length >> 8);
		FixChecksum();
		uint8_t output[] = { 0xa5 };
		size_t actual = 99;
		uint16_t result = 99;
		TEST_ASSERT_EQ(ReadReply(transport, output, sizeof(output), actual, result),
			B_BAD_DATA);
		TEST_ASSERT_EQ(actual, static_cast<size_t>(0));
		TEST_ASSERT_EQ(result, CrosEc::kResultError);
		TEST_ASSERT_EQ(output[0], 0xa5);
		TEST_ASSERT_EQ(sPacketBytesRead, CrosEc::kProtocolHeaderBytes);
	}
}


TEST_CASE(Lpc_MatrixDimensionsAreValidatedBeforeNarrowing)
{
	struct Matrix {
		uint32_t rows;
		uint32_t cols;
		uint8_t reserved;
		bool valid;
	};
	const Matrix cases[] = {
		{ 8, 18, 0, true }, { 1, 1, 0, true }, { 264, 13, 0, false },
		{ 8, 274, 0, false }, { 0, 13, 0, false }, { 8, 0, 0, false },
		{ 0xffffffffU, 13, 0, false }, { 8, 19, 0, false }, { 8, 13, 1, false }
	};
	for (const Matrix& matrix : cases) {
		CrosEcLpcTransport transport;
		ResetFixture(transport);
		uint8_t payload[9] = {};
		TEST_ASSERT(CrosEc::WriteLittleEndian32(matrix.rows, payload, 4));
		TEST_ASSERT(CrosEc::WriteLittleEndian32(matrix.cols, payload + 4, 4));
		payload[8] = matrix.reserved;
		sReply = CrosEcTest::BuildHostResponsePacket(0, payload, sizeof(payload));
		uint8_t rows = 99;
		uint8_t cols = 99;
		TEST_ASSERT_EQ(transport.QueryMatrixInfo(rows, cols),
			matrix.valid ? B_OK : B_BAD_DATA);
		TEST_ASSERT_EQ(rows, matrix.valid ? matrix.rows : 0);
		TEST_ASSERT_EQ(cols, matrix.valid ? matrix.cols : 0);
		TEST_ASSERT_EQ(sRequest[8], CrosEc::kMkbpInfoKeyboard);
		TEST_ASSERT_EQ(sRequest[9], CrosEc::kMkbpEventKeyMatrix);
	}
}


TEST_CASE(Lpc_CommandVersionQueryUsesLittleEndianRequestsAndResponses)
{
	for (uint16_t command : { uint16_t(0x67), uint16_t(0xff), uint16_t(0x100),
			uint16_t(0x1234), uint16_t(0xffff) }) {
		CrosEcLpcTransport transport;
		ResetFixture(transport);
		uint8_t payload[] = { 0x85, 0, 0, 0x80 };
		sReply = CrosEcTest::BuildHostResponsePacket(0, payload, sizeof(payload));
		uint32_t mask = 0;
		TEST_ASSERT_EQ(transport.QueryCommandVersionMask(command, mask), B_OK);
		TEST_ASSERT_EQ(mask, 0x80000085U);
		TEST_ASSERT_EQ(sRequest[2], CrosEc::kCmdGetCmdVersions);
		TEST_ASSERT_EQ(sRequest[3], 0);
		TEST_ASSERT_EQ(sRequest[4], command <= 0xff ? 0 : 1);
		TEST_ASSERT_EQ(sRequest[6], command <= 0xff ? 1 : 2);
		TEST_ASSERT_EQ(sRequest[7], 0);
		TEST_ASSERT_EQ(sRequest[8], command & 0xff);
		if (command > 0xff)
			TEST_ASSERT_EQ(sRequest[9], command >> 8);
		TEST_ASSERT_EQ(CrosEc::ComputeChecksum(sRequest, 8 + sRequest[6]), 0);
	}
}


TEST_CASE(Lpc_DetectionRejectsSparseMaskWithNoUsableVersion)
{
	CrosEcLpcTransport transport;
	ResetFixture(transport);
	uint8_t payload[] = { 0x30, 0, 0, 0 };
	sReply = CrosEcTest::BuildHostResponsePacket(0, payload, sizeof(payload));
	uint8_t version = 99;
	TEST_ASSERT_EQ(transport.DetectMkbpEventVersion(version), B_NOT_SUPPORTED);
	TEST_ASSERT_EQ(version, 0);
}


TEST_CASE(Lpc_MkbpEventUsesVersionSpecificCapacities)
{
	const size_t capacities[] = { 13, 16, 16, 18 };
	for (uint8_t version = 0; version < 4; version++) {
		for (size_t size : { size_t(0), size_t(1), capacities[version] + 1,
				capacities[version] + 2 }) {
			CrosEcLpcTransport transport;
			ResetFixture(transport);
			std::vector<uint8_t> event(size, 0x5a);
			if (size > 0)
				event[0] = 0x80 | CrosEc::kMkbpEventKeyMatrix;
			sReply = CrosEcTest::BuildHostResponsePacket(0,
				event.empty() ? nullptr : &event[0], event.size());
			uint8_t output[18];
			memset(output, 0xa5, sizeof(output));
			uint8_t type = 99;
			bool more = true;
			size_t actual = 99;
			status_t expected = size == 0 ? B_BAD_DATA :
				(size > capacities[version] + 1 ? B_BUFFER_OVERFLOW : B_OK);
			TEST_ASSERT_EQ(transport.ReadNextMkbpEvent(version, type, more,
				output, capacities[version], actual), expected);
			TEST_ASSERT_EQ(sRequest[4], version);
			if (expected == B_OK) {
				TEST_ASSERT_EQ(type, CrosEc::kMkbpEventKeyMatrix);
				TEST_ASSERT(more);
				TEST_ASSERT_EQ(actual, size - 1);
				for (size_t index = 0; index < actual; index++)
					TEST_ASSERT_EQ(output[index], 0x5a);
				for (size_t index = actual; index < sizeof(output); index++)
					TEST_ASSERT_EQ(output[index], 0xa5);
			} else {
				TEST_ASSERT_EQ(type, 0);
				TEST_ASSERT(!more);
				TEST_ASSERT_EQ(actual, static_cast<size_t>(0));
				for (uint8_t byte : output)
					TEST_ASSERT_EQ(byte, 0xa5);
			}
		}
	}
}


TEST_CASE(Lpc_MkbpRejectsInvalidCapacityAndVersionBeforePortIO)
{
	const size_t capacities[] = { 13, 16, 16, 18 };
	for (uint8_t version = 0; version < 5; version++) {
		CrosEcLpcTransport transport;
		ResetFixture(transport);
		uint8_t output[18] = {};
		uint8_t type = 99;
		bool more = true;
		size_t actual = 99;
		TEST_ASSERT_EQ(transport.ReadNextMkbpEvent(version, type, more, output,
			version < 4 ? capacities[version] - 1 : 18, actual),
			version < 4 ? B_BAD_VALUE : B_NOT_SUPPORTED);
		TEST_ASSERT_EQ(type, 0);
		TEST_ASSERT(!more);
		TEST_ASSERT_EQ(actual, static_cast<size_t>(0));
		TEST_ASSERT_EQ(sPortOperations, 0U);
	}
}


TEST_CASE(Lpc_EmptyFifoDoesNotLogEveryPoll)
{
	for (bool register_result : { false, true }) {
		CrosEcLpcTransport transport;
		ResetFixture(transport);
		sReply = CrosEcTest::BuildHostResponsePacket(
			CrosEc::kResultUnavailable, nullptr, 0);
		TEST_ASSERT_EQ(transport.Probe(), B_OK);
		unsigned int logs_before = sLogMessages;
		if (register_result)
			sHostResult = CrosEc::kResultUnavailable;
		for (unsigned int poll = 0; poll < 100; poll++) {
			uint8_t output[18] = {};
			uint8_t type = 99;
			bool more = true;
			size_t actual = 99;
			TEST_ASSERT_EQ(transport.ReadNextMkbpEvent(3, type, more, output,
				sizeof(output), actual), B_WOULD_BLOCK);
			TEST_ASSERT_EQ(type, 0);
			TEST_ASSERT(!more);
			TEST_ASSERT_EQ(actual, static_cast<size_t>(0));
		}
		TEST_ASSERT_EQ(sLogMessages, logs_before);
	}
	int evaluated = 0;
	CROS_EC_TRACE("disabled argument %d\n", ++evaluated);
	TEST_ASSERT_EQ(evaluated, 0);
}


TEST_CASE(Lpc_InvalidCommandArgumentsDoNotProbe)
{
	CrosEcLpcTransport transport;
	ResetFixture(transport);
	uint8_t data = 0xa5;
	size_t actual = 99;
	uint16_t result = 99;
	TEST_ASSERT_EQ(transport.Command(0x61, 0, nullptr, 1, &data, 1,
		actual, result), B_BAD_VALUE);
	TEST_ASSERT_EQ(transport.Command(0x61, 0, &data, 249, &data, 1,
		actual, result), B_BAD_VALUE);
	TEST_ASSERT_EQ(transport.Command(0x61, 0, nullptr, 0, nullptr, 1,
		actual, result), B_BAD_VALUE);
	TEST_ASSERT_EQ(transport.Command(0x61, 0, nullptr, 0, &data, 257,
		actual, result), B_BAD_VALUE);
	TEST_ASSERT_EQ(actual, static_cast<size_t>(0));
	TEST_ASSERT_EQ(result, CrosEc::kResultError);
	TEST_ASSERT_EQ(sPortOperations, 0U);
	TEST_ASSERT_EQ(data, 0xa5);
}


TEST_CASE(Lpc_MaximumPacketStaysWithinPortWindow)
{
	CrosEcLpcTransport transport;
	ResetFixture(transport);
	uint8_t payload[248];
	memset(payload, 0x5a, sizeof(payload));
	sReply = CrosEcTest::BuildHostResponsePacket(0, payload, sizeof(payload));
	uint8_t output[248] = {};
	size_t actual = 99;
	uint16_t result = 99;
	TEST_ASSERT_EQ(transport.Command(0x61, 0, payload, sizeof(payload),
		output, sizeof(output), actual, result), B_OK);
	TEST_ASSERT_EQ(actual, sizeof(payload));
	TEST_ASSERT_EQ(result, CrosEc::kResultSuccess);
	TEST_ASSERT_EQ(memcmp(output, payload, sizeof(payload)), 0);
	TEST_ASSERT_EQ(memcmp(sRequest + 8, payload, sizeof(payload)), 0);
	TEST_ASSERT_EQ(CrosEc::ComputeChecksum(sRequest, sizeof(sRequest)), 0);
	TEST_ASSERT_EQ(sPacketBytesRead, CrosEc::kLpcHostPacketBytes);
}

/* end of CrosEcLpcTransportTests.cpp */
