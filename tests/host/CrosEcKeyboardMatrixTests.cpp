/*
    Project: Haiku ChromeOS EC Port
    --------------------------------

    File: CrosEcKeyboardMatrixTests.cpp

    Purpose:

        Validate the shared ChromeOS EC keyboard matrix decoder.

    Responsibilities:

        - test layout validation
        - test key transition reporting
        - test ghost filtering and reset behavior

    This file intentionally does NOT contain:

        - EC packet parsing tests
        - Haiku input_server tests
        - transport tests
*/

#include "CrosEcTestHelpers.h"
#include "TestFramework.h"

TEST_CASE(KeyboardMatrix_RejectsInvalidLayout)
{
	CrosEc::KeyboardMatrixDecoder decoder;
	decoder.Clear();
	CrosEc::KeyboardMatrixLayout layout =
		CrosEcTest::MakeKeyboardLayout(0, 13, true);

	TEST_ASSERT(!decoder.SetLayout(layout));

	layout = CrosEcTest::MakeKeyboardLayout(8,
		static_cast<uint8_t>(CrosEc::kMaxKeyboardColumns + 1), true);
	TEST_ASSERT(!decoder.SetLayout(layout));
}


TEST_CASE(KeyboardMatrix_EmitsPressAndReleaseTransitions)
{
	CrosEc::KeyboardMatrixDecoder decoder;
	decoder.Clear();
	CrosEc::KeyboardMatrixLayout layout =
		CrosEcTest::MakeKeyboardLayout(3, 3, true);
	CrosEcTest::SetKeycode(layout, 1, 2, 42);
	TEST_ASSERT(decoder.SetLayout(layout));
	TEST_ASSERT_EQ(decoder.Rows(), static_cast<uint8_t>(3));
	TEST_ASSERT_EQ(decoder.Columns(), static_cast<uint8_t>(3));

	CrosEcTest::CollectingSink sink;
	uint8_t matrix_press[] = { 0x00, 0x00, 0x02 };
	uint8_t matrix_release[] = { 0x00, 0x00, 0x00 };

	TEST_ASSERT(decoder.ProcessMatrixState(matrix_press, sizeof(matrix_press),
		sink));
	TEST_ASSERT_EQ(sink.changes.size(), static_cast<size_t>(1));
	TEST_ASSERT_EQ(sink.changes[0].row, 1);
	TEST_ASSERT_EQ(sink.changes[0].col, 2);
	TEST_ASSERT_EQ(sink.changes[0].scan_code, 42);
	TEST_ASSERT_NE(sink.changes[0].scan_code, static_cast<uint16_t>(0));
	TEST_ASSERT(sink.changes[0].pressed);
	TEST_ASSERT_EQ(sink.sync_count, 1);

	TEST_ASSERT(decoder.ProcessMatrixState(matrix_release,
		sizeof(matrix_release), sink));
	TEST_ASSERT_EQ(sink.changes.size(), static_cast<size_t>(2));
	TEST_ASSERT(!sink.changes[1].pressed);
	TEST_ASSERT_EQ(sink.sync_count, 2);
}


TEST_CASE(KeyboardMatrix_UnchangedStateStillProducesSync)
{
	CrosEc::KeyboardMatrixDecoder decoder;
	decoder.Clear();
	CrosEc::KeyboardMatrixLayout layout =
		CrosEcTest::MakeKeyboardLayout(3, 3, true);
	CrosEcTest::SetKeycode(layout, 0, 0, 7);
	TEST_ASSERT(decoder.SetLayout(layout));

	CrosEcTest::CollectingSink sink;
	uint8_t matrix[] = { 0x01, 0x00, 0x00 };

	TEST_ASSERT(decoder.ProcessMatrixState(matrix, sizeof(matrix), sink));
	TEST_ASSERT(decoder.ProcessMatrixState(matrix, sizeof(matrix), sink));
	TEST_ASSERT_EQ(sink.changes.size(), static_cast<size_t>(1));
	TEST_ASSERT_EQ(sink.sync_count, 2);
}


TEST_CASE(KeyboardMatrix_ResetMakesCurrentStateLookNewAgain)
{
	CrosEc::KeyboardMatrixDecoder decoder;
	decoder.Clear();
	CrosEc::KeyboardMatrixLayout layout =
		CrosEcTest::MakeKeyboardLayout(3, 3, true);
	CrosEcTest::SetKeycode(layout, 2, 1, 55);
	TEST_ASSERT(decoder.SetLayout(layout));

	CrosEcTest::CollectingSink sink;
	uint8_t matrix[] = { 0x00, 0x04, 0x00 };

	TEST_ASSERT(decoder.ProcessMatrixState(matrix, sizeof(matrix), sink));
	TEST_ASSERT_EQ(sink.changes.size(), static_cast<size_t>(1));

	decoder.Reset();
	TEST_ASSERT(decoder.ProcessMatrixState(matrix, sizeof(matrix), sink));
	TEST_ASSERT_EQ(sink.changes.size(), static_cast<size_t>(2));
	TEST_ASSERT(sink.changes[1].pressed);
}


TEST_CASE(KeyboardMatrix_GhostFilterSuppressesGhostedMatrixState)
{
	CrosEc::KeyboardMatrixDecoder decoder;
	decoder.Clear();
	CrosEc::KeyboardMatrixLayout layout =
		CrosEcTest::MakeKeyboardLayout(3, 2, true);
	CrosEcTest::SetKeycode(layout, 0, 0, 10);
	CrosEcTest::SetKeycode(layout, 1, 0, 11);
	CrosEcTest::SetKeycode(layout, 0, 1, 12);
	CrosEcTest::SetKeycode(layout, 1, 1, 13);
	TEST_ASSERT(decoder.SetLayout(layout));

	CrosEcTest::CollectingSink sink;
	uint8_t ghosted_matrix[] = { 0x03, 0x03 };
	uint8_t valid_matrix[] = { 0x01, 0x00 };

	TEST_ASSERT(decoder.ProcessMatrixState(ghosted_matrix,
		sizeof(ghosted_matrix), sink));
	TEST_ASSERT_EQ(sink.changes.size(), static_cast<size_t>(0));
	TEST_ASSERT_EQ(sink.sync_count, 0);

	TEST_ASSERT(decoder.ProcessMatrixState(valid_matrix, sizeof(valid_matrix),
		sink));
	TEST_ASSERT_EQ(sink.changes.size(), static_cast<size_t>(1));
	TEST_ASSERT_EQ(sink.changes[0].scan_code, 10);
	TEST_ASSERT_EQ(sink.sync_count, 1);
}


TEST_CASE(KeyboardMatrix_IgnoresUnmappedBits)
{
	CrosEc::KeyboardMatrixDecoder decoder;
	decoder.Clear();
	CrosEc::KeyboardMatrixLayout layout =
		CrosEcTest::MakeKeyboardLayout(3, 2, true);
	CrosEcTest::SetKeycode(layout, 0, 0, 21);
	TEST_ASSERT(decoder.SetLayout(layout));

	CrosEcTest::CollectingSink sink;
	uint8_t matrix[] = { 0x04, 0x00 };

	TEST_ASSERT(decoder.ProcessMatrixState(matrix, sizeof(matrix), sink));
	TEST_ASSERT_EQ(sink.changes.size(), static_cast<size_t>(0));
	TEST_ASSERT_EQ(sink.sync_count, 1);
}


TEST_CASE(KeyboardMatrix_RejectsWrongMatrixSize)
{
	CrosEc::KeyboardMatrixDecoder decoder;
	decoder.Clear();
	CrosEc::KeyboardMatrixLayout layout =
		CrosEcTest::MakeKeyboardLayout(3, 3, true);
	CrosEcTest::SetKeycode(layout, 0, 0, 1);
	TEST_ASSERT(decoder.SetLayout(layout));

	CrosEcTest::CollectingSink sink;
	uint8_t matrix[] = { 0x01, 0x00 };

	TEST_ASSERT(!decoder.ProcessMatrixState(matrix, sizeof(matrix), sink));
	TEST_ASSERT_EQ(sink.changes.size(), static_cast<size_t>(0));
	TEST_ASSERT_EQ(sink.sync_count, 0);
}

/* end of CrosEcKeyboardMatrixTests.cpp */
