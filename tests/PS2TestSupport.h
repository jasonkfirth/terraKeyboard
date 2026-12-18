/*
 * Project: Haiku Terra PS/2 hardening
 * File: PS2TestSupport.h
 * Purpose: Model the kernel and i8042 interfaces used by the PS/2 tests.
 * Responsibilities: Check callback context, serialize fake hardware and model
 * finite semaphore deadlines with a deterministic clock.
 * This file does not emulate Haiku's scheduler or access hardware.
 */

#ifndef PS2_TEST_SUPPORT_H
#define PS2_TEST_SUPPORT_H

#include <atomic>
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <thread>
#include <vector>

using uint8 = uint8_t;
using uint32 = uint32_t;
using int32 = int32_t;
using bigtime_t = int64_t;
using status_t = int32_t;
using sem_id = int32_t;
using spinlock = std::mutex;
using mutex = std::mutex;

const status_t B_OK = 0;
const status_t B_BAD_VALUE = -1;
const status_t B_TIMED_OUT = -2;
const status_t B_IO_ERROR = -3;
const status_t B_BUSY = -4;
const status_t B_ERROR = -5;
const status_t B_HANDLED_INTERRUPT = 1;
const status_t B_UNHANDLED_INTERRUPT = 0;
const status_t B_INVOKE_SCHEDULER = 2;
const uint32 B_RELATIVE_TIMEOUT = 1;
const uint32 B_ABSOLUTE_TIMEOUT = 2;
const uint32 B_DO_NOT_RESCHEDULE = 4;
const int B_PERIODIC_TIMER = 3;
const bigtime_t B_INFINITE_TIMEOUT = INT64_MAX;

#define TRACE(...) do {} while (false)
#define INFO(...) do {} while (false)
#define TRACE_ONLY [[maybe_unused]]

#include "ps2_defs.h"

struct ps2_dev;
struct data_history {
	bigtime_t time;
	uint8 data;
	bool error;
};

struct ps2_dev {
	const char* name = "test PS/2";
	bool active = true;
	uint8 idx = 0;
	sem_id result_sem = 1;
	int32 flags = 0;
	uint8* result_buf = nullptr;
	int result_buf_idx = 0;
	int result_buf_cnt = 0;
	data_history history[2] = {};
	int32 (*handle_int)(ps2_dev*) = nullptr;
};

#define PS2_DEVICE_COUNT 6
#define PS2_DEVICE_MOUSE 0
#define PS2_DEVICE_KEYB 5
#define PS2_FLAG_KEYB (1 << 0)
#define PS2_FLAG_ENABLED (1 << 2)
#define PS2_FLAG_CMD (1 << 3)
#define PS2_FLAG_ACK (1 << 4)
#define PS2_FLAG_NACK (1 << 5)
#define PS2_FLAG_GETID (1 << 6)
#define PS2_FLAG_RESEND (1 << 7)

inline int32 atomic_get(int32* value) { return __atomic_load_n(value, __ATOMIC_SEQ_CST); }
inline int32 atomic_add(int32* value, int32 add) { return __atomic_fetch_add(value, add, __ATOMIC_SEQ_CST); }
inline void atomic_or(int32* value, int32 bits) { __atomic_fetch_or(value, bits, __ATOMIC_SEQ_CST); }
inline void atomic_and(int32* value, int32 bits) { __atomic_fetch_and(value, bits, __ATOMIC_SEQ_CST); }

static thread_local bool sInInterrupt = false;
static thread_local int sReceiveLocks = 0;
static spinlock gPS2Lock;
static mutex gControllerLock;
static bool gActiveMultiplexingEnabled = false;
static bool gSetupComplete = true;
static bool sIgnoreInterrupts = false;
static ps2_dev ps2_device[PS2_DEVICE_COUNT];

class InterruptsSpinLocker {
public:
	explicit InterruptsSpinLocker(spinlock& lock) : fLock(lock)
	{
		fLock.lock();
		sReceiveLocks++;
	}
	~InterruptsSpinLocker()
	{
		sReceiveLocks--;
		fLock.unlock();
	}
private:
	spinlock& fLock;
};

using MutexLocker = std::lock_guard<mutex>;
inline void mutex_lock(mutex* lock) { assert(!sInInterrupt); lock->lock(); }
inline void mutex_unlock(mutex* lock) { lock->unlock(); }

struct timer {
	int32 (*hook)(timer*) = nullptr;
	bigtime_t period = 0;
	bigtime_t next = 0;
};

static timer sKeyboardTimer;
static bool sKeyboardTimerInstalled = false;
static std::vector<timer*> sTimers;
static bigtime_t sNow = 0;
static bool sFailTimer = false;
static int sTimerCallbacks = 0;
static int sCancelledTimers = 0;
static std::map<sem_id, int32> sSemaphores;

inline bigtime_t system_time() { return sNow; }

inline int32 interrupt_call(const std::function<int32()>& callback)
{
	assert(!sInInterrupt);
	sInInterrupt = true;
	int32 result = callback();
	sInInterrupt = false;
	return result;
}

inline status_t add_timer(timer* event, int32 (*hook)(timer*), bigtime_t period,
	int flags)
{
	assert(!sInInterrupt && sReceiveLocks == 0);
	assert(period > 0 && flags == B_PERIODIC_TIMER);
	if (sFailTimer)
		return B_ERROR;
	event->hook = hook;
	event->period = period;
	event->next = sNow + period;
	sTimers.push_back(event);
	return B_OK;
}

inline bool cancel_timer(timer* event)
{
	assert(!sInInterrupt && sReceiveLocks == 0);
	for (auto it = sTimers.begin(); it != sTimers.end(); ++it) {
		if (*it == event) {
			sTimers.erase(it);
			sCancelledTimers++;
			return false;
		}
	}
	assert(false);
	return false;
}

inline void advance_time(bigtime_t deadline)
{
	assert(!sInInterrupt && sReceiveLocks == 0);
	while (sNow < deadline) {
		bigtime_t next = deadline;
		for (timer* event : sTimers) {
			if (event->next < next)
				next = event->next;
		}
		sNow = next;
		for (timer* event : sTimers) {
			if (event->next <= sNow) {
				event->next += event->period;
				sTimerCallbacks++;
				interrupt_call([&] { return event->hook(event); });
			}
		}
	}
}

inline void snooze(bigtime_t delay) { advance_time(sNow + delay); }

inline status_t get_sem_count(sem_id id, int32* count)
{
	if (sSemaphores.count(id) == 0)
		return B_BAD_VALUE;
	*count = sSemaphores[id];
	return B_OK;
}

inline status_t acquire_sem_etc(sem_id id, int32 count, uint32 flags,
	bigtime_t timeout)
{
	assert(!sInInterrupt && sReceiveLocks == 0);
	bigtime_t deadline = flags == B_ABSOLUTE_TIMEOUT ? timeout : sNow + timeout;
	while (sSemaphores[id] < count && sNow < deadline) {
		bigtime_t next = deadline;
		for (timer* event : sTimers) {
			if (event->next < next)
				next = event->next;
		}
		advance_time(next);
	}
	if (sSemaphores[id] < count)
		return B_TIMED_OUT;
	sSemaphores[id] -= count;
	return B_OK;
}

inline void release_sem_etc(sem_id id, int32 count, uint32 flags)
{
	assert(sInInterrupt && sReceiveLocks == 1);
	assert(flags == B_DO_NOT_RESCHEDULE);
	sSemaphores[id] += count;
}

struct PS2Byte {
	uint8 status;
	uint8 data;
};

static std::mutex sHardwareLock;
static std::deque<PS2Byte> sBytes;
static std::vector<uint8> sWrites;
static std::vector<uint8> sPrefixes;
static std::vector<PS2Byte> sInput;
static std::vector<int> sDevices;
static bool sInputBusy = false;
static int sBusyAfterWrites = -1;
static bool sContinuousInput = false;
static uint8 sContinuousStatus = PS2_STATUS_AUX_DATA;
static int sReads = 0;
static int sHotplug = 0;
static std::function<void(uint8)> sWriteResponse;
static std::function<void()> sInputHook;

inline uint8 read_io_8(uint16_t port)
{
	std::lock_guard<std::mutex> hardware(sHardwareLock);
	if (port == PS2_PORT_CTRL) {
		uint8 status = sInputBusy ? PS2_STATUS_INPUT_BUFFER_FULL : 0;
		if (!sBytes.empty())
			return status | PS2_STATUS_OUTPUT_BUFFER_FULL | sBytes.front().status;
		if (sContinuousInput)
			return status | PS2_STATUS_OUTPUT_BUFFER_FULL | sContinuousStatus;
		return status;
	}
	assert(port == PS2_PORT_DATA);
	assert((sInInterrupt && sReceiveLocks == 1) || sIgnoreInterrupts);
	sReads++;
	if (!sBytes.empty()) {
		uint8 data = sBytes.front().data;
		sBytes.pop_front();
		return data;
	}
	assert(sContinuousInput);
	return 0x1e;
}

inline void write_io_8(uint16_t port, uint8 data)
{
	assert(!sInInterrupt);
	if (port == PS2_PORT_CTRL) {
		sPrefixes.push_back(data);
		return;
	}
	assert(port == PS2_PORT_DATA && sReceiveLocks == 1);
	sWrites.push_back(data);
	if (sWriteResponse)
		sWriteResponse(data);
	if (sBusyAfterWrites == static_cast<int>(sWrites.size()))
		sInputBusy = true;
}

struct isa_module_info {
	uint8 (*read_io_8)(uint16_t);
	void (*write_io_8)(uint16_t, uint8);
};
static isa_module_info sISA = {read_io_8, write_io_8};
static isa_module_info* gIsa = &sISA;

inline int32 input_handler(ps2_dev* dev)
{
	assert(sInInterrupt && sReceiveLocks == 1);
	if (sInputHook)
		sInputHook();
	sDevices.push_back(static_cast<int>(dev - ps2_device));
	sInput.push_back({static_cast<uint8>(dev->history[0].error),
		dev->history[0].data});
	return B_INVOKE_SCHEDULER;
}

inline void ps2_service_notify_device_added(ps2_dev*) { assert(sInInterrupt); sHotplug++; }
inline void ps2_service_notify_device_removed(ps2_dev*) { assert(sInInterrupt); sHotplug++; }
inline void ps2_service_notify_device_republish(ps2_dev*) { assert(sInInterrupt); sHotplug++; }
static int32 ps2_dev_handle_int(ps2_dev* dev);

struct keyboard_cookie { bool is_reader; bool is_debugger; };
static mutex sInitializeLock;
static int32 sKeyboardOpenCount = 1;
static bool sHasKeyboardReader = true;
static bool sHasDebugReader = false;
static void* sKeyBuffer = nullptr;
static sem_id sKeyboardSem = 20;
static uint8 sKeyboardIds[2];
static std::atomic<bool> sFreedBuffer(false);

inline void delete_packet_buffer(void*)
{
	assert(!sInInterrupt && sReceiveLocks == 0);
	sFreedBuffer = true;
}
inline void delete_sem(sem_id id) { sSemaphores.erase(id); }

#endif

/* end of PS2TestSupport.h */
