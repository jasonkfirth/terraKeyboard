/*
    Project: Haiku ChromeOS EC Port
    --------------------------------

    File: CrosEcKeyboardMatrix.h

    Purpose:

        Decode ChromeOS EC keyboard matrix snapshots into stable key
        transition notifications.

    Responsibilities:

        - preserve the Linux keyboard ghost filter behavior
        - compute valid matrix positions from a supplied key map
        - report key presses and releases through a small sink interface

    This file intentionally does NOT contain:

        - ChromeOS EC transport code
        - Haiku message construction
        - Chromebook-specific key layout tables
*/

#ifndef HAIKU_CROS_EC_KEYBOARD_MATRIX_H
#define HAIKU_CROS_EC_KEYBOARD_MATRIX_H

#include <stddef.h>
#include <stdint.h>

#include "CrosEcDefs.h"

namespace CrosEc {

/* ------------------------------------------------------------------------- */
/* Layout and event descriptions                                             */
/* ------------------------------------------------------------------------- */

struct KeyboardMatrixLayout {
	uint8_t rows;
	uint8_t cols;
	bool ghost_filter_enabled;
	uint16_t keycodes[kMaxKeyboardScanCodes];
	size_t keycode_count;
};

struct KeyboardMatrixChange {
	uint8_t row;
	uint8_t col;
	uint16_t scan_code;
	bool pressed;
};

typedef void (*KeyboardMatrixChangeHandler)(void* cookie,
	const KeyboardMatrixChange& change);
typedef void (*KeyboardMatrixSyncHandler)(void* cookie);

struct KeyboardMatrixSink {
	void* cookie;
	KeyboardMatrixChangeHandler handle_change;
	KeyboardMatrixSyncHandler handle_sync;
};

/* ------------------------------------------------------------------------- */
/* Keyboard matrix decoder                                                   */
/* ------------------------------------------------------------------------- */

class KeyboardMatrixDecoder {
public:
	/*
	    Keep this constructor trivial so kernel-driver static storage stays
	    plain zero-initialized data.  Call Clear() before using automatic
	    instances.
	*/
	// cppcheck-suppress uninitMemberVar
	KeyboardMatrixDecoder() = default;

	void Clear();
	bool SetLayout(const KeyboardMatrixLayout& layout);
	void Reset();

	bool ProcessMatrixState(const uint8_t* matrix, size_t matrix_size,
		const KeyboardMatrixSink& sink);

	uint8_t Rows() const;
	uint8_t Columns() const;

private:
	bool HasGhosting(const uint8_t* matrix) const;
	void ComputeValidKeys();
	size_t MatrixIndex(uint8_t row, uint8_t col) const;

private:
	uint8_t fRows;
	uint8_t fColumns;
	uint8_t fRowShift;
	bool fGhostFilterEnabled;
	uint16_t fKeycodes[kMaxKeyboardScanCodes];
	uint8_t fValidKeys[kMaxKeyboardColumns];
	uint8_t fOldMatrix[kMaxKeyboardColumns];
};

} /* namespace CrosEc */

#endif /* HAIKU_CROS_EC_KEYBOARD_MATRIX_H */

/* end of CrosEcKeyboardMatrix.h */
