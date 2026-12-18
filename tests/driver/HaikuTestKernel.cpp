/*
    Project: Haiku ChromeOS EC Port
    --------------------------------

    File: HaikuTestKernel.cpp

    Purpose:

        Run driver synchronization against real host threads with observable
        scheduling points and bounded failure diagnostics.

    Responsibilities:

        - register CV waiters before releasing the driver's mutex
        - preserve per-waiter notification results and reacquire the mutex
        - model suspended thread creation, resume, cancellation, and join
        - inject allocation, copy, spawn, resume, and interrupted-join failures

    This file intentionally does NOT contain:

        - keyboard stream or lifecycle logic
        - host signal delivery, scheduler priorities, or forced thread killing
*/

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <thread>

#include "HaikuTestKernel.h"

namespace {

struct Checkpoint {
	size_t hits = 0;
	size_t failure = 0;
	size_t permits = 0;
	bool paused = false;
};

struct Schedule {
	std::mutex lock;
	std::condition_variable changed;
	std::map<std::string, Checkpoint> points;
};

Schedule&
TestSchedule()
{
	static Schedule schedule;
	return schedule;
}

struct KernelThread {
	std::mutex lock;
	std::condition_variable changed;
	std::thread native;
	bool resumed = false;
	bool canceled = false;
	status_t result = B_ERROR;
};

/* Registry ownership lasts until wait_for_thread has joined the native thread. */
std::mutex sThreadLock;
std::map<thread_id, std::shared_ptr<KernelThread>> sThreads;
thread_id sNextThread = 1;
std::mutex sAtomicLock;
std::mutex sCookieLock;
std::map<void*, size_t> sCookies;

std::shared_ptr<KernelThread>
FindThread(thread_id id)
{
	std::lock_guard<std::mutex> locker(sThreadLock);
	auto found = sThreads.find(id);
	DRIVER_CHECK(found != sThreads.end());
	return found->second;
}

} /* anonymous namespace */

namespace HaikuTest {

[[noreturn]] void
Fail(const std::string& message)
{
	std::fprintf(stderr, "[FAIL] %s\n", message.c_str());
	std::fflush(nullptr);
	/* A broken interleaving can strand threads. Do not hang during unwinding. */
	std::_Exit(1);
}

void
Require(bool condition, const char* expression, const char* file, int line)
{
	if (!condition)
		Fail(std::string(file) + ":" + std::to_string(line) + ": " + expression);
}

void
ResetSchedule()
{
	DRIVER_CHECK(LiveThreads() == 0);
	{
		std::lock_guard<std::mutex> locker(sCookieLock);
		DRIVER_CHECK(sCookies.empty());
	}
	Schedule& schedule = TestSchedule();
	std::lock_guard<std::mutex> locker(schedule.lock);
	schedule.points.clear();
}

bool
Point(const std::string& name)
{
	Schedule& schedule = TestSchedule();
	std::unique_lock<std::mutex> locker(schedule.lock);
	Checkpoint& point = schedule.points[name];
	point.hits++;
	bool fail = point.failure == point.hits;
	schedule.changed.notify_all();
	schedule.changed.wait(locker, [&point] {
		return !point.paused || point.permits != 0;
	});
	if (point.paused)
		point.permits--;
	return fail;
}

size_t
Count(const std::string& name)
{
	Schedule& schedule = TestSchedule();
	std::lock_guard<std::mutex> locker(schedule.lock);
	return schedule.points[name].hits;
}

void
WaitFor(const std::string& name, size_t count)
{
	Schedule& schedule = TestSchedule();
	std::unique_lock<std::mutex> locker(schedule.lock);
	/* This is a deadlock guard, never evidence that another thread is blocked. */
	if (!schedule.changed.wait_for(locker, std::chrono::seconds(5), [&] {
		return schedule.points[name].hits >= count;
	})) {
		Fail("timed out waiting for " + name + " #" + std::to_string(count));
	}
}

void
Pause(const std::string& name)
{
	Schedule& schedule = TestSchedule();
	std::lock_guard<std::mutex> locker(schedule.lock);
	schedule.points[name].paused = true;
}

void
Permit(const std::string& name)
{
	Schedule& schedule = TestSchedule();
	std::lock_guard<std::mutex> locker(schedule.lock);
	schedule.points[name].permits++;
	schedule.changed.notify_all();
}

void
Release(const std::string& name)
{
	Schedule& schedule = TestSchedule();
	std::lock_guard<std::mutex> locker(schedule.lock);
	schedule.points[name].paused = false;
	schedule.changed.notify_all();
}

void
FailNext(const std::string& name, size_t skip)
{
	Schedule& schedule = TestSchedule();
	std::lock_guard<std::mutex> locker(schedule.lock);
	Checkpoint& point = schedule.points[name];
	point.failure = point.hits + skip + 1;
}

size_t
LiveThreads()
{
	std::lock_guard<std::mutex> locker(sThreadLock);
	return sThreads.size();
}

void*
AllocateCookie(size_t size)
{
	if (Point("cookie.allocate"))
		return nullptr;
	void* cookie = std::malloc(size);
	if (cookie != nullptr) {
		std::lock_guard<std::mutex> locker(sCookieLock);
		sCookies.emplace(cookie, size);
		Point("cookie.created");
	}
	return cookie;
}

void
FreeCookie(void* cookie)
{
	if (cookie == nullptr)
		return;
	{
		std::lock_guard<std::mutex> locker(sCookieLock);
		DRIVER_CHECK(sCookies.erase(cookie) == 1);
	}
	Point("cookie.deleted");
	std::free(cookie);
}

} /* namespace HaikuTest */

/* ------------------------------------------------------------------------- */
/* Mutexes and condition variables                                           */
/* ------------------------------------------------------------------------- */

void
mutex_lock(mutex* lock)
{
	DRIVER_CHECK(lock != nullptr);
	if (!lock->native.try_lock()) {
		HaikuTest::Point(std::string("contended:") + lock->name);
		lock->native.lock();
	}
}

void
mutex_unlock(mutex* lock)
{
	lock->native.unlock();
}

void*
ConditionVariable::operator new(size_t size, const std::nothrow_t&) noexcept
{
	if (HaikuTest::Point("cv.allocate"))
		return nullptr;
	void* pointer = std::malloc(size);
	if (pointer != nullptr)
		HaikuTest::Point("cv.created");
	return pointer;
}

void
ConditionVariable::operator delete(void* pointer) noexcept
{
	if (pointer != nullptr) {
		HaikuTest::Point("cv.deleted");
		std::free(pointer);
	}
}

void
ConditionVariable::operator delete(void* pointer, const std::nothrow_t&) noexcept
{
	ConditionVariable::operator delete(pointer);
}

ConditionVariable::~ConditionVariable()
{
	std::lock_guard<std::mutex> locker(fLock);
	DRIVER_CHECK(fWaiters.empty());
}

void
ConditionVariable::Init(const void* object, const char* name)
{
	DRIVER_CHECK(object != nullptr && name != nullptr);
	fName = name;
}

status_t
ConditionVariable::Wait(mutex* lock, uint32 flags, bigtime_t timeout)
{
	/*
	    Haiku's Wait(mutex*) registers first, unlocks, waits, then relocks.
	    Each notification belongs to existing entries only. A shared generation
	    or persistent status would incorrectly leak cancellation to later waits.
	*/
	Waiter waiter;
	std::unique_lock<std::mutex> locker(fLock);
	fWaiters.push_back(&waiter);
	mutex_unlock(lock);
	HaikuTest::Point("wait:" + fName);
	if ((flags & B_ABSOLUTE_TIMEOUT) != 0) {
		bigtime_t remaining = timeout - system_time();
		if (!waiter.changed.wait_for(locker, std::chrono::microseconds(remaining),
			[&] { return waiter.notified; })) {
			waiter.result = B_TIMED_OUT;
		}
	} else {
		waiter.changed.wait(locker, [&] { return waiter.notified; });
	}
	fWaiters.remove(&waiter);
	locker.unlock();
	mutex_lock(lock);
	HaikuTest::Point("returned:" + fName);
	return waiter.result;
}

int32
ConditionVariable::NotifyAll(status_t result)
{
	std::lock_guard<std::mutex> locker(fLock);
	int32 count = 0;
	for (Waiter* waiter : fWaiters) {
		if (!waiter->notified) {
			waiter->result = result;
			waiter->notified = true;
			waiter->changed.notify_one();
			count++;
		}
	}
	return count;
}

/* ------------------------------------------------------------------------- */
/* Atomics, time, thread lifetime, and user copies                             */
/* ------------------------------------------------------------------------- */

int32
atomic_get(int32* value)
{
	std::lock_guard<std::mutex> locker(sAtomicLock);
	return *value;
}

void
atomic_set(int32* value, int32 next)
{
	std::lock_guard<std::mutex> locker(sAtomicLock);
	*value = next;
}

bigtime_t
system_time()
{
	return std::chrono::duration_cast<std::chrono::microseconds>(
		std::chrono::steady_clock::now().time_since_epoch()).count();
}

status_t
snooze(bigtime_t duration)
{
	DRIVER_CHECK(duration >= 0);
	/* Tests permit one poll at a time; duration is not used to order threads. */
	HaikuTest::Point("poll.sleep");
	return B_OK;
}

thread_id
spawn_kernel_thread(int32 (*entry)(void*), const char* name, int32 priority,
	void* cookie)
{
	(void)priority;
	DRIVER_CHECK(entry != nullptr && name != nullptr);
	if (HaikuTest::Point("thread.spawn"))
		return B_NO_MEMORY;
	auto thread = std::make_shared<KernelThread>();
	thread_id id;
	{
		std::lock_guard<std::mutex> locker(sThreadLock);
		id = sNextThread++;
		sThreads.emplace(id, thread);
	}
	thread->native = std::thread([thread, entry, cookie] {
		{
			std::unique_lock<std::mutex> locker(thread->lock);
			thread->changed.wait(locker, [&] {
				return thread->resumed || thread->canceled;
			});
			if (thread->canceled) {
				thread->result = B_CANCELED;
				return;
			}
		}
		HaikuTest::Point("thread.entered");
		thread->result = entry(cookie);
		HaikuTest::Point("thread.exited");
	});
	return id;
}

status_t
resume_thread(thread_id id)
{
	auto thread = FindThread(id);
	if (HaikuTest::Point("thread.resume"))
		return B_ERROR;
	std::lock_guard<std::mutex> locker(thread->lock);
	DRIVER_CHECK(!thread->resumed && !thread->canceled);
	thread->resumed = true;
	thread->changed.notify_one();
	return B_OK;
}

status_t
kill_thread(thread_id id)
{
	auto thread = FindThread(id);
	std::lock_guard<std::mutex> locker(thread->lock);
	/* Resume failure leaves a suspended thread. Killing a running one is unsupported. */
	DRIVER_CHECK(!thread->resumed);
	thread->canceled = true;
	HaikuTest::Point("thread.killed");
	thread->changed.notify_one();
	return B_OK;
}

status_t
wait_for_thread(thread_id id, status_t* result)
{
	if (HaikuTest::Point("thread.join"))
		return B_INTERRUPTED;
	auto thread = FindThread(id);
	thread->native.join();
	*result = thread->result;
	{
		std::lock_guard<std::mutex> locker(sThreadLock);
		sThreads.erase(id);
	}
	HaikuTest::Point("thread.joined");
	return B_OK;
}

status_t
user_memcpy(void* destination, const void* source, size_t size)
{
	if (HaikuTest::Point("user.copy") || destination == nullptr || source == nullptr)
		return B_BAD_ADDRESS;
	std::memcpy(destination, source, size);
	return B_OK;
}

void
haiku_test_dprintf(const char* format, ...)
{
	/* Routine kernel messages are suppressed; test failures use one reporter. */
	(void)format;
}

/* end of HaikuTestKernel.cpp */
