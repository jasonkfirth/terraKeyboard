/*
    Project: Haiku ChromeOS EC Port
    --------------------------------

    File: CrosEcDriverSkeleton.cpp

    Purpose:

        Retain the original EC driver scaffold for source reference only.
        The supported implementation lives in haiku_overlay; this scaffold
        deliberately refuses to bind to hardware.

    Responsibilities:

        - publish the future `/dev/input/cros_ec/keyboard/0` device
        - define the driver hook surface expected by the input add-on
        - keep the initial ioctl contract and driver lifetime code in one file

    This file intentionally does NOT contain:

        - real EC transport enumeration
        - interrupt wiring
        - final command execution logic
*/

#include <Drivers.h>
#include <KernelExport.h>

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "../shared/CrosEcDeviceInterface.h"

using namespace HaikuCrosEc;

/* ------------------------------------------------------------------------- */
/* Driver-global state                                                       */
/* ------------------------------------------------------------------------- */

namespace {

struct DriverState {
	bool initialized;
	MatrixInfo matrix_info;
};

struct OpenCookie {
	DriverState* state;
};

DriverState sDriverState = {
	false,
	{ 8, 13, { 0, 0 } }
};

const char* sPublishedDevices[] = {
	"input/cros_ec/keyboard/0",
	NULL
};

status_t
cros_ec_open(const char* name, uint32 flags, void** cookie)
{
	(void)name;
	(void)flags;

	if (cookie == NULL)
		return B_BAD_VALUE;

	OpenCookie* open_cookie = static_cast<OpenCookie*>(
		malloc(sizeof(OpenCookie)));
	if (open_cookie == NULL)
		return B_NO_MEMORY;

	open_cookie->state = &sDriverState;
	*cookie = open_cookie;
	return B_OK;
}


status_t
cros_ec_close(void* cookie)
{
	(void)cookie;
	return B_OK;
}


status_t
cros_ec_free(void* cookie)
{
	free(cookie);
	return B_OK;
}


status_t
cros_ec_control(void* cookie, uint32 op, void* buffer, size_t length)
{
	const OpenCookie* open_cookie = static_cast<const OpenCookie*>(cookie);
	if (open_cookie == NULL || open_cookie->state == NULL)
		return B_BAD_VALUE;

	switch (op) {
		case kIoctlGetMatrixInfo:
		{
			if (buffer == NULL || length < sizeof(MatrixInfo))
				return B_BAD_VALUE;

			return user_memcpy(buffer, &open_cookie->state->matrix_info,
				sizeof(MatrixInfo));
		}

		case kIoctlRunCommand:
		{
			/*
			    TODO:
			    Wire this to the real EC transport once one bus path is
			    selected and the shared protocol helpers are integrated.
			*/
			return B_NOT_SUPPORTED;
		}

		case kIoctlWaitForEvent:
		{
			/*
			    TODO:
			    Back this with an interrupt-driven event queue. A timed poll
			    fallback is acceptable for early bring-up.
			*/
			return B_TIMED_OUT;
		}

		default:
			return B_DEV_INVALID_IOCTL;
	}
}


status_t
cros_ec_read(void* cookie, off_t position, void* buffer, size_t* bytes)
{
	(void)cookie;
	(void)position;
	(void)buffer;

	if (bytes != NULL)
		*bytes = 0;

	return B_NOT_ALLOWED;
}


status_t
cros_ec_write(void* cookie, off_t position, const void* buffer, size_t* bytes)
{
	(void)cookie;
	(void)position;
	(void)buffer;

	if (bytes != NULL)
		*bytes = 0;

	return B_NOT_ALLOWED;
}

device_hooks sDeviceHooks = {
	cros_ec_open,
	cros_ec_close,
	cros_ec_free,
	cros_ec_control,
	cros_ec_read,
	cros_ec_write,
	NULL,
	NULL,
	NULL,
	NULL
};

} /* anonymous namespace */

/* ------------------------------------------------------------------------- */
/* Haiku legacy driver exports                                               */
/* ------------------------------------------------------------------------- */

int32 api_version = B_CUR_DRIVER_API_VERSION;


status_t
init_hardware(void)
{
	/* The historical device path must not claim a keyboard without a driver. */
	return B_NOT_SUPPORTED;
}


status_t
init_driver(void)
{
	sDriverState.initialized = true;
	return B_OK;
}


void
uninit_driver(void)
{
	sDriverState.initialized = false;
}


const char**
publish_devices(void)
{
	if (!sDriverState.initialized)
		return NULL;

	return sPublishedDevices;
}


device_hooks*
find_device(const char* name)
{
	if (name == NULL)
		return NULL;

	if (strcmp(name, sPublishedDevices[0]) != 0)
		return NULL;

	return &sDeviceHooks;
}

/* end of CrosEcDriverSkeleton.cpp */
