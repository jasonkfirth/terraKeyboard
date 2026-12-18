/*
    Project: Haiku ChromeOS EC Port
    --------------------------------

    File: CrosEcMkbpInputTests.cpp

    Purpose:

        Validate the shared ChromeOS EC MKBP button and switch contract.

    Responsibilities:

        - verify known EC button and switch masks match the Linux driver
        - test supported/current bitmap state tracking
        - test unsupported-bit suppression

    This file intentionally does NOT contain:

        - Haiku kernel driver tests
        - hardware transport tests
        - keyboard matrix transition tests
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

} /* anonymous namespace */

TEST_CASE(MkbpInput_KnownButtonMaskMatchesLinuxDefinitions)
{
	uint32_t expected = Bit(CrosEc::kButtonPower)
		| Bit(CrosEc::kButtonVolumeUp)
		| Bit(CrosEc::kButtonVolumeDown)
		| Bit(CrosEc::kButtonRecovery)
		| Bit(CrosEc::kButtonBrightnessUp)
		| Bit(CrosEc::kButtonBrightnessDown)
		| Bit(CrosEc::kButtonScreenLock);

	TEST_ASSERT_EQ(CrosEc::KnownMkbpButtonMask(), expected);
	TEST_ASSERT_EQ(CrosEc::KnownMkbpMaskForEvent(CrosEc::kMkbpEventButton),
		expected);
}


TEST_CASE(MkbpInput_KnownSwitchMaskMatchesCommandHeaderDefinitions)
{
	uint32_t expected = Bit(CrosEc::kSwitchLidOpen)
		| Bit(CrosEc::kSwitchTabletMode)
		| Bit(CrosEc::kSwitchBaseAttached)
		| Bit(CrosEc::kSwitchFrontProximity);

	TEST_ASSERT_EQ(CrosEc::KnownMkbpSwitchMask(), expected);
	TEST_ASSERT_EQ(CrosEc::KnownMkbpMaskForEvent(CrosEc::kMkbpEventSwitch),
		expected);
}


TEST_CASE(MkbpInput_DescriptorTableDocumentsLinuxInversion)
{
	size_t count = 0;
	const CrosEc::MkbpControlDescriptor* controls =
		CrosEc::KnownMkbpControls(count);

	TEST_ASSERT(controls != NULL);
	TEST_ASSERT_EQ(count, static_cast<size_t>(11));

	bool saw_lid = false;
	bool saw_tablet = false;
	for (size_t index = 0; index < count; index++) {
		if (controls[index].event_type != CrosEc::kMkbpEventSwitch)
			continue;

		if (controls[index].bit_index == CrosEc::kSwitchLidOpen) {
			saw_lid = true;
			TEST_ASSERT(controls[index].linux_switch_value_is_inverted);
		}

		if (controls[index].bit_index == CrosEc::kSwitchTabletMode) {
			saw_tablet = true;
			TEST_ASSERT(!controls[index].linux_switch_value_is_inverted);
		}
	}

	TEST_ASSERT(saw_lid);
	TEST_ASSERT(saw_tablet);
}


TEST_CASE(MkbpInput_DescriptorTableMatchesKnownMasks)
{
	size_t count = 0;
	const CrosEc::MkbpControlDescriptor* controls =
		CrosEc::KnownMkbpControls(count);
	uint32_t buttons = 0;
	uint32_t switches = 0;

	for (size_t index = 0; index < count; index++) {
		TEST_ASSERT(controls[index].bit_index < 32);

		if (controls[index].kind == CrosEc::kMkbpControlButton) {
			TEST_ASSERT_EQ(controls[index].event_type,
				CrosEc::kMkbpEventButton);
			buttons |= Bit(controls[index].bit_index);
			continue;
		}

		TEST_ASSERT_EQ(controls[index].kind, CrosEc::kMkbpControlSwitch);
		TEST_ASSERT_EQ(controls[index].event_type, CrosEc::kMkbpEventSwitch);
		switches |= Bit(controls[index].bit_index);
	}

	TEST_ASSERT_EQ(buttons, CrosEc::KnownMkbpButtonMask());
	TEST_ASSERT_EQ(switches, CrosEc::KnownMkbpSwitchMask());
}


TEST_CASE(MkbpInput_StateTrackerMasksUnsupportedBits)
{
	CrosEc::MkbpInputStateTracker tracker;
	tracker.Reset();
	uint32_t masked_value = 0;

	tracker.SetSupportedMasks(Bit(CrosEc::kButtonPower),
		Bit(CrosEc::kSwitchTabletMode));

	TEST_ASSERT(tracker.UpdateState(CrosEc::kMkbpEventButton,
		Bit(CrosEc::kButtonPower) | Bit(CrosEc::kButtonVolumeUp),
		masked_value));
	TEST_ASSERT_EQ(masked_value, Bit(CrosEc::kButtonPower));
	TEST_ASSERT_EQ(tracker.CurrentButtons(), Bit(CrosEc::kButtonPower));

	TEST_ASSERT(tracker.UpdateState(CrosEc::kMkbpEventSwitch,
		Bit(CrosEc::kSwitchTabletMode) | Bit(CrosEc::kSwitchBaseAttached),
		masked_value));
	TEST_ASSERT_EQ(masked_value, Bit(CrosEc::kSwitchTabletMode));
	TEST_ASSERT_EQ(tracker.CurrentSwitches(), Bit(CrosEc::kSwitchTabletMode));
}


TEST_CASE(MkbpInput_SetCurrentStateMasksAgainstSupportedControls)
{
	CrosEc::MkbpInputStateTracker tracker;
	tracker.Reset();

	tracker.SetSupportedMasks(Bit(CrosEc::kButtonScreenLock),
		Bit(CrosEc::kSwitchLidOpen));
	tracker.SetCurrentState(CrosEc::kMkbpEventButton,
		Bit(CrosEc::kButtonScreenLock) | Bit(CrosEc::kButtonPower));
	tracker.SetCurrentState(CrosEc::kMkbpEventSwitch,
		Bit(CrosEc::kSwitchLidOpen) | Bit(CrosEc::kSwitchTabletMode));

	TEST_ASSERT_EQ(tracker.CurrentButtons(), Bit(CrosEc::kButtonScreenLock));
	TEST_ASSERT_EQ(tracker.CurrentSwitches(), Bit(CrosEc::kSwitchLidOpen));
	TEST_ASSERT_EQ(tracker.CurrentState(CrosEc::kMkbpEventButton),
		Bit(CrosEc::kButtonScreenLock));
	TEST_ASSERT_EQ(tracker.CurrentState(CrosEc::kMkbpEventSwitch),
		Bit(CrosEc::kSwitchLidOpen));
}


TEST_CASE(MkbpInput_ResetClearsSupportedMasksAndCurrentState)
{
	CrosEc::MkbpInputStateTracker tracker;
	tracker.Reset();

	tracker.SetSupportedMasks(CrosEc::KnownMkbpButtonMask(),
		CrosEc::KnownMkbpSwitchMask());
	tracker.SetCurrentState(CrosEc::kMkbpEventButton,
		CrosEc::KnownMkbpButtonMask());
	tracker.SetCurrentState(CrosEc::kMkbpEventSwitch,
		CrosEc::KnownMkbpSwitchMask());

	tracker.Reset();

	TEST_ASSERT_EQ(tracker.SupportedButtons(), static_cast<uint32_t>(0));
	TEST_ASSERT_EQ(tracker.SupportedSwitches(), static_cast<uint32_t>(0));
	TEST_ASSERT_EQ(tracker.CurrentButtons(), static_cast<uint32_t>(0));
	TEST_ASSERT_EQ(tracker.CurrentSwitches(), static_cast<uint32_t>(0));
}


TEST_CASE(MkbpInput_StateTrackerReportsOnlyRealChanges)
{
	CrosEc::MkbpInputStateTracker tracker;
	tracker.Reset();
	uint32_t masked_value = 0;

	tracker.SetSupportedMasks(Bit(CrosEc::kButtonVolumeDown), 0);

	TEST_ASSERT(tracker.UpdateState(CrosEc::kMkbpEventButton,
		Bit(CrosEc::kButtonVolumeDown), masked_value));
	TEST_ASSERT(!tracker.UpdateState(CrosEc::kMkbpEventButton,
		Bit(CrosEc::kButtonVolumeDown), masked_value));
	TEST_ASSERT(tracker.UpdateState(CrosEc::kMkbpEventButton, 0,
		masked_value));
}


TEST_CASE(MkbpInput_UnsupportedEventTypeHasNoMask)
{
	CrosEc::MkbpInputStateTracker tracker;
	tracker.Reset();
	uint32_t masked_value = 123;

	tracker.SetSupportedMasks(CrosEc::KnownMkbpButtonMask(),
		CrosEc::KnownMkbpSwitchMask());

	TEST_ASSERT(!CrosEc::IsBitmappedMkbpInputEvent(
		CrosEc::kMkbpEventSensorFifo));
	TEST_ASSERT_EQ(tracker.SupportedMask(CrosEc::kMkbpEventSensorFifo),
		static_cast<uint32_t>(0));
	TEST_ASSERT(!tracker.UpdateState(CrosEc::kMkbpEventSensorFifo,
		0xffffffff, masked_value));
	TEST_ASSERT_EQ(masked_value, static_cast<uint32_t>(0));
}

/* end of CrosEcMkbpInputTests.cpp */
