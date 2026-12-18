/*
    Project: Haiku ChromeOS EC Port
    --------------------------------

    File: util/AutoLock.h

    Purpose:

        Match the scoped locking interface used by the LPC transport.

    Responsibilities:

        - acquire and release the simulated mutex at scope boundaries
        - prevent accidental copies of a lock owner

    This file intentionally does NOT contain:

        - real kernel services
        - Haiku binary compatibility
*/

#ifndef HAIKU_CROS_EC_TEST_AUTO_LOCK_H
#define HAIKU_CROS_EC_TEST_AUTO_LOCK_H

#ifndef HAIKU_CROS_EC_TRANSPORT_TEST
#	error Transport test stubs must not be used in a driver build.
#endif

#include <lock.h>

class MutexLocker {
public:
	explicit MutexLocker(mutex& lock)
		:
		fLock(lock)
	{
		MockLock(fLock);
	}

	~MutexLocker()
	{
		MockUnlock(fLock);
	}

	MutexLocker(const MutexLocker&) = delete;
	MutexLocker& operator=(const MutexLocker&) = delete;

private:
	mutex& fLock;
};

#endif /* HAIKU_CROS_EC_TEST_AUTO_LOCK_H */

/* end of util/AutoLock.h */
