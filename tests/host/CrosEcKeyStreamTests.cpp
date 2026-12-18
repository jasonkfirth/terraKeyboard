/*
    Project: Haiku ChromeOS EC Port
    --------------------------------

    File: CrosEcKeyStreamTests.cpp

    Purpose:

        Verify that bounded keyboard streams keep each reader's key state
        consistent during normal delivery, failed copies, and overflow.

    Responsibilities:

        - check ordered transitions and timestamps through queue wraparound
        - exercise lost-release recovery and independent reader progress
        - verify retry, keycode bounds, reset, and release-all behavior

    This file intentionally does NOT contain:

        - driver locks or user-memory copies
        - hardware polling or Haiku input_server integration
*/

#include "TestFramework.h"

#include "../../src/common/CrosEcKeyStream.h"

namespace {

template<size_t Capacity>
void
ExpectNext(CrosEc::KeyStream<Capacity>& stream, uint32_t keycode,
	bool pressed, int64_t timestamp)
{
	CrosEc::KeyPacket packet = {};
	TEST_ASSERT(stream.Peek(packet));
	TEST_ASSERT_EQ(packet.keycode, keycode);
	TEST_ASSERT_EQ(packet.pressed, pressed);
	TEST_ASSERT_EQ(packet.timestamp, timestamp);
	stream.Consume(packet);
}


template<size_t Capacity>
void
ExpectEmpty(CrosEc::KeyStream<Capacity>& stream)
{
	CrosEc::KeyPacket packet = {};
	TEST_ASSERT(!stream.Peek(packet));
}

} /* anonymous namespace */

/* ------------------------------------------------------------------------- */
/* Ordered delivery and failed-copy retries                                  */
/* ------------------------------------------------------------------------- */

TEST_CASE(KeyStream_PreservesSequenceAndTimestampsAcrossWraparound)
{
	CrosEc::KeyStream<3> stream;
	stream.Clear();
	stream.Update(20, true, 100);
	stream.Update(10, true, 200);
	stream.Update(20, false, 300);
	ExpectNext(stream, 20, true, 100);
	ExpectNext(stream, 10, true, 200);

	stream.Update(10, false, 400);
	stream.Update(30, true, 500);
	ExpectNext(stream, 20, false, 300);
	ExpectNext(stream, 10, false, 400);
	ExpectNext(stream, 30, true, 500);
	ExpectEmpty(stream);
	TEST_ASSERT_EQ(stream.Overflows(), 0U);
}


TEST_CASE(KeyStream_RepeatedPeekPreservesEventUntilConsumed)
{
	CrosEc::KeyStream<2> stream;
	stream.Clear();
	stream.Update(42, true, 100);
	stream.Update(42, false, 200);

	/* A failed user copy leaves Consume uncalled while the event is retried. */
	for (int attempt = 0; attempt < 3; attempt++) {
		CrosEc::KeyPacket packet = {};
		TEST_ASSERT(stream.Peek(packet));
		TEST_ASSERT_EQ(packet.keycode, 42U);
		TEST_ASSERT(packet.pressed);
		TEST_ASSERT_EQ(packet.timestamp, 100);
	}
	ExpectNext(stream, 42, true, 100);
	ExpectNext(stream, 42, false, 200);
	ExpectEmpty(stream);
}


TEST_CASE(KeyStream_IgnoresDuplicateStatesWithoutOverflow)
{
	CrosEc::KeyStream<1> stream;
	stream.Clear();
	stream.Update(42, false, 50);
	ExpectEmpty(stream);
	stream.Update(42, true, 100);
	stream.Update(42, true, 200);
	ExpectNext(stream, 42, true, 100);
	stream.Update(42, false, 300);
	stream.Update(42, false, 400);
	ExpectNext(stream, 42, false, 300);
	ExpectEmpty(stream);
	TEST_ASSERT_EQ(stream.Overflows(), 0U);
}

/* ------------------------------------------------------------------------- */
/* Overflow reconciliation                                                   */
/* ------------------------------------------------------------------------- */

TEST_CASE(KeyStream_OverflowRecoversLostReleaseBeforeNewPresses)
{
	CrosEc::KeyStream<2> stream;
	stream.Clear();
	stream.Update(200, true, 100);
	ExpectNext(stream, 200, true, 100);

	/*
	    The release falls out of the queue when the third transition arrives.
	    A high-numbered delivered key must be released before lower new keys.
	*/
	stream.Update(200, false, 200);
	stream.Update(7, true, 300);
	stream.Update(8, true, 400);
	TEST_ASSERT_EQ(stream.Overflows(), 1U);
	for (int attempt = 0; attempt < 3; attempt++) {
		CrosEc::KeyPacket packet = {};
		TEST_ASSERT(stream.Peek(packet));
		TEST_ASSERT_EQ(packet.keycode, 200U);
		TEST_ASSERT(!packet.pressed);
		TEST_ASSERT_EQ(packet.timestamp, 400);
	}
	ExpectNext(stream, 200, false, 400);
	ExpectNext(stream, 7, true, 400);
	ExpectNext(stream, 8, true, 400);
	ExpectEmpty(stream);

	/* Recovery must return to timestamped FIFO delivery once states agree. */
	stream.Update(8, false, 500);
	stream.Update(7, false, 600);
	ExpectNext(stream, 8, false, 500);
	ExpectNext(stream, 7, false, 600);
	ExpectEmpty(stream);
}


TEST_CASE(KeyStream_RecoveryTracksChangesWhileReaderIsStalled)
{
	CrosEc::KeyStream<2> stream;
	stream.Clear();
	stream.Update(200, true, 100);
	ExpectNext(stream, 200, true, 100);
	stream.Update(200, false, 200);
	stream.Update(7, true, 300);
	stream.Update(8, true, 400);
	stream.Update(7, false, 500);
	stream.Update(8, false, 600);
	stream.Update(9, true, 700);

	/* Keys 7 and 8 were never delivered, so neither needs a synthetic release. */
	ExpectNext(stream, 200, false, 700);
	ExpectNext(stream, 9, true, 700);
	ExpectEmpty(stream);
	TEST_ASSERT_EQ(stream.Overflows(), 1U);
}


TEST_CASE(KeyStream_ReleaseAllRecoversEveryDeliveredKeyAfterOverflow)
{
	CrosEc::KeyStream<1> stream;
	stream.Clear();
	stream.Update(200, true, 100);
	ExpectNext(stream, 200, true, 100);
	stream.Update(7, true, 200);
	ExpectNext(stream, 7, true, 200);
	stream.ReleaseAll(300);
	ExpectNext(stream, 7, false, 300);
	ExpectNext(stream, 200, false, 300);
	ExpectEmpty(stream);
	TEST_ASSERT_EQ(stream.Overflows(), 1U);
	stream.ReleaseAll(400);
	ExpectEmpty(stream);
}

/* ------------------------------------------------------------------------- */
/* Bounds, reset, and reader isolation                                        */
/* ------------------------------------------------------------------------- */

TEST_CASE(KeyStream_RejectsInvalidKeycodesWithoutConsumingQueuedEvents)
{
	CrosEc::KeyStream<2> stream;
	stream.Clear();
	stream.Update(1, true, 100);
	stream.Update(255, true, 200);
	const uint32_t invalid_codes[] = { 0, 256, UINT32_MAX };
	for (uint32_t keycode : invalid_codes) {
		stream.Update(keycode, true, 300);
		stream.Update(keycode, false, 400);
		CrosEc::KeyPacket packet = { 500, keycode, true };
		stream.Consume(packet);
	}
	ExpectNext(stream, 1, true, 100);
	ExpectNext(stream, 255, true, 200);
	ExpectEmpty(stream);
	TEST_ASSERT_EQ(stream.Overflows(), 0U);
}


TEST_CASE(KeyStream_ReadersKeepIndependentQueuesAndDeliveredState)
{
	CrosEc::KeyStream<2> desktop;
	CrosEc::KeyStream<2> debugger;
	desktop.Clear();
	debugger.Clear();
	desktop.Update(200, true, 100);
	debugger.Update(200, true, 100);
	ExpectNext(desktop, 200, true, 100);
	ExpectNext(debugger, 200, true, 100);

	/* The desktop keeps up while the debugger stalls through an overflow. */
	desktop.Update(200, false, 200);
	debugger.Update(200, false, 200);
	ExpectNext(desktop, 200, false, 200);
	desktop.Update(7, true, 300);
	debugger.Update(7, true, 300);
	ExpectNext(desktop, 7, true, 300);
	desktop.Update(8, true, 400);
	debugger.Update(8, true, 400);
	ExpectNext(desktop, 8, true, 400);
	ExpectEmpty(desktop);
	TEST_ASSERT_EQ(desktop.Overflows(), 0U);
	TEST_ASSERT_EQ(debugger.Overflows(), 1U);
	ExpectNext(debugger, 200, false, 400);
	ExpectNext(debugger, 7, true, 400);
	ExpectNext(debugger, 8, true, 400);
	ExpectEmpty(debugger);

	/* A debugger read cannot remove a release still needed by the desktop. */
	desktop.Update(7, false, 500);
	debugger.Update(7, false, 500);
	ExpectNext(debugger, 7, false, 500);
	ExpectNext(desktop, 7, false, 500);
	ExpectEmpty(desktop);
	ExpectEmpty(debugger);
}


TEST_CASE(KeyStream_ClearResetsPendingRecoveryAndDeliveredState)
{
	CrosEc::KeyStream<1> stream;
	stream.Clear();
	stream.Update(200, true, 100);
	ExpectNext(stream, 200, true, 100);
	stream.Update(200, false, 200);
	stream.Update(7, true, 300);
	TEST_ASSERT_EQ(stream.Overflows(), 1U);
	stream.Clear();
	ExpectEmpty(stream);
	TEST_ASSERT_EQ(stream.Overflows(), 0U);
	stream.ReleaseAll(400);
	ExpectEmpty(stream);
	stream.Update(200, true, 500);
	ExpectNext(stream, 200, true, 500);
	ExpectEmpty(stream);
}


TEST_CASE(KeyStream_ResetReaderReportsHeldKeysWithoutReplayingOldTaps)
{
	CrosEc::KeyStream<4> stream;
	stream.Clear();
	stream.Update(200, true, 100);
	ExpectNext(stream, 200, true, 100);
	stream.Update(7, true, 200);
	stream.Update(7, false, 300);
	stream.Update(42, true, 400);

	/* A newly attached reader needs current keys, not its predecessor's taps. */
	stream.ResetReader();
	ExpectNext(stream, 42, true, 400);
	ExpectNext(stream, 200, true, 400);
	ExpectEmpty(stream);
	TEST_ASSERT_EQ(stream.Overflows(), 0U);
	stream.Update(200, false, 500);
	ExpectNext(stream, 200, false, 500);
	ExpectEmpty(stream);
}

/* end of CrosEcKeyStreamTests.cpp */
