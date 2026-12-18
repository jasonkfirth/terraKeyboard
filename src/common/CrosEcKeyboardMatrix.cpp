/*
    Project: Haiku ChromeOS EC Port
    --------------------------------

    File: CrosEcKeyboardMatrix.cpp

    Purpose:

        Implement the keyboard matrix state tracking used by the Haiku
        ChromeOS EC keyboard path.

    Responsibilities:

        - compare successive matrix snapshots
        - ignore ghosted states the same way Linux does
        - report row and column transitions to a caller-supplied sink

    This file intentionally does NOT contain:

        - Haiku keycode translation
        - EC transport I/O
        - policy for special keys such as SysRq
*/

#include "CrosEcKeyboardMatrix.h"

#include <string.h>

namespace CrosEc {

/* ------------------------------------------------------------------------- */
/* Local helpers                                                             */
/* ------------------------------------------------------------------------- */

static uint8_t
RoundUpShiftForColumnCount(uint8_t columns)
{
	uint8_t shift = 0;
	uint8_t value = 1;

	while (value < columns) {
		value <<= 1;
		shift++;
	}

	return shift;
}


static uint8_t
CountSetBits(uint8_t value)
{
	uint8_t count = 0;

	while (value != 0) {
		if ((value & 1) != 0)
			count++;

		value >>= 1;
	}

	return count;
}

/* ------------------------------------------------------------------------- */
/* Keyboard matrix decoder                                                   */
/* ------------------------------------------------------------------------- */

void
KeyboardMatrixDecoder::Clear()
{
	fRows = 0;
	fColumns = 0;
	fRowShift = 0;
	fGhostFilterEnabled = false;
	memset(fKeycodes, 0, sizeof(fKeycodes));
	memset(fValidKeys, 0, sizeof(fValidKeys));
	memset(fOldMatrix, 0, sizeof(fOldMatrix));
}


bool
KeyboardMatrixDecoder::SetLayout(const KeyboardMatrixLayout& layout)
{
	if (layout.rows == 0 || layout.rows > kMaxKeyboardRows)
		return false;

	if (layout.cols == 0 || layout.cols > kMaxKeyboardColumns)
		return false;

	if (layout.keycode_count > kMaxKeyboardScanCodes)
		return false;

	fRows = layout.rows;
	fColumns = layout.cols;
	fRowShift = RoundUpShiftForColumnCount(fColumns);
	fGhostFilterEnabled = layout.ghost_filter_enabled;

	memset(fKeycodes, 0, sizeof(fKeycodes));
	if (layout.keycode_count > 0)
		memcpy(fKeycodes, layout.keycodes,
			layout.keycode_count * sizeof(layout.keycodes[0]));

	memset(fOldMatrix, 0, sizeof(fOldMatrix));
	ComputeValidKeys();
	return true;
}


void
KeyboardMatrixDecoder::Reset()
{
	memset(fOldMatrix, 0, sizeof(fOldMatrix));
}


bool
KeyboardMatrixDecoder::ProcessMatrixState(const uint8_t* matrix,
	size_t matrix_size, const KeyboardMatrixSink& sink)
{
	if (matrix == nullptr)
		return false;

	if (matrix_size != fColumns)
		return false;

	if (fGhostFilterEnabled && HasGhosting(matrix))
		return true;

	for (uint8_t col = 0; col < fColumns; col++) {
		for (uint8_t row = 0; row < fRows; row++) {
			uint8_t bit = static_cast<uint8_t>(1U << row);
			bool new_state = (matrix[col] & bit) != 0;
			bool old_state = (fOldMatrix[col] & bit) != 0;

			if ((fValidKeys[col] & bit) == 0)
				continue;

			if (new_state == old_state)
				continue;

			size_t index = MatrixIndex(row, col);
			if (index >= kMaxKeyboardScanCodes)
				continue;

			KeyboardMatrixChange change;
			change.row = row;
			change.col = col;
			change.scan_code = fKeycodes[index];
			change.pressed = new_state;
			if (sink.handle_change != nullptr)
				sink.handle_change(sink.cookie, change);
		}

		fOldMatrix[col] = matrix[col];
	}

	if (sink.handle_sync != nullptr)
		sink.handle_sync(sink.cookie);
	return true;
}


uint8_t
KeyboardMatrixDecoder::Rows() const
{
	return fRows;
}


uint8_t
KeyboardMatrixDecoder::Columns() const
{
	return fColumns;
}


bool
KeyboardMatrixDecoder::HasGhosting(const uint8_t* matrix) const
{
	/*
	    This follows the Linux cros_ec_keyb.c logic closely.

	    For any two columns, if more than one valid row is shared between the
	    pressed bits in those columns, the matrix contains a classic ghosting
	    pattern and Linux ignores the whole state snapshot.
	*/

	for (uint8_t col1 = 0; col1 < fColumns; col1++) {
		uint8_t value1 = matrix[col1] & fValidKeys[col1];

		for (uint8_t col2 = static_cast<uint8_t>(col1 + 1);
				col2 < fColumns; col2++) {
			uint8_t value2 = matrix[col2] & fValidKeys[col2];
			if (CountSetBits(value1 & value2) > 1)
				return true;
		}
	}

	return false;
}


void
KeyboardMatrixDecoder::ComputeValidKeys()
{
	memset(fValidKeys, 0, sizeof(fValidKeys));

	for (uint8_t col = 0; col < fColumns; col++) {
		for (uint8_t row = 0; row < fRows; row++) {
			size_t index = MatrixIndex(row, col);
			if (index >= kMaxKeyboardScanCodes)
				continue;

			if (fKeycodes[index] != 0)
				fValidKeys[col] = static_cast<uint8_t>(
					fValidKeys[col] | (1U << row));
		}
	}
}


size_t
KeyboardMatrixDecoder::MatrixIndex(uint8_t row, uint8_t col) const
{
	return static_cast<size_t>(row) << fRowShift | col;
}

} /* namespace CrosEc */

/* end of CrosEcKeyboardMatrix.cpp */
