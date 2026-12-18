/*
    Project: Haiku ChromeOS EC Port
    --------------------------------

    File: CrosEcKeyboardInputDevice.cpp

    Purpose:

        Retire the experimental custom input_server add-on safely.

    Responsibilities:

        - retain its exported entry point for old build scripts
        - refuse registration of a keyboard without a physical keymap

    This file intentionally does NOT contain:

        - a watcher thread or device descriptor
        - keyboard event injection or touchpad handling

    Haiku's standard keyboard add-on already consumes KB_READ from the PS/2
    bus manager on Terra. The EC overlay uses that same contract. A second
    add-on must not compete for events or submit incomplete BMessages.
*/

#include "CrosEcKeyboardInputDevice.h"

#include <new>

extern "C" BInputServerDevice*
instantiate_input_device()
{
	return new(std::nothrow) CrosEcKeyboardInputDevice();
}

CrosEcKeyboardInputDevice::CrosEcKeyboardInputDevice() = default;
CrosEcKeyboardInputDevice::~CrosEcKeyboardInputDevice() = default;

status_t
CrosEcKeyboardInputDevice::InitCheck()
{
	return B_NOT_SUPPORTED;
}

status_t
CrosEcKeyboardInputDevice::Start(const char* name, void* cookie)
{
	(void)name;
	(void)cookie;
	return B_NOT_SUPPORTED;
}

status_t
CrosEcKeyboardInputDevice::Stop(const char* name, void* cookie)
{
	(void)name;
	(void)cookie;
	return B_OK;
}

status_t
CrosEcKeyboardInputDevice::Control(const char* name, void* cookie,
	uint32 command, BMessage* message)
{
	(void)name;
	(void)cookie;
	(void)command;
	(void)message;
	return B_NOT_SUPPORTED;
}

/* end of CrosEcKeyboardInputDevice.cpp */
