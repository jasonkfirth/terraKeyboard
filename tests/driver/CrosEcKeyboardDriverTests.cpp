/*
    Project: Haiku ChromeOS EC Port
    --------------------------------

    File: CrosEcKeyboardDriverTests.cpp

    Purpose:

        Exercise the actual driver hooks and poll loop on a host kernel shim.

    Responsibilities:

        - include the production translation unit without copying its logic
        - force lifecycle and blocked-reader interleavings through checkpoints
        - verify independent streams, retryable copies, and cleanup failures
        - verify the production keymap gate in a separate default build

    This file intentionally does NOT contain:

        - real LPC access or a substitute keyboard state machine
        - claims about Haiku ABI compatibility or hardware behavior
*/

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <stdlib.h>
#include <thread>
#include <vector>

#include "HaikuTestKernel.h"
#include "MockCrosEcLpcTransport.h"

/*
    Only the allocation boundary is intercepted in this translation unit.
    Including stdlib first keeps these macros out of host library declarations.
    The source's CROS_EC_DRIVER_TEST include branch supplies kernel APIs; all
    lifecycle, queues, ioctl handling, and decoder code below is the real file.
*/
#define malloc HaikuTest::AllocateCookie
#define free HaikuTest::FreeCookie
#include "../../haiku_overlay/src/add-ons/kernel/drivers/input/cros_ec_keyboard/CrosEcKeyboardDriver.cpp"
#undef free
#undef malloc
#undef dprintf

namespace {

using namespace HaikuTest;

static const char* kKeyboardWait = "wait:cros_ec keyboard stream";
static const char* kRawWait = "wait:cros_ec raw events";
static const char* kLifecycleContended = "contended:cros_ec lifecycle lock";

/* ------------------------------------------------------------------------- */
/* Test lifetime helpers                                                     */
/* ------------------------------------------------------------------------- */

class AsyncCall {
public:
	AsyncCall(const std::string& name, std::function<status_t()> call)
		:
		fName(name),
		fExpected(Count(name) + 1),
		fThread([this, call] {
			fResult = call();
			fDone.store(true);
			Point(fName);
		})
	{
	}

	~AsyncCall() { DRIVER_CHECK(!fThread.joinable()); }
	bool Done() const { return fDone.load(); }
	status_t Result()
	{
		WaitFor(fName, fExpected);
		fThread.join();
		return fResult;
	}

private:
	std::string fName;
	size_t fExpected;
	status_t fResult = B_ERROR;
	std::atomic<bool> fDone{false};
	std::thread fThread;
};

void
CheckNoResources()
{
	DRIVER_CHECK(LiveThreads() == 0);
	DRIVER_CHECK(Count("cv.created") == Count("cv.deleted"));
	DRIVER_CHECK(Count("cookie.created") == Count("cookie.deleted"));
	DRIVER_CHECK(sDriverState.keyboard_changed == nullptr);
	DRIVER_CHECK(sDriverState.event_changed == nullptr);
	DRIVER_CHECK(sDriverState.poll_thread == -1);
	DRIVER_CHECK(sDriverState.open_count == 0);
	DRIVER_CHECK(atomic_get(&sDriverState.running) == 0);
}

void
Prepare()
{
	ResetSchedule();
	ResetTransport();
	Pause("poll.sleep");
}

class DriverFixture {
public:
	DriverFixture()
	{
		Prepare();
		DRIVER_CHECK(init_driver() == B_OK);
		DRIVER_CHECK(publish_devices() != nullptr);
		fHooks = find_device(publish_devices()[0]);
		DRIVER_CHECK(fHooks != nullptr);
	}

	~DriverFixture()
	{
		for (void* cookie : fCookies)
			DRIVER_CHECK(fHooks->close(cookie) == B_OK);
		Release("poll.sleep");
		for (void* cookie : fCookies)
			DRIVER_CHECK(fHooks->free(cookie) == B_OK);
		uninit_driver();
		CheckNoResources();
	}

	status_t TryOpen(void** cookie)
	{
		return fHooks->open(publish_devices()[0], 0, cookie);
	}

	void* Open()
	{
		void* cookie = nullptr;
		DRIVER_CHECK(TryOpen(&cookie) == B_OK);
		Adopt(cookie);
		WaitFor("poll.sleep", 1);
		return cookie;
	}

	void Adopt(void* cookie)
	{
		DRIVER_CHECK(cookie != nullptr);
		fCookies.push_back(cookie);
	}

	void Forget(void* cookie)
	{
		auto found = std::find(fCookies.begin(), fCookies.end(), cookie);
		DRIVER_CHECK(found != fCookies.end());
		fCookies.erase(found);
	}

	device_hooks* Hooks() const { return fHooks; }

private:
	device_hooks* fHooks;
	std::vector<void*> fCookies;
};

/*
    A permit advances exactly one poll. Arrival at the following snooze means
    the real decoder and enqueue calls have completed before assertions run.
*/
void
AdvanceMatrix(uint8 first_column, uint8 second_column = 0)
{
	size_t next = Count("poll.sleep") + 1;
	SetMatrix(first_column, second_column);
	Permit("poll.sleep");
	WaitFor("poll.sleep", next);
}

status_t
ReadKey(DriverFixture& fixture, void* cookie, raw_key_info& packet)
{
	return fixture.Hooks()->control(cookie, KB_READ, &packet, sizeof(packet));
}

void
CheckKey(const raw_key_info& packet, uint32 keycode, bool pressed)
{
	DRIVER_CHECK(packet.keycode == keycode);
	DRIVER_CHECK(packet.is_keydown == pressed);
	DRIVER_CHECK(packet.timestamp > 0);
}

void
ReadBaselineEvent(DriverFixture& fixture, void* cookie, uint8 first_column = 0)
{
	{
		MutexLocker locker(sDriverState.lock);
		DRIVER_CHECK(sDriverState.event_indices.count == 1);
	}
	WaitForEventRequest request = {};
	DRIVER_CHECK(fixture.Hooks()->control(cookie, kIoctlWaitForEvent,
		&request, sizeof(request)) == B_OK);
	DRIVER_CHECK(request.event.event_type == CrosEc::kMkbpEventKeyMatrix);
	DRIVER_CHECK(request.event.payload_size == 2);
	DRIVER_CHECK(request.event.payload[0] == first_column);
	DRIVER_CHECK(request.event.payload[1] == 0);
}

/* ------------------------------------------------------------------------- */
/* Concurrency and error paths                                               */
/* ------------------------------------------------------------------------- */

void
ConcurrentFirstOpen()
{
	DriverFixture fixture;
	Pause("transport.probe");
	void* first = nullptr;
	void* second = nullptr;
	AsyncCall first_open("first.open.done", [&] { return fixture.TryOpen(&first); });
	WaitFor("transport.probe", 1);
	AsyncCall second_open("second.open.done", [&] { return fixture.TryOpen(&second); });
	WaitFor(kLifecycleContended, 1);
	DRIVER_CHECK(Count("transport.probe") == 1);
	DRIVER_CHECK(!first_open.Done() && !second_open.Done());
	Release("transport.probe");
	DRIVER_CHECK(first_open.Result() == B_OK);
	DRIVER_CHECK(second_open.Result() == B_OK);
	fixture.Adopt(first);
	fixture.Adopt(second);
	WaitFor("poll.sleep", 1);
	DRIVER_CHECK(Count("transport.probe") == 1);
	DRIVER_CHECK(Count("thread.spawn") == 1);
	DRIVER_CHECK(Count("thread.entered") == 1);
	DRIVER_CHECK(sDriverState.open_count == 2);
}

void
CloseWakesOnlyClosedKeyboardReader()
{
	DriverFixture fixture;
	void* desktop = fixture.Open();
	void* debugger = fixture.Open();
	DRIVER_CHECK(fixture.Hooks()->control(debugger, KB_SET_DEBUG_READER,
		nullptr, 0) == B_OK);
	raw_key_info desktop_packet = {};
	raw_key_info debug_packet = {};
	AsyncCall desktop_read("desktop.done", [&] {
		return ReadKey(fixture, desktop, desktop_packet);
	});
	WaitFor(kKeyboardWait, 1);
	AsyncCall debugger_read("debugger.done", [&] {
		return ReadKey(fixture, debugger, debug_packet);
	});
	WaitFor(kKeyboardWait, 2);
	DRIVER_CHECK(fixture.Hooks()->close(desktop) == B_OK);
	DRIVER_CHECK(desktop_read.Result() == B_CANCELED);
	/* The other reader must wake, recheck its cookie, and register again. */
	WaitFor(kKeyboardWait, 3);
	DRIVER_CHECK(!debugger_read.Done());
	DRIVER_CHECK(atomic_get(&sDriverState.running) != 0);
	DRIVER_CHECK(Count("thread.join") == 0);
	fixture.Forget(desktop);
	DRIVER_CHECK(fixture.Hooks()->free(desktop) == B_OK);
	DRIVER_CHECK(LiveThreads() == 1);
	AdvanceMatrix(1);
	DRIVER_CHECK(debugger_read.Result() == B_OK);
	CheckKey(debug_packet, 1, true);
}

void
CloseWakesOnlyClosedRawReader()
{
	DriverFixture fixture;
	void* first = fixture.Open();
	void* second = fixture.Open();
	ReadBaselineEvent(fixture, first);
	WaitForEventRequest first_request = {};
	WaitForEventRequest second_request = {};
	AsyncCall first_read("first.raw.done", [&] {
		return fixture.Hooks()->control(first, kIoctlWaitForEvent,
			&first_request, sizeof(first_request));
	});
	WaitFor(kRawWait, 1);
	AsyncCall second_read("second.raw.done", [&] {
		return fixture.Hooks()->control(second, kIoctlWaitForEvent,
			&second_request, sizeof(second_request));
	});
	WaitFor(kRawWait, 2);
	DRIVER_CHECK(fixture.Hooks()->close(first) == B_OK);
	DRIVER_CHECK(first_read.Result() == B_CANCELED);
	WaitFor(kRawWait, 3);
	DRIVER_CHECK(!second_read.Done());
	AdvanceMatrix(1);
	DRIVER_CHECK(second_read.Result() == B_OK);
	DRIVER_CHECK(second_request.event.event_type == CrosEc::kMkbpEventKeyMatrix);
	DRIVER_CHECK(second_request.event.payload_size == 2);
	DRIVER_CHECK(second_request.event.payload[0] == 1);
}

void
FinalFreeJoinsBeforeReopen()
{
	DriverFixture fixture;
	void* cookie = fixture.Open();
	DRIVER_CHECK(fixture.Hooks()->close(cookie) == B_OK);
	DRIVER_CHECK(atomic_get(&sDriverState.running) != 0);
	fixture.Forget(cookie);
	/* The real stop loop must retry an interrupted join before returning. */
	FailNext("thread.join");
	AsyncCall final_free("free.done", [&] {
		return fixture.Hooks()->free(cookie);
	});
	WaitFor("thread.join", 2);
	DRIVER_CHECK(atomic_get(&sDriverState.running) == 0);
	DRIVER_CHECK(!final_free.Done());
	DRIVER_CHECK(LiveThreads() == 1);
	void* reopened = nullptr;
	size_t contention = Count(kLifecycleContended) + 1;
	AsyncCall reopen("reopen.done", [&] { return fixture.TryOpen(&reopened); });
	WaitFor(kLifecycleContended, contention);
	DRIVER_CHECK(!reopen.Done());
	DRIVER_CHECK(Count("transport.probe") == 1);
	Permit("poll.sleep");
	DRIVER_CHECK(final_free.Result() == B_OK);
	DRIVER_CHECK(reopen.Result() == B_OK);
	fixture.Adopt(reopened);
	WaitFor("poll.sleep", 2);
	DRIVER_CHECK(Count("thread.joined") == 1);
	DRIVER_CHECK(Count("thread.exited") == 1);
	DRIVER_CHECK(Count("thread.spawn") == 2);
	DRIVER_CHECK(LiveThreads() == 1);
	DRIVER_CHECK(sDriverState.open_count == 1);
}

void
IndependentDesktopAndDebuggerReleases()
{
	DriverFixture fixture;
	void* desktop = fixture.Open();
	void* debugger = fixture.Open();
	DRIVER_CHECK(fixture.Hooks()->control(debugger, KB_SET_DEBUG_READER,
		nullptr, 0) == B_OK);
	raw_key_info desktop_packet = {};
	raw_key_info debug_packet = {};
	AsyncCall first_read("desktop.done", [&] {
		return ReadKey(fixture, desktop, desktop_packet);
	});
	WaitFor(kKeyboardWait, 1);
	AdvanceMatrix(1);
	DRIVER_CHECK(first_read.Result() == B_OK);
	DRIVER_CHECK(ReadKey(fixture, debugger, debug_packet) == B_OK);
	CheckKey(desktop_packet, 1, true);
	CheckKey(debug_packet, 1, true);
	AdvanceMatrix(0);
	/* Consuming one stream's release must leave the other stream's release. */
	DRIVER_CHECK(ReadKey(fixture, debugger, debug_packet) == B_OK);
	DRIVER_CHECK(ReadKey(fixture, desktop, desktop_packet) == B_OK);
	CheckKey(debug_packet, 1, false);
	CheckKey(desktop_packet, 1, false);
	AdvanceMatrix(1);
	DRIVER_CHECK(ReadKey(fixture, desktop, desktop_packet) == B_OK);
	DRIVER_CHECK(ReadKey(fixture, debugger, debug_packet) == B_OK);
	AdvanceMatrix(0);
	DRIVER_CHECK(ReadKey(fixture, desktop, desktop_packet) == B_OK);
	DRIVER_CHECK(ReadKey(fixture, debugger, debug_packet) == B_OK);
	CheckKey(desktop_packet, 1, false);
	CheckKey(debug_packet, 1, false);
}

void
KeyboardCopyFailurePreservesRelease()
{
	DriverFixture fixture;
	void* cookie = fixture.Open();
	raw_key_info packet = {};
	AsyncCall first_read("read.done", [&] { return ReadKey(fixture, cookie, packet); });
	WaitFor(kKeyboardWait, 1);
	AdvanceMatrix(1);
	DRIVER_CHECK(first_read.Result() == B_OK);
	CheckKey(packet, 1, true);
	AdvanceMatrix(0);
	CrosEc::KeyPacket expected;
	{
		MutexLocker locker(sDriverState.lock);
		DRIVER_CHECK(sDriverState.keyboard_stream.Peek(expected));
	}
	FailNext("user.copy");
	DRIVER_CHECK(ReadKey(fixture, cookie, packet) == B_BAD_ADDRESS);
	CheckKey(packet, 1, true);
	DRIVER_CHECK(ReadKey(fixture, cookie, packet) == B_OK);
	CheckKey(packet, 1, false);
	DRIVER_CHECK(packet.timestamp == expected.timestamp);
	{
		MutexLocker locker(sDriverState.lock);
		DRIVER_CHECK(!sDriverState.keyboard_stream.Peek(expected));
	}
}

void
HeldKeyAtFirstOpen()
{
	DriverFixture fixture;
	SetMatrix(1);
	void* desktop = fixture.Open();
	void* debugger = fixture.Open();
	ReadBaselineEvent(fixture, desktop, 1);
	DRIVER_CHECK(fixture.Hooks()->control(debugger, KB_SET_DEBUG_READER,
		nullptr, 0) == B_OK);
	/* No transition after open: both readers must recover the baseline hold. */
	raw_key_info desktop_packet = {};
	raw_key_info debug_packet = {};
	DRIVER_CHECK(ReadKey(fixture, desktop, desktop_packet) == B_OK);
	DRIVER_CHECK(ReadKey(fixture, debugger, debug_packet) == B_OK);
	CheckKey(desktop_packet, 1, true);
	CheckKey(debug_packet, 1, true);
	AdvanceMatrix(0);
	DRIVER_CHECK(ReadKey(fixture, desktop, desktop_packet) == B_OK);
	DRIVER_CHECK(ReadKey(fixture, debugger, debug_packet) == B_OK);
	CheckKey(desktop_packet, 1, false);
	CheckKey(debug_packet, 1, false);
}

void
RawCopyFailurePreservesEvent()
{
	DriverFixture fixture;
	void* cookie = fixture.Open();
	ReadBaselineEvent(fixture, cookie);
	AdvanceMatrix(1);
	RawEvent expected;
	{
		MutexLocker locker(sDriverState.lock);
		DRIVER_CHECK(sDriverState.event_indices.count == 1);
		expected = sDriverState.event_queue[sDriverState.event_indices.read_index];
	}
	WaitForEventRequest request = {};
	/* First copy reads the request. Fail only its output copy. */
	FailNext("user.copy", 1);
	DRIVER_CHECK(fixture.Hooks()->control(cookie, kIoctlWaitForEvent,
		&request, sizeof(request)) == B_BAD_ADDRESS);
	DRIVER_CHECK(fixture.Hooks()->control(cookie, kIoctlWaitForEvent,
		&request, sizeof(request)) == B_OK);
	DRIVER_CHECK(std::memcmp(&request.event, &expected, sizeof(expected)) == 0);
	{
		MutexLocker locker(sDriverState.lock);
		DRIVER_CHECK(sDriverState.event_indices.count == 0);
	}
}

void
ReaderOwnershipAndReplacement()
{
	DriverFixture fixture;
	void* reader = fixture.Open();
	void* other = fixture.Open();
	raw_key_info packet = {};
	AsyncCall pending("reader.done", [&] { return ReadKey(fixture, reader, packet); });
	WaitFor(kKeyboardWait, 1);
	raw_key_info unused = {};
	DRIVER_CHECK(ReadKey(fixture, other, unused) == B_BUSY);
	DRIVER_CHECK(fixture.Hooks()->control(reader, KB_SET_DEBUG_READER,
		nullptr, 0) == B_BUSY);
	DRIVER_CHECK(fixture.Hooks()->close(reader) == B_OK);
	DRIVER_CHECK(pending.Result() == B_CANCELED);
	/* Repeated close must not revoke a replacement's ownership. */
	AsyncCall replacement("replacement.done", [&] {
		return ReadKey(fixture, other, packet);
	});
	WaitFor(kKeyboardWait, 2);
	DRIVER_CHECK(fixture.Hooks()->close(reader) == B_OK);
	DRIVER_CHECK(ReadKey(fixture, reader, unused) == B_CANCELED);
	AdvanceMatrix(1);
	DRIVER_CHECK(replacement.Result() == B_OK);
	CheckKey(packet, 1, true);
}

void
ConditionVariableAllocationFailures()
{
	for (size_t skip = 0; skip < 2; skip++) {
		Prepare();
		FailNext("cv.allocate", skip);
		DRIVER_CHECK(init_driver() == B_NO_MEMORY);
		DRIVER_CHECK(publish_devices() == nullptr);
		CheckNoResources();
		/* A failed init must not poison the next module load. */
		DRIVER_CHECK(init_driver() == B_OK);
		uninit_driver();
		CheckNoResources();
	}
}

void
FailedOpenCanRetry(const char* point, status_t expected)
{
	DriverFixture fixture;
	FailNext(point);
	void* cookie = nullptr;
	DRIVER_CHECK(fixture.TryOpen(&cookie) == expected);
	DRIVER_CHECK(cookie == nullptr);
	DRIVER_CHECK(sDriverState.open_count == 0);
	DRIVER_CHECK(sDriverState.poll_thread == -1);
	DRIVER_CHECK(atomic_get(&sDriverState.running) == 0);
	DRIVER_CHECK(LiveThreads() == 0);
	DRIVER_CHECK(Count("cookie.created") == Count("cookie.deleted"));
	if (std::strcmp(point, "thread.resume") == 0) {
		DRIVER_CHECK(Count("thread.killed") == 1);
		DRIVER_CHECK(Count("thread.joined") == 1);
		DRIVER_CHECK(Count("thread.entered") == 0);
	}
	fixture.Open();
	DRIVER_CHECK(LiveThreads() == 1);
}

void CookieAllocationFailure() { FailedOpenCanRetry("cookie.allocate", B_NO_MEMORY); }
void ProbeFailure() { FailedOpenCanRetry("transport.probe", B_ERROR); }
void BaselineFailure() { FailedOpenCanRetry("transport.matrix", B_ERROR); }
void SpawnFailure() { FailedOpenCanRetry("thread.spawn", B_NO_MEMORY); }
void ResumeFailure() { FailedOpenCanRetry("thread.resume", B_ERROR); }

void
DefaultKeymapGate()
{
	DriverFixture fixture;
	DRIVER_CHECK(init_hardware() == B_NOT_SUPPORTED);
	void* cookie = nullptr;
	DRIVER_CHECK(fixture.TryOpen(&cookie) == B_NOT_SUPPORTED);
	DRIVER_CHECK(cookie == nullptr);
	DRIVER_CHECK(Count("transport.probe") == 0);
	DRIVER_CHECK(Count("transport.matrix") == 0);
	DRIVER_CHECK(Count("thread.spawn") == 0);
	DRIVER_CHECK(sDriverState.open_count == 0);
}

struct TestCase {
	const char* name;
	void (*run)();
};

/* ------------------------------------------------------------------------- */
/* Fail-fast runner with a deadlock watchdog                                  */
/* ------------------------------------------------------------------------- */

int
RunTests()
{
	const TestCase cases[] = {
		{ "ConcurrentFirstOpen", ConcurrentFirstOpen },
		{ "CloseWakesOnlyClosedKeyboardReader", CloseWakesOnlyClosedKeyboardReader },
		{ "CloseWakesOnlyClosedRawReader", CloseWakesOnlyClosedRawReader },
		{ "FinalFreeJoinsBeforeReopen", FinalFreeJoinsBeforeReopen },
		{ "IndependentDesktopAndDebuggerReleases", IndependentDesktopAndDebuggerReleases },
		{ "KeyboardCopyFailurePreservesRelease", KeyboardCopyFailurePreservesRelease },
		{ "HeldKeyAtFirstOpen", HeldKeyAtFirstOpen },
		{ "RawCopyFailurePreservesEvent", RawCopyFailurePreservesEvent },
		{ "ReaderOwnershipAndReplacement", ReaderOwnershipAndReplacement },
		{ "ConditionVariableAllocationFailures", ConditionVariableAllocationFailures },
		{ "CookieAllocationFailure", CookieAllocationFailure },
		{ "ProbeFailure", ProbeFailure },
		{ "BaselineFailure", BaselineFailure },
		{ "SpawnFailure", SpawnFailure },
		{ "ResumeFailure", ResumeFailure }
	};
	if (HAIKU_CROS_EC_ALLOW_SYNTHETIC_KEYMAP == 0) {
		DefaultKeymapGate();
		std::puts("[PASS] DefaultKeymapGate (no transport calls)");
		return 0;
	}
	for (const TestCase& test : cases) {
		std::printf("[RUN] %s\n", test.name);
		std::fflush(stdout);
		test.run();
		std::printf("[PASS] %s\n", test.name);
	}
	std::printf("[SUMMARY] passed=%zu failed=0\n", sizeof(cases) / sizeof(cases[0]));
	return 0;
}

} /* anonymous namespace */

int
main()
{
	std::mutex lock;
	std::condition_variable changed;
	bool finished = false;
	std::thread watchdog([&] {
		std::unique_lock<std::mutex> locker(lock);
		if (!changed.wait_for(locker, std::chrono::seconds(30), [&] { return finished; }))
			HaikuTest::Fail("driver suite watchdog expired (possible deadlock)");
	});
	int result = RunTests();
	{
		std::lock_guard<std::mutex> locker(lock);
		finished = true;
		changed.notify_one();
	}
	watchdog.join();
	return result;
}

/* end of CrosEcKeyboardDriverTests.cpp */
