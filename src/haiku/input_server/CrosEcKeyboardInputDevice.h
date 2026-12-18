/*
    Project: Haiku ChromeOS EC Port
    --------------------------------

    File: CrosEcKeyboardInputDevice.h

    Purpose:

        Declare the retired experimental input_server add-on entry point.

    Responsibilities:

        - let older builds produce an add-on that safely refuses registration
        - direct real keyboard input through Haiku's standard keyboard add-on

    This file intentionally does NOT contain:

        - kernel driver logic
        - EC packet transport code
        - Chromebook-specific transport enumeration
*/

#ifndef HAIKU_CROS_EC_KEYBOARD_INPUT_DEVICE_H
#define HAIKU_CROS_EC_KEYBOARD_INPUT_DEVICE_H

#include <InputServerDevice.h>
#include <OS.h>

class CrosEcKeyboardInputDevice : public BInputServerDevice {
public:
	CrosEcKeyboardInputDevice();
	virtual ~CrosEcKeyboardInputDevice() override;

	virtual status_t InitCheck() override;
	virtual status_t Start(const char* name, void* cookie) override;
	virtual status_t Stop(const char* name, void* cookie) override;
	virtual status_t Control(const char* name, void* cookie,
		uint32 command, BMessage* message) override;

};

extern "C" BInputServerDevice* instantiate_input_device();

#endif /* HAIKU_CROS_EC_KEYBOARD_INPUT_DEVICE_H */

/* end of CrosEcKeyboardInputDevice.h */
