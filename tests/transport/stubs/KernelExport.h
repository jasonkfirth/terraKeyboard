/*
    Project: Haiku ChromeOS EC Port
    --------------------------------

    File: KernelExport.h

    Purpose:

        Replace kernel timing and logging with deterministic test functions.

    Responsibilities:

        - declare the simulated clock and no-op sleep
        - route kernel logging to a message counter with format checking

    This file intentionally does NOT contain:

        - real kernel services
        - Haiku binary compatibility
*/

#ifndef HAIKU_CROS_EC_TEST_KERNEL_EXPORT_H
#define HAIKU_CROS_EC_TEST_KERNEL_EXPORT_H

#ifndef HAIKU_CROS_EC_TRANSPORT_TEST
#	error Transport test stubs must not be used in a driver build.
#endif

#include "Drivers.h"

bigtime_t system_time();
status_t snooze(bigtime_t time);
void FakeDprintf(const char* format, ...) __attribute__((format(printf, 1, 2)));

/* Avoid colliding with the host C library's unrelated dprintf function. */
#define dprintf FakeDprintf

#endif /* HAIKU_CROS_EC_TEST_KERNEL_EXPORT_H */

/* end of KernelExport.h */
