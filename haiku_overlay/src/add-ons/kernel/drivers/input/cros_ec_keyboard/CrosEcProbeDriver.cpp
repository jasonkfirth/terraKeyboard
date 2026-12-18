/*
    Project: Haiku ChromeOS EC Port
    --------------------------------

    File: CrosEcProbeDriver.cpp

    Purpose:

        Build the ChromeOS EC driver hooks under a manual probe-only device
        path that Haiku's input_server will not open automatically.

    Responsibilities:

        - select the `misc/cros_ec/0` published device path
        - avoid EC host commands when the device is opened
        - allow explicit host-command ioctls for manual diagnostics
        - allow safe memory-map diagnostics without input_server involvement

    This file intentionally does NOT contain:

        - separate transport logic
        - a second copy of the keyboard driver implementation
        - an input_server-visible keyboard device path
*/

#define HAIKU_CROS_EC_PUBLISHED_DEVICE "misc/cros_ec/0"
#define HAIKU_CROS_EC_START_HARDWARE_ON_OPEN 0
#define HAIKU_CROS_EC_ALLOW_HOST_COMMAND_IOCTL 1

#include "CrosEcKeyboardDriver.cpp"

/* end of CrosEcProbeDriver.cpp */
