/*
    Project: Haiku ChromeOS EC Port
    --------------------------------

    File: HaikuTestKernel.h

    Purpose:

        Declare the host kernel boundary used to execute the real driver.

    Responsibilities:

        - provide the Haiku types and APIs used by the driver
        - expose deterministic scheduling and failure injection to tests
        - keep host synchronization out of production builds

    This file intentionally does NOT contain:

        - a replacement keyboard driver
        - port I/O or a complete Haiku kernel emulation
*/

#ifndef HAIKU_CROS_EC_TEST_KERNEL_H
#define HAIKU_CROS_EC_TEST_KERNEL_H

#ifndef CROS_EC_DRIVER_TEST
#error HaikuTestKernel.h is only for CROS_EC_DRIVER_TEST builds
#endif

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <list>
#include <mutex>
#include <new>
#include <string>
#include <sys/types.h>

using int32 = int32_t;
using uint32 = uint32_t;
using uint16 = uint16_t;
using uint8 = uint8_t;
using bigtime_t = int64_t;
using status_t = int32;
using thread_id = int32;

/* Status values are distinct host sentinels, not a Haiku binary ABI promise. */
constexpr status_t B_OK = 0;
constexpr status_t B_ERROR = -1;
constexpr status_t B_NO_MEMORY = -2;
constexpr status_t B_BAD_VALUE = -3;
constexpr status_t B_BAD_DATA = -4;
constexpr status_t B_BAD_ADDRESS = -5;
constexpr status_t B_CANCELED = -6;
constexpr status_t B_INTERRUPTED = -7;
constexpr status_t B_TIMED_OUT = -8;
constexpr status_t B_WOULD_BLOCK = -9;
constexpr status_t B_NOT_ALLOWED = -10;
constexpr status_t B_BUSY = -11;
constexpr status_t B_ENTRY_NOT_FOUND = -12;
constexpr status_t B_BUFFER_OVERFLOW = -13;
constexpr status_t B_DEV_INVALID_IOCTL = -14;
constexpr status_t B_NOT_SUPPORTED = -15;
constexpr uint32 B_CAN_INTERRUPT = 1;
constexpr uint32 B_ABSOLUTE_TIMEOUT = 2;
constexpr int32 B_NORMAL_PRIORITY = 10;
constexpr int32 B_CUR_DRIVER_API_VERSION = 2;

/* Keep the keyboard opcode order and packet fields from keyboard_mouse_driver.h. */
enum {
	KB_READ = 9999,
	KB_GET_KEYBOARD_ID,
	KB_SET_LEDS,
	KB_SET_KEY_REPEATING,
	KB_SET_KEY_NONREPEATING,
	KB_SET_KEY_REPEAT_RATE,
	KB_GET_KEY_REPEAT_RATE,
	KB_SET_KEY_REPEAT_DELAY,
	KB_GET_KEY_REPEAT_DELAY,
	KB_SET_CONTROL_ALT_DEL_TIMEOUT,
	KB_RESERVED_1,
	KB_CANCEL_CONTROL_ALT_DEL,
	KB_DELAY_CONTROL_ALT_DEL,
	KB_SET_DEBUG_READER
};

struct raw_key_info {
	bigtime_t timestamp;
	uint32 keycode;
	bool is_keydown;
};

struct selectsync;
struct iovec;

struct device_hooks {
	status_t (*open)(const char*, uint32, void**);
	status_t (*close)(void*);
	status_t (*free)(void*);
	status_t (*control)(void*, uint32, void*, size_t);
	status_t (*read)(void*, off_t, void*, size_t*);
	status_t (*write)(void*, off_t, const void*, size_t*);
	status_t (*select)(void*, uint8, uint32, selectsync*);
	status_t (*deselect)(void*, uint8, selectsync*);
	status_t (*readv)(void*, off_t, const iovec*, size_t, size_t*);
	status_t (*writev)(void*, off_t, const iovec*, size_t, size_t*);
};

/* ------------------------------------------------------------------------- */
/* Observable scheduling boundary                                            */
/* ------------------------------------------------------------------------- */

namespace HaikuTest {

[[noreturn]] void Fail(const std::string& message);
void Require(bool condition, const char* expression, const char* file, int line);
void ResetSchedule();
bool Point(const std::string& name);
size_t Count(const std::string& name);
void WaitFor(const std::string& name, size_t count);
void Pause(const std::string& name);
void Permit(const std::string& name);
void Release(const std::string& name);
void FailNext(const std::string& name, size_t skip = 0);
size_t LiveThreads();
void* AllocateCookie(size_t size);
void FreeCookie(void* cookie);

} /* namespace HaikuTest */

#define DRIVER_CHECK(expression) \
	::HaikuTest::Require((expression), #expression, __FILE__, __LINE__)

/* ------------------------------------------------------------------------- */
/* Kernel synchronization and thread APIs                                     */
/* ------------------------------------------------------------------------- */

struct mutex {
	const char* name;
	std::mutex native;
};

#define MUTEX_INITIALIZER(name) { name, {} }

void mutex_lock(mutex* lock);
void mutex_unlock(mutex* lock);

class MutexLocker {
public:
	explicit MutexLocker(mutex& lock) : fLock(&lock) { mutex_lock(fLock); }
	~MutexLocker() { mutex_unlock(fLock); }
	MutexLocker(const MutexLocker&) = delete;
	MutexLocker& operator=(const MutexLocker&) = delete;

private:
	mutex* fLock;
};

class ConditionVariable {
public:
	static void* operator new(size_t size, const std::nothrow_t&) noexcept;
	static void operator delete(void* pointer) noexcept;
	static void operator delete(void* pointer, const std::nothrow_t&) noexcept;
	~ConditionVariable();
	void Init(const void* object, const char* name);
	status_t Wait(mutex* lock, uint32 flags = 0, bigtime_t timeout = 0);
	int32 NotifyAll(status_t result = B_OK);

private:
	struct Waiter {
		std::condition_variable changed;
		bool notified = false;
		status_t result = B_OK;
	};
	std::mutex fLock;
	std::list<Waiter*> fWaiters;
	std::string fName;
};

int32 atomic_get(int32* value);
void atomic_set(int32* value, int32 next);
bigtime_t system_time();
status_t snooze(bigtime_t duration);
thread_id spawn_kernel_thread(int32 (*entry)(void*), const char* name,
	int32 priority, void* cookie);
status_t resume_thread(thread_id id);
status_t kill_thread(thread_id id);
status_t wait_for_thread(thread_id id, status_t* result);
status_t user_memcpy(void* destination, const void* source, size_t size);
void haiku_test_dprintf(const char* format, ...);

/* Avoid the unrelated POSIX dprintf descriptor API on Unix test hosts. */
#define dprintf haiku_test_dprintf

#endif /* HAIKU_CROS_EC_TEST_KERNEL_H */

/* end of HaikuTestKernel.h */
