/*
    Project: Haiku ChromeOS EC Port
    --------------------------------

    File: Drivers.h

    Purpose:

        Provide the types and status names used by the transport simulator.

    Responsibilities:

        - declare fixed-width host equivalents of transport API types
        - keep simulated status codes distinct

    This file intentionally does NOT contain:

        - real kernel services
        - Haiku binary compatibility
*/

#ifndef HAIKU_CROS_EC_TEST_DRIVERS_H
#define HAIKU_CROS_EC_TEST_DRIVERS_H

#ifndef HAIKU_CROS_EC_TRANSPORT_TEST
#	error Transport test stubs must not be used in a driver build.
#endif

#include <stddef.h>
#include <stdint.h>

typedef int32_t status_t;
typedef int64_t bigtime_t;

/* Values are simulator-local; tests compare names, not Haiku ABI numbers. */
enum {
	B_OK = 0,
	B_ERROR = -1,
	B_BAD_VALUE = -2,
	B_PERMISSION_DENIED = -3,
	B_BAD_DATA = -4,
	B_BUSY = -5,
	B_WOULD_BLOCK = -6,
	B_TIMED_OUT = -7,
	B_BUFFER_OVERFLOW = -8,
	B_IO_ERROR = -9,
	B_NOT_SUPPORTED = -10,
	B_ENTRY_NOT_FOUND = -11
};

#endif /* HAIKU_CROS_EC_TEST_DRIVERS_H */

/* end of Drivers.h */
