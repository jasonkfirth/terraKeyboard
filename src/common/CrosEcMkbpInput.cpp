/*
    Project: Haiku ChromeOS EC Port
    --------------------------------

    File: CrosEcMkbpInput.cpp

    Purpose:

        Implement the shared ChromeOS EC MKBP button and switch state helper.

    Responsibilities:

        - keep the known Linux button/switch bitmap mapping in one place
        - mask firmware-reported state down to supported controls
        - report whether a bitmapped EC input state changed

    This file intentionally does NOT contain:

        - Haiku kernel driver hooks
        - Linux input keycode translation
        - hardware transport access
*/

#include "CrosEcMkbpInput.h"

namespace CrosEc {

/* ------------------------------------------------------------------------- */
/* Local helpers                                                             */
/* ------------------------------------------------------------------------- */

static uint32_t
Bit(uint8_t index)
{
	uint32_t mask = 1U;
	mask <<= index;
	return mask;
}


static const MkbpControlDescriptor kKnownControls[] = {
	{ "power", kMkbpEventButton, kButtonPower, kMkbpControlButton, false },
	{ "volume-up", kMkbpEventButton, kButtonVolumeUp, kMkbpControlButton,
		false },
	{ "volume-down", kMkbpEventButton, kButtonVolumeDown, kMkbpControlButton,
		false },
	{ "recovery", kMkbpEventButton, kButtonRecovery, kMkbpControlButton,
		false },
	{ "brightness-up", kMkbpEventButton, kButtonBrightnessUp,
		kMkbpControlButton, false },
	{ "brightness-down", kMkbpEventButton, kButtonBrightnessDown,
		kMkbpControlButton, false },
	{ "screen-lock", kMkbpEventButton, kButtonScreenLock,
		kMkbpControlButton, false },

	/*
	    Linux reports SW_LID as "closed", while the EC bit means
	    "lid open". The raw Haiku bring-up interface keeps the EC value
	    unchanged and records this inversion so a future native consumer can
	    make the same policy choice deliberately.
	*/
	{ "lid-open", kMkbpEventSwitch, kSwitchLidOpen, kMkbpControlSwitch,
		true },
	{ "tablet-mode", kMkbpEventSwitch, kSwitchTabletMode,
		kMkbpControlSwitch, false },
	{ "base-attached", kMkbpEventSwitch, kSwitchBaseAttached,
		kMkbpControlSwitch, false },
	{ "front-proximity", kMkbpEventSwitch, kSwitchFrontProximity,
		kMkbpControlSwitch, false }
};

/* ------------------------------------------------------------------------- */
/* Button and switch descriptions                                            */
/* ------------------------------------------------------------------------- */

const MkbpControlDescriptor*
KnownMkbpControls(size_t& count)
{
	count = sizeof(kKnownControls) / sizeof(kKnownControls[0]);
	return kKnownControls;
}


uint32_t
KnownMkbpButtonMask()
{
	return Bit(kButtonPower)
		| Bit(kButtonVolumeUp)
		| Bit(kButtonVolumeDown)
		| Bit(kButtonRecovery)
		| Bit(kButtonBrightnessUp)
		| Bit(kButtonBrightnessDown)
		| Bit(kButtonScreenLock);
}


uint32_t
KnownMkbpSwitchMask()
{
	return Bit(kSwitchLidOpen)
		| Bit(kSwitchTabletMode)
		| Bit(kSwitchBaseAttached)
		| Bit(kSwitchFrontProximity);
}


bool
IsBitmappedMkbpInputEvent(uint8_t event_type)
{
	return event_type == kMkbpEventButton || event_type == kMkbpEventSwitch;
}


uint32_t
KnownMkbpMaskForEvent(uint8_t event_type)
{
	if (event_type == kMkbpEventButton)
		return KnownMkbpButtonMask();

	if (event_type == kMkbpEventSwitch)
		return KnownMkbpSwitchMask();

	return 0;
}

/* ------------------------------------------------------------------------- */
/* State tracking                                                            */
/* ------------------------------------------------------------------------- */

void
MkbpInputStateTracker::Reset()
{
	fSupportedButtons = 0;
	fSupportedSwitches = 0;
	fCurrentButtons = 0;
	fCurrentSwitches = 0;
}


void
MkbpInputStateTracker::SetSupportedMasks(uint32_t buttons, uint32_t switches)
{
	fSupportedButtons = buttons & KnownMkbpButtonMask();
	fSupportedSwitches = switches & KnownMkbpSwitchMask();
	fCurrentButtons &= fSupportedButtons;
	fCurrentSwitches &= fSupportedSwitches;
}


void
MkbpInputStateTracker::SetCurrentState(uint8_t event_type, uint32_t value)
{
	if (event_type == kMkbpEventButton)
		fCurrentButtons = MaskValue(event_type, value);
	else if (event_type == kMkbpEventSwitch)
		fCurrentSwitches = MaskValue(event_type, value);
}


bool
MkbpInputStateTracker::UpdateState(uint8_t event_type, uint32_t value,
	uint32_t& masked_value)
{
	masked_value = MaskValue(event_type, value);

	if (event_type == kMkbpEventButton) {
		if (fCurrentButtons == masked_value)
			return false;

		fCurrentButtons = masked_value;
		return true;
	}

	if (event_type == kMkbpEventSwitch) {
		if (fCurrentSwitches == masked_value)
			return false;

		fCurrentSwitches = masked_value;
		return true;
	}

	return false;
}


uint32_t
MkbpInputStateTracker::SupportedMask(uint8_t event_type) const
{
	if (event_type == kMkbpEventButton)
		return fSupportedButtons;

	if (event_type == kMkbpEventSwitch)
		return fSupportedSwitches;

	return 0;
}


uint32_t
MkbpInputStateTracker::CurrentState(uint8_t event_type) const
{
	if (event_type == kMkbpEventButton)
		return fCurrentButtons;

	if (event_type == kMkbpEventSwitch)
		return fCurrentSwitches;

	return 0;
}


uint32_t
MkbpInputStateTracker::SupportedButtons() const
{
	return fSupportedButtons;
}


uint32_t
MkbpInputStateTracker::SupportedSwitches() const
{
	return fSupportedSwitches;
}


uint32_t
MkbpInputStateTracker::CurrentButtons() const
{
	return fCurrentButtons;
}


uint32_t
MkbpInputStateTracker::CurrentSwitches() const
{
	return fCurrentSwitches;
}


uint32_t
MkbpInputStateTracker::MaskValue(uint8_t event_type, uint32_t value) const
{
	return value & SupportedMask(event_type);
}

} /* namespace CrosEc */

/* end of CrosEcMkbpInput.cpp */
