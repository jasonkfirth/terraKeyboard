/*
    Project: Haiku ChromeOS EC Port
    --------------------------------

    File: CrosEcMkbpInput.h

    Purpose:

        Describe and track ChromeOS EC MKBP input controls that are not part
        of the keyboard matrix.

    Responsibilities:

        - document the EC button and switch bitmap contract used by Linux
        - keep supported/current bitmap state in one small testable helper
        - provide shared masks for Haiku driver bring-up and host tests

    This file intentionally does NOT contain:

        - Haiku input event injection
        - EC transport code
        - policy for lid or tablet mode consumers
*/

#ifndef HAIKU_CROS_EC_MKBP_INPUT_H
#define HAIKU_CROS_EC_MKBP_INPUT_H

#include <stddef.h>
#include <stdint.h>

#include "CrosEcDefs.h"

namespace CrosEc {

/* ------------------------------------------------------------------------- */
/* Button and switch descriptions                                            */
/* ------------------------------------------------------------------------- */

enum MkbpControlKind {
	kMkbpControlButton = 0,
	kMkbpControlSwitch = 1
};

struct MkbpControlDescriptor {
	const char* name;
	uint8_t event_type;
	uint8_t bit_index;
	MkbpControlKind kind;
	bool linux_switch_value_is_inverted;
};

const MkbpControlDescriptor*
KnownMkbpControls(size_t& count);

uint32_t
KnownMkbpButtonMask();

uint32_t
KnownMkbpSwitchMask();

bool
IsBitmappedMkbpInputEvent(uint8_t event_type);

uint32_t
KnownMkbpMaskForEvent(uint8_t event_type);

/* ------------------------------------------------------------------------- */
/* State tracking                                                            */
/* ------------------------------------------------------------------------- */

class MkbpInputStateTracker {
public:
	/*
	    Keep this constructor trivial so kernel-driver static storage stays
	    plain zero-initialized data.  Call Reset() before using automatic
	    instances.
	*/
	// cppcheck-suppress uninitMemberVar
	MkbpInputStateTracker() = default;

	void Reset();
	void SetSupportedMasks(uint32_t buttons, uint32_t switches);
	void SetCurrentState(uint8_t event_type, uint32_t value);

	bool UpdateState(uint8_t event_type, uint32_t value,
		uint32_t& masked_value);

	uint32_t SupportedMask(uint8_t event_type) const;
	uint32_t CurrentState(uint8_t event_type) const;
	uint32_t SupportedButtons() const;
	uint32_t SupportedSwitches() const;
	uint32_t CurrentButtons() const;
	uint32_t CurrentSwitches() const;

private:
	uint32_t MaskValue(uint8_t event_type, uint32_t value) const;

private:
	uint32_t fSupportedButtons;
	uint32_t fSupportedSwitches;
	uint32_t fCurrentButtons;
	uint32_t fCurrentSwitches;
};

} /* namespace CrosEc */

#endif /* HAIKU_CROS_EC_MKBP_INPUT_H */

/* end of CrosEcMkbpInput.h */
