/*
    Project: Haiku ChromeOS EC Port
    --------------------------------

    File: lock.h

    Purpose:

        Declare the mutex stand-in used to check transport lock ownership.

    Responsibilities:

        - preserve the transport's static mutex initializer
        - expose lock-depth checks for the simulated I/O routines

    This file intentionally does NOT contain:

        - real kernel services
        - Haiku binary compatibility
*/

#ifndef HAIKU_CROS_EC_TEST_LOCK_H
#define HAIKU_CROS_EC_TEST_LOCK_H

#ifndef HAIKU_CROS_EC_TRANSPORT_TEST
#	error Transport test stubs must not be used in a driver build.
#endif

struct mutex {
	const char* name;
};

#define MUTEX_INITIALIZER(name) { name }

void MockLock(mutex& lock);
void MockUnlock(mutex& lock);

#endif /* HAIKU_CROS_EC_TEST_LOCK_H */

/* end of lock.h */
