/*
    Project: Haiku ChromeOS EC Port
    --------------------------------

    File: CrosEcKeyboardDriver.cpp

    Purpose:

        Provide a real Haiku legacy keyboard driver entry point for the
        ChromeOS EC LPC keyboard path.

    Responsibilities:

        - publish a standard Haiku keyboard device
        - poll the EC keyboard matrix and turn transitions into `raw_key_info`
        - expose EC button/switch state through the raw bring-up event queue
        - expose extra bring-up ioctls for EC inspection and host commands

    This file intentionally does NOT contain:

        - Chromebook-specific final keymaps
        - interrupt-based event delivery
        - non-LPC transports
*/

#ifdef CROS_EC_DRIVER_TEST
#include "HaikuTestKernel.h"
#else
#include <Drivers.h>
#include <KernelExport.h>
#include <keyboard_mouse_driver.h>
#include <condition_variable.h>
#include <lock.h>
#include <util/AutoLock.h>
#endif

#include <stdlib.h>
#include <string.h>
#include <new>

#include "CrosEcDefs.h"
#include "CrosEcDeviceInterface.h"
#include "CrosEcKeyboardMatrix.h"
#include "CrosEcKeyStream.h"
#include "CrosEcLpcTransport.h"
#include "CrosEcMkbpInput.h"
#include "CrosEcProtocol.h"

using namespace HaikuCrosEc;

namespace {

#ifndef HAIKU_CROS_EC_PUBLISHED_DEVICE
#	define HAIKU_CROS_EC_PUBLISHED_DEVICE "input/keyboard/cros_ec/0"
#endif

#ifndef HAIKU_CROS_EC_START_HARDWARE_ON_OPEN
#	define HAIKU_CROS_EC_START_HARDWARE_ON_OPEN 1
#endif

#ifndef HAIKU_CROS_EC_ALLOW_HOST_COMMAND_IOCTL
#	define HAIKU_CROS_EC_ALLOW_HOST_COMMAND_IOCTL 0
#endif

#ifndef HAIKU_CROS_EC_ALLOW_UNSAFE_HOST_COMMAND_IOCTL
#	define HAIKU_CROS_EC_ALLOW_UNSAFE_HOST_COMMAND_IOCTL 0
#endif

/* Diagnostic builds only. Matrix positions are not Haiku physical keycodes. */
#ifndef HAIKU_CROS_EC_ALLOW_SYNTHETIC_KEYMAP
#	define HAIKU_CROS_EC_ALLOW_SYNTHETIC_KEYMAP 0
#endif

#if HAIKU_CROS_EC_START_HARDWARE_ON_OPEN
#	define HAIKU_CROS_EC_MAYBE_UNUSED
#else
#	define HAIKU_CROS_EC_MAYBE_UNUSED __attribute__((unused))
#endif

static const char* sPublishedDevices[] = {
	HAIKU_CROS_EC_PUBLISHED_DEVICE,
	NULL
};

static const size_t kKeyboardQueueCapacity = 128;
static const size_t kEventQueueCapacity = 32;
static const bigtime_t kPollIntervalUs = 10000;
static const uint32 kPeripheralPollDivider = 5;
static const uint32 kMaxEventsPerPoll = 16;
static const uint32 kMaxBringUpPressedKeys = 12;
static const uint8 kFallbackKeyboardRows = 8;
/* Release keys after half a second of unreadable state, including EC reset. */
static const bigtime_t kInputFailureReleaseUs = 500000;

struct KeyboardCookie {
	bool is_reader;
	bool is_debugger;
	bool closed;
};

struct RingQueueIndices {
	size_t read_index;
	size_t write_index;
	size_t count;
};

struct DriverState {
	bool initialized;
	int32 running;
	bool has_reader;
	bool has_debug_reader;
	int32 open_count;
	thread_id poll_thread;
	ConditionVariable* keyboard_changed;
	ConditionVariable* event_changed;
	mutex lock;

	CrosEcLpcTransport transport;
	CrosEc::KeyboardMatrixDecoder decoder;
	CrosEc::MkbpInputStateTracker input_state;

	uint8 rows;
	uint8 cols;
	bool use_legacy_matrix_command;
	bool has_mkbp_event_fifo;
	uint8 mkbp_event_version;
	int32 keyboard_id;
	int32 repeat_rate;
	bigtime_t repeat_delay;

	CrosEc::KeyStream<kKeyboardQueueCapacity> keyboard_stream;
	CrosEc::KeyStream<kKeyboardQueueCapacity> debugger_stream;

	RawEvent event_queue[kEventQueueCapacity];
	RingQueueIndices event_indices;
};

/*
    Lifecycle lock -> state lock is the only nested lock order. Open and
    free_cookie serialize complete start/stop transitions. Haiku can call
    close while an ioctl is blocked; free_cookie runs after those operations
    have released their references. Close only marks the cookie and wakes
    its waiters. Transport calls and thread joins never hold the state lock.

    The poll thread alone owns the matrix decoder. running is atomic; reader
    flags, queues, and current button/switch state use the state lock.
*/
static mutex sLifecycleLock = MUTEX_INITIALIZER("cros_ec lifecycle lock");

DriverState sDriverState = {
	false,
	0,
	false,
	false,
	0,
	-1,
	nullptr,
	nullptr,
	MUTEX_INITIALIZER("cros_ec keyboard lock"),
	{},
	{},
	{},
	0,
	0,
	false,
	false,
	0,
	0,
	350,
	300000,
	{},
	{},
	{},
	{ 0, 0, 0 }
};


/* ------------------------------------------------------------------------- */
/* Queue helpers                                                             */
/* ------------------------------------------------------------------------- */

template<typename EntryType, size_t Capacity>
static void
PushQueueEntry(EntryType (&queue)[Capacity], RingQueueIndices& indices,
	const EntryType& entry)
{
	if (indices.count == Capacity) {
		/*
		    Drop the oldest entry when readers fall behind.

		    For keyboard state bring-up this is preferable to freezing the
		    queue forever on the first overflow, because it lets the stream
		    converge back toward the current hardware state.
		*/
		indices.read_index = (indices.read_index + 1) % Capacity;
		indices.count--;
	}

	queue[indices.write_index] = entry;
	indices.write_index = (indices.write_index + 1) % Capacity;
	indices.count++;
}


template<typename EntryType, size_t Capacity>
static bool
PopQueueEntry(EntryType (&queue)[Capacity], RingQueueIndices& indices,
	EntryType& entry)
{
	if (indices.count == 0)
		return false;

	entry = queue[indices.read_index];
	indices.read_index = (indices.read_index + 1) % Capacity;
	indices.count--;
	return true;
}


static void
ResetQueues(DriverState& state)
{
	MutexLocker locker(state.lock);

	state.keyboard_stream.Clear();
	state.debugger_stream.Clear();

	state.event_indices.read_index = 0;
	state.event_indices.write_index = 0;
	state.event_indices.count = 0;
}


static void
PushKeyboardPacket(DriverState& state, uint32 keycode, bool is_keydown)
{
	MutexLocker locker(state.lock);
	bigtime_t now = system_time();
	state.keyboard_stream.Update(keycode, is_keydown, now);
	state.debugger_stream.Update(keycode, is_keydown, now);
	state.keyboard_changed->NotifyAll();
}


static void
PushRawEvent(DriverState& state, uint8 event_type, const uint8* payload,
	size_t payload_size)
{
	if (payload == NULL && payload_size > 0)
		return;

	if (payload_size > CrosEc::kMaxMkbpEventDataBytes)
		return;

	RawEvent event;
	memset(&event, 0, sizeof(event));
	event.timestamp_us = system_time();
	event.event_type = event_type;
	event.payload_size = static_cast<uint8>(payload_size);

	if (payload_size > 0)
		memcpy(event.payload, payload, payload_size);

	MutexLocker locker(state.lock);
	PushQueueEntry(state.event_queue, state.event_indices, event);
	state.event_changed->NotifyAll();
}


static void
PushRawMatrixEvent(DriverState& state, const uint8* matrix, size_t matrix_size)
{
	PushRawEvent(state, CrosEc::kMkbpEventKeyMatrix, matrix, matrix_size);
}


static void
PushRawUint32Event(DriverState& state, uint8 event_type, uint32 value)
{
	uint8 payload[CrosEc::kMkbpUint32PayloadBytes];
	if (!CrosEc::WriteLittleEndian32(value, payload, sizeof(payload)))
		return;

	PushRawEvent(state, event_type, payload, sizeof(payload));
}


static uint32
MaskForEventType(const DriverState& state, uint8 event_type)
{
	return state.input_state.SupportedMask(event_type);
}


static bool
UpdateCurrentEventState(DriverState& state, uint8 event_type, uint32 value)
{
	MutexLocker locker(state.lock);

	uint32 masked_value = 0;
	return state.input_state.UpdateState(event_type, value, masked_value);
}


#if HAIKU_CROS_EC_ALLOW_HOST_COMMAND_IOCTL
static bool
SafeHostCommandIoctl(const RunCommandRequest& request)
{
#if HAIKU_CROS_EC_ALLOW_UNSAFE_HOST_COMMAND_IOCTL
	(void)request;
	return true;
#else
	switch (request.command) {
		case CrosEc::kCmdMkbpInfo:
			return request.out_size == sizeof(CrosEc::MkbpInfoParams);

		case CrosEc::kCmdMkbpState:
		case CrosEc::kCmdGetNextEvent:
		case CrosEc::kCmdGetProtocolInfo:
			return request.out_size == 0;

		case CrosEc::kCmdGetCmdVersions:
			return request.out_size
					== sizeof(CrosEc::GetCommandVersionsParamsV0)
				|| request.out_size
					== sizeof(CrosEc::GetCommandVersionsParamsV1);

		default:
			return false;
	}
#endif
}
#endif


/* ------------------------------------------------------------------------- */
/* Keyboard layout helpers                                                   */
/* ------------------------------------------------------------------------- */

static uint8
RoundUpRowShift(uint8 cols)
{
	uint8 shift = 0;
	uint8 value = 1;

	while (value < cols) {
		value <<= 1;
		shift++;
	}

	return shift;
}


static bool
BuildBringUpKeymap(uint8 rows, uint8 cols, CrosEc::KeyboardMatrixLayout& layout)
{
	memset(&layout, 0, sizeof(layout));

	if (rows == 0 || rows > CrosEc::kMaxKeyboardRows)
		return false;

	if (cols == 0 || cols > CrosEc::kMaxKeyboardColumns)
		return false;

	layout.rows = rows;
	layout.cols = cols;
	layout.ghost_filter_enabled = true;
	layout.keycode_count = CrosEc::kMaxKeyboardScanCodes;

	uint8 row_shift = RoundUpRowShift(cols);
	for (uint8 row = 0; row < rows; row++) {
		for (uint8 col = 0; col < cols; col++) {
			size_t scan_code = (static_cast<size_t>(row) << row_shift) | col;
			if (scan_code >= CrosEc::kMaxKeyboardScanCodes)
				return false;

			/*
			    This is an explicit bring-up map, not a final Chromebook
			    layout.

			    It guarantees stable, unique raw keycodes for each matrix
			    position so the Haiku keyboard path can be exercised before
			    the real per-model keymap is recovered.
			*/
			layout.keycodes[scan_code] = static_cast<uint16>(scan_code + 1);
		}
	}

	return true;
}


/* ------------------------------------------------------------------------- */
/* Polling sink                                                              */
/* ------------------------------------------------------------------------- */

struct PollingSinkCookie {
	DriverState* state;
	bool saw_change;
};


static void
PollingSinkHandleChange(void* cookie,
	const CrosEc::KeyboardMatrixChange& change)
{
	PollingSinkCookie* polling_cookie = static_cast<PollingSinkCookie*>(cookie);
	if (polling_cookie == NULL || polling_cookie->state == NULL)
		return;

	polling_cookie->saw_change = true;
	PushKeyboardPacket(*polling_cookie->state, change.scan_code,
		change.pressed);
}


static void
PollingSinkHandleSync(void* cookie)
{
	(void)cookie;
}


static uint8
CountMatrixBits(uint8 value)
{
	uint8 count = 0;

	while (value != 0) {
		if ((value & 1) != 0)
			count++;

		value = static_cast<uint8>(value >> 1);
	}

	return count;
}


static bool
MatrixSnapshotLooksSafe(const DriverState& state, const uint8* matrix,
	size_t matrix_size)
{
	if (matrix == NULL || matrix_size != state.cols)
		return false;

	uint8 row_mask = 0xff;
	if (state.rows < 8)
		row_mask = static_cast<uint8>((1U << state.rows) - 1);

	uint32 pressed = 0;
	for (size_t index = 0; index < matrix_size; index++)
		pressed += CountMatrixBits(matrix[index] & row_mask);

	/*
	    During bring-up the keymap is only a stable scan-code map. If a bad
	    EC read looks like many keys are held, feeding that to input_server can
	    synthesize system shortcuts. Treat that as a bad sample and wait for a
	    sane matrix instead.
	*/
	return pressed <= kMaxBringUpPressedKeys;
}


static status_t
ReadKeyboardMatrix(DriverState& state, uint8* matrix, size_t matrix_capacity,
	size_t& actual_size)
{
	if (state.use_legacy_matrix_command) {
		return state.transport.ReadLegacyMatrix(matrix, matrix_capacity,
			actual_size);
	}

	return state.transport.ReadCurrentMatrix(matrix, matrix_capacity,
		actual_size);
}


static status_t
PrimeKeyboardBaseline(DriverState& state)
{
	uint8 matrix[CrosEc::kMaxKeyboardColumns];
	size_t actual_size = 0;
	status_t status = ReadKeyboardMatrix(state, matrix, state.cols,
		actual_size);
	if (status != B_OK)
		return status;

	if (!MatrixSnapshotLooksSafe(state, matrix, actual_size))
		return B_BAD_DATA;

	PollingSinkCookie polling_cookie = { &state, false };
	CrosEc::KeyboardMatrixSink sink = {
		&polling_cookie,
		PollingSinkHandleChange,
		PollingSinkHandleSync
	};
	if (!state.decoder.ProcessMatrixState(matrix, actual_size, sink))
		return B_BAD_DATA;
	PushRawMatrixEvent(state, matrix, actual_size);

	return B_OK;
}


static void
PollBitmappedEvent(DriverState& state, uint8 event_type)
{
	if (MaskForEventType(state, event_type) == 0)
		return;

	uint32 value = 0;
	status_t status = state.transport.ReadCurrentMkbpEventState(event_type,
		value);
	if (status != B_OK)
		return;

	value &= MaskForEventType(state, event_type);

	if (!UpdateCurrentEventState(state, event_type, value))
		return;

	PushRawUint32Event(state, event_type, value);
}


static void
HandleMkbpEvent(DriverState& state, uint8 event_type, const uint8* payload,
	size_t payload_size)
{
	PushRawEvent(state, event_type, payload, payload_size);

	switch (event_type) {
		case CrosEc::kMkbpEventKeyMatrix:
		{
			if (!MatrixSnapshotLooksSafe(state, payload, payload_size))
				break;

			PollingSinkCookie polling_cookie = {
				&state,
				false
			};
			CrosEc::KeyboardMatrixSink sink = {
				&polling_cookie,
				PollingSinkHandleChange,
				PollingSinkHandleSync
			};
			state.decoder.ProcessMatrixState(payload, payload_size, sink);
			break;
		}

		case CrosEc::kMkbpEventButton:
		case CrosEc::kMkbpEventSwitch:
		{
			uint32 value = 0;
			if (!CrosEc::ReadLittleEndian32(payload, payload_size, value))
				return;

			UpdateCurrentEventState(state, event_type, value);
			break;
		}

		default:
			break;
	}
}


static bool
DrainMkbpEventFifo(DriverState& state)
{
	if (!state.has_mkbp_event_fifo)
		return false;

	for (uint32 count = 0; count < kMaxEventsPerPoll; count++) {
		uint8 event_type = 0;
		bool has_more_events = false;
		uint8 payload[CrosEc::kMaxMkbpEventDataBytes];
		size_t payload_size = 0;

		status_t status = state.transport.ReadNextMkbpEvent(
			state.mkbp_event_version, event_type, has_more_events, payload,
			sizeof(payload), payload_size);

		if (status == B_WOULD_BLOCK)
			return false;

		if (status != B_OK)
			return false;

		HandleMkbpEvent(state, event_type, payload, payload_size);

		if (!has_more_events)
			return false;
	}
	return true;
}


/* ------------------------------------------------------------------------- */
/* Polling thread                                                            */
/* ------------------------------------------------------------------------- */

static int32
PollThreadEntry(void* cookie)
{
	DriverState& state = *static_cast<DriverState*>(cookie);
	uint8 matrix[CrosEc::kMaxKeyboardColumns];
	uint32 peripheral_poll_count = 0;
	bigtime_t last_good_matrix = system_time();
	bool released_after_error = false;

	while (atomic_get(&state.running) != 0) {
		/* Do not put a current snapshot ahead of older FIFO transitions. */
		if (DrainMkbpEventFifo(state)) {
			snooze(1000);
			continue;
		}

		size_t actual_size = 0;
		status_t status = B_OK;
		status = ReadKeyboardMatrix(state, matrix, state.cols, actual_size);
		if (status != B_OK
			|| !MatrixSnapshotLooksSafe(state, matrix, actual_size)) {
			if (!released_after_error
				&& system_time() - last_good_matrix >= kInputFailureReleaseUs) {
				MutexLocker locker(state.lock);
				bigtime_t now = system_time();
				state.keyboard_stream.ReleaseAll(now);
				state.debugger_stream.ReleaseAll(now);
				state.keyboard_changed->NotifyAll();
				state.decoder.Reset();
				released_after_error = true;
			}
			snooze(100000);
			continue;
		}
		last_good_matrix = system_time();
		released_after_error = false;

		PollingSinkCookie polling_cookie = {
			&state,
			false
		};
		CrosEc::KeyboardMatrixSink sink = {
			&polling_cookie,
			PollingSinkHandleChange,
			PollingSinkHandleSync
		};
		if (state.decoder.ProcessMatrixState(matrix, actual_size, sink)
			&& polling_cookie.saw_change) {
			PushRawMatrixEvent(state, matrix, actual_size);
		}

		peripheral_poll_count++;
		if (peripheral_poll_count >= kPeripheralPollDivider) {
			peripheral_poll_count = 0;
			PollBitmappedEvent(state, CrosEc::kMkbpEventButton);
			PollBitmappedEvent(state, CrosEc::kMkbpEventSwitch);
		}

		snooze(kPollIntervalUs);
	}

	return B_OK;
}


/* ------------------------------------------------------------------------- */
/* Driver lifetime helpers                                                   */
/* ------------------------------------------------------------------------- */

static status_t HAIKU_CROS_EC_MAYBE_UNUSED
StartHardware(DriverState& state)
{
	if (HAIKU_CROS_EC_ALLOW_SYNTHETIC_KEYMAP == 0) {
		dprintf("cros_ec_keyboard: no verified board keymap; use Terra PS/2\n");
		return B_NOT_SUPPORTED;
	}
	dprintf("cros_ec_keyboard: starting hardware\n");
	ResetQueues(state);

	status_t status = state.transport.Probe();
	if (status != B_OK) {
		dprintf("cros_ec_keyboard: probe failed, status %ld\n",
			static_cast<long>(status));
		return status;
	}

	uint8 rows = 0;
	uint8 cols = 0;
	bool use_legacy_matrix_command = false;
	status = state.transport.QueryMatrixInfo(rows, cols);
	if (status != B_OK) {
		status_t matrix_info_status = status;
		uint8 matrix[CrosEc::kMaxKeyboardColumns];
		size_t actual_size = 0;

		dprintf("cros_ec_keyboard: matrix info unavailable, status %ld\n",
			static_cast<long>(matrix_info_status));

		status = state.transport.ReadCurrentMatrix(matrix, sizeof(matrix),
			actual_size);
		if (status == B_OK && actual_size > 0
			&& actual_size <= CrosEc::kMaxKeyboardColumns) {
			rows = kFallbackKeyboardRows;
			cols = static_cast<uint8>(actual_size);
			dprintf("cros_ec_keyboard: using current matrix fallback "
				"rows=%u cols=%u\n", rows, cols);
		} else {
			dprintf("cros_ec_keyboard: current matrix fallback failed, "
				"status %ld, size %lu\n", static_cast<long>(status),
				static_cast<unsigned long>(actual_size));

			actual_size = 0;
			status = state.transport.ReadLegacyMatrix(matrix, sizeof(matrix),
				actual_size);
			if (status != B_OK || actual_size == 0
				|| actual_size > CrosEc::kMaxKeyboardColumns) {
				dprintf("cros_ec_keyboard: legacy matrix fallback failed, "
					"status %ld, size %lu\n", static_cast<long>(status),
					static_cast<unsigned long>(actual_size));
				return matrix_info_status;
			}

			rows = kFallbackKeyboardRows;
			cols = static_cast<uint8>(actual_size);
			use_legacy_matrix_command = true;
			dprintf("cros_ec_keyboard: using legacy matrix fallback "
				"rows=%u cols=%u\n", rows, cols);
		}
	}

	CrosEc::KeyboardMatrixLayout layout;
	if (!BuildBringUpKeymap(rows, cols, layout)) {
		dprintf("cros_ec_keyboard: unsupported matrix size rows=%u cols=%u\n",
			rows, cols);
		return B_BAD_VALUE;
	}

	if (!state.decoder.SetLayout(layout)) {
		dprintf("cros_ec_keyboard: failed to install matrix layout\n");
		return B_BAD_VALUE;
	}

	state.rows = rows;
	state.cols = cols;
	state.use_legacy_matrix_command = use_legacy_matrix_command;
	state.input_state.Reset();
	state.has_mkbp_event_fifo = false;
	state.mkbp_event_version = 0;

	status = PrimeKeyboardBaseline(state);
	if (status != B_OK) {
		dprintf("cros_ec_keyboard: failed to prime matrix baseline, "
			"status %ld\n", static_cast<long>(status));
		return status;
	}

	status = state.transport.DetectMkbpEventVersion(state.mkbp_event_version);
	if (status == B_OK) {
		state.has_mkbp_event_fifo = true;
		dprintf("cros_ec_keyboard: MKBP event FIFO version %u\n",
			state.mkbp_event_version);
	} else {
		dprintf("cros_ec_keyboard: MKBP event FIFO unavailable, status %ld\n",
			static_cast<long>(status));
	}

	uint32 supported_buttons = 0;
	status = state.transport.QueryMkbpEventMask(CrosEc::kMkbpEventButton,
		supported_buttons);
	if (status != B_OK)
		supported_buttons = 0;

	uint32 supported_switches = 0;
	status = state.transport.QueryMkbpEventMask(CrosEc::kMkbpEventSwitch,
		supported_switches);
	if (status != B_OK)
		supported_switches = 0;

	state.input_state.SetSupportedMasks(supported_buttons, supported_switches);
	dprintf("cros_ec_keyboard: supported buttons=0x%08lx switches=0x%08lx\n",
		static_cast<unsigned long>(supported_buttons),
		static_cast<unsigned long>(supported_switches));

	if (state.input_state.SupportedSwitches() != 0) {
		uint32 current_switches = 0;
		status = state.transport.ReadCurrentMkbpEventState(
			CrosEc::kMkbpEventSwitch, current_switches);
		if (status == B_OK)
			state.input_state.SetCurrentState(CrosEc::kMkbpEventSwitch,
				current_switches);
	}

	atomic_set(&state.running, 1);
	state.poll_thread = spawn_kernel_thread(PollThreadEntry,
		"cros_ec keyboard poll", B_NORMAL_PRIORITY, &state);
	if (state.poll_thread < 0) {
		status = state.poll_thread;
		state.poll_thread = -1;
		atomic_set(&state.running, 0);
		return status;
	}

	if (state.input_state.SupportedSwitches() != 0) {
		PushRawUint32Event(state, CrosEc::kMkbpEventSwitch,
			state.input_state.CurrentSwitches());
	}

	status = resume_thread(state.poll_thread);
	if (status != B_OK) {
		atomic_set(&state.running, 0);
		kill_thread(state.poll_thread);
		status_t thread_result;
		while (wait_for_thread(state.poll_thread, &thread_result)
			== B_INTERRUPTED) {
		}
		state.poll_thread = -1;
		return status;
	}
	dprintf("cros_ec_keyboard: hardware started rows=%u cols=%u legacy=%u\n",
		state.rows, state.cols, state.use_legacy_matrix_command ? 1 : 0);
	return B_OK;
}


static void
StopHardware(DriverState& state)
{
	atomic_set(&state.running, 0);
	state.keyboard_changed->NotifyAll(B_CANCELED);
	state.event_changed->NotifyAll(B_CANCELED);

	if (state.poll_thread >= 0) {
		status_t thread_result = B_OK;
		while (wait_for_thread(state.poll_thread, &thread_result)
			== B_INTERRUPTED) {
		}
		state.poll_thread = -1;
	}

	ResetQueues(state);
	state.has_reader = false;
	state.has_debug_reader = false;
	state.input_state.Reset();
	state.has_mkbp_event_fifo = false;
	state.mkbp_event_version = 0;
}


static status_t
ReadKeyboardPacket(DriverState& state, KeyboardCookie& cookie, void* buffer)
{
	MutexLocker locker(state.lock);
	while (true) {
		if (cookie.closed || atomic_get(&state.running) == 0)
			return B_CANCELED;

		CrosEc::KeyStream<kKeyboardQueueCapacity>& stream = cookie.is_debugger
			? state.debugger_stream : state.keyboard_stream;
		CrosEc::KeyPacket entry;
		if (stream.Peek(entry)) {
			/* Zero padding before copying a kernel packet to userspace. */
			raw_key_info packet;
			memset(&packet, 0, sizeof(packet));
			packet.timestamp = entry.timestamp;
			packet.keycode = entry.keycode;
			packet.is_keydown = entry.pressed;
			status_t status = user_memcpy(buffer, &packet, sizeof(packet));
			if (status == B_OK)
				stream.Consume(entry);
			return status;
		}

		/* Registration and mutex release are atomic with respect to enqueue. */
		status_t status = state.keyboard_changed->Wait(&state.lock,
			B_CAN_INTERRUPT);
		if (status != B_OK)
			return status;
	}
}


static status_t
ReadRawEvent(DriverState& state, const KeyboardCookie& cookie,
	WaitForEventRequest& request, void* buffer)
{
	bigtime_t deadline = system_time()
		+ static_cast<bigtime_t>(request.timeout_ms) * 1000;
	MutexLocker locker(state.lock);
	while (true) {
		if (cookie.closed || atomic_get(&state.running) == 0)
			return B_CANCELED;
		if (state.event_indices.count != 0) {
			request.event = state.event_queue[state.event_indices.read_index];
			status_t status = user_memcpy(buffer, &request, sizeof(request));
			if (status == B_OK)
				PopQueueEntry(state.event_queue, state.event_indices, request.event);
			return status;
		}
		uint32 flags = B_CAN_INTERRUPT;
		if (request.timeout_ms != 0)
			flags |= B_ABSOLUTE_TIMEOUT;
		status_t status = state.event_changed->Wait(&state.lock, flags, deadline);
		if (status != B_OK)
			return status;
	}
}


/* ------------------------------------------------------------------------- */
/* Device hooks                                                              */
/* ------------------------------------------------------------------------- */

static status_t
cros_ec_keyboard_open(const char* name, uint32 flags, void** _cookie)
{
	(void)flags;

	if (name == NULL || _cookie == NULL)
		return B_BAD_VALUE;

	if (strcmp(name, sPublishedDevices[0]) != 0)
		return B_ENTRY_NOT_FOUND;

	KeyboardCookie* cookie = static_cast<KeyboardCookie*>(
		malloc(sizeof(KeyboardCookie)));
	if (cookie == NULL)
		return B_NO_MEMORY;

	cookie->is_reader = false;
	cookie->is_debugger = false;
	cookie->closed = false;

	MutexLocker lifecycle(sLifecycleLock);
	if (sDriverState.open_count == INT32_MAX) {
		free(cookie);
		return B_BUSY;
	}

#if HAIKU_CROS_EC_START_HARDWARE_ON_OPEN
	if (sDriverState.open_count == 0) {
		status_t status = StartHardware(sDriverState);
		if (status != B_OK) {
			free(cookie);
			return status;
		}
	}
#endif

	sDriverState.open_count++;
	*_cookie = cookie;
	return B_OK;
}


static status_t
cros_ec_keyboard_close(void* _cookie)
{
	KeyboardCookie* cookie = static_cast<KeyboardCookie*>(_cookie);
	if (cookie == nullptr)
		return B_BAD_VALUE;
	MutexLocker locker(sDriverState.lock);
	if (cookie->closed)
		return B_OK;
	cookie->closed = true;
	if (cookie->is_reader)
		sDriverState.has_reader = false;
	if (cookie->is_debugger)
		sDriverState.has_debug_reader = false;
	sDriverState.keyboard_changed->NotifyAll();
	sDriverState.event_changed->NotifyAll();

	return B_OK;
}


static status_t
cros_ec_keyboard_free(void* _cookie)
{
	MutexLocker lifecycle(sLifecycleLock);
	free(_cookie);
	if (sDriverState.open_count > 0 && --sDriverState.open_count == 0)
		StopHardware(sDriverState);
	return B_OK;
}


static status_t
cros_ec_keyboard_control(void* _cookie, uint32 op, void* buffer, size_t length)
{
	KeyboardCookie* cookie = static_cast<KeyboardCookie*>(_cookie);
	if (cookie == nullptr)
		return B_BAD_VALUE;
	{
		MutexLocker locker(sDriverState.lock);
		if (cookie->closed)
			return B_CANCELED;
	}

	switch (op) {
		case KB_READ:
		{
			if (atomic_get(&sDriverState.running) == 0)
				return B_NOT_ALLOWED;

			if (buffer == nullptr || length < sizeof(raw_key_info))
				return B_BAD_VALUE;

			{
				MutexLocker locker(sDriverState.lock);
				if (cookie->closed)
					return B_CANCELED;
				if (!sDriverState.has_reader && !cookie->is_debugger) {
					cookie->is_reader = true;
					sDriverState.has_reader = true;
					sDriverState.keyboard_stream.ResetReader();
				} else if (!cookie->is_debugger && !cookie->is_reader)
					return B_BUSY;
			}
			return ReadKeyboardPacket(sDriverState, *cookie, buffer);
		}

		case KB_GET_KEYBOARD_ID:
			if (length < sizeof(sDriverState.keyboard_id))
				return B_BAD_VALUE;

			return user_memcpy(buffer, &sDriverState.keyboard_id,
				sizeof(sDriverState.keyboard_id));

		case KB_SET_LEDS:
			return B_NOT_SUPPORTED;

		case KB_SET_KEY_REPEAT_RATE:
		case KB_SET_KEY_REPEAT_DELAY:
		case KB_SET_KEY_REPEATING:
		case KB_SET_KEY_NONREPEATING:
		case KB_SET_CONTROL_ALT_DEL_TIMEOUT:
		case KB_CANCEL_CONTROL_ALT_DEL:
		case KB_DELAY_CONTROL_ALT_DEL:
			/* No false success for controls this diagnostic driver cannot apply. */
			return B_NOT_SUPPORTED;

		case KB_GET_KEY_REPEAT_RATE:
			if (length < sizeof(sDriverState.repeat_rate))
				return B_BAD_VALUE;

			return user_memcpy(buffer, &sDriverState.repeat_rate,
				sizeof(sDriverState.repeat_rate));

		case KB_GET_KEY_REPEAT_DELAY:
			if (length < sizeof(sDriverState.repeat_delay))
				return B_BAD_VALUE;

			return user_memcpy(buffer, &sDriverState.repeat_delay,
				sizeof(sDriverState.repeat_delay));

		case KB_SET_DEBUG_READER:
		{
			MutexLocker locker(sDriverState.lock);
			if (cookie->closed)
				return B_CANCELED;
			if (cookie->is_debugger)
				return B_OK;
			if (cookie->is_reader)
				return B_BUSY;
			if (sDriverState.has_debug_reader)
				return B_BUSY;

			cookie->is_debugger = true;
			sDriverState.has_debug_reader = true;
			sDriverState.debugger_stream.ResetReader();
			return B_OK;
		}

		case kIoctlGetMatrixInfo:
		{
			if (length < sizeof(MatrixInfo))
				return B_BAD_VALUE;

			MatrixInfo info;
			info.rows = sDriverState.rows;
			info.cols = sDriverState.cols;
			info.reserved[0] = 0;
			info.reserved[1] = 0;
			return user_memcpy(buffer, &info, sizeof(info));
		}

		case kIoctlGetDeviceInfo:
		{
			if (length < sizeof(DeviceInfo))
				return B_BAD_VALUE;

			DeviceInfo info;
			memset(&info, 0, sizeof(info));

			{
				MutexLocker locker(sDriverState.lock);

				info.rows = sDriverState.rows;
				info.cols = sDriverState.cols;
				info.supported_buttons =
					sDriverState.input_state.SupportedButtons();
				info.supported_switches =
					sDriverState.input_state.SupportedSwitches();
				info.current_buttons =
					sDriverState.input_state.CurrentButtons();
				info.current_switches =
					sDriverState.input_state.CurrentSwitches();
				info.mkbp_event_version = sDriverState.mkbp_event_version;
				info.has_mkbp_event_fifo = sDriverState.has_mkbp_event_fifo
					? 1 : 0;
			}

			if (info.rows != 0 && info.cols != 0)
				info.feature_flags |= kDeviceFeatureKeyboardMatrix;

			if (info.supported_buttons != 0)
				info.feature_flags |= kDeviceFeatureButtons;

			if (info.supported_switches != 0)
				info.feature_flags |= kDeviceFeatureSwitches;

			if (info.has_mkbp_event_fifo != 0)
				info.feature_flags |= kDeviceFeatureMkbpEventFifo;

			return user_memcpy(buffer, &info, sizeof(info));
		}

		case kIoctlWaitForEvent:
		{
			if (atomic_get(&sDriverState.running) == 0)
				return B_NOT_ALLOWED;

			if (length < sizeof(WaitForEventRequest))
				return B_BAD_VALUE;

			WaitForEventRequest request;
			if (user_memcpy(&request, buffer, sizeof(request)) != B_OK)
				return B_BAD_ADDRESS;

			return ReadRawEvent(sDriverState, *cookie, request, buffer);
		}

		case kIoctlRunCommand:
		{
#if !HAIKU_CROS_EC_ALLOW_HOST_COMMAND_IOCTL
			return B_NOT_ALLOWED;
#else

			if (length < sizeof(RunCommandRequest))
				return B_BAD_VALUE;

			RunCommandRequest request;
			if (user_memcpy(&request, buffer, sizeof(request)) != B_OK)
				return B_BAD_ADDRESS;

			if (request.out_size > sizeof(request.data)
				|| request.in_size > sizeof(request.data)) {
				return B_BAD_VALUE;
			}

			/*
			    EC_CMD_HELLO is a legacy discovery command in Linux's
			    protocol 2 fallback path. It reset the ASUS C202S during
			    bring-up, so keep this manual ioctl from issuing it.
			*/
			if (request.command == CrosEc::kCmdHello) {
				dprintf("cros_ec_keyboard: refusing EC_CMD_HELLO "
					"through bring-up ioctl\n");
				return B_NOT_ALLOWED;
			}

			if (!SafeHostCommandIoctl(request)) {
				dprintf("cros_ec_keyboard: refusing unsafe host command "
					"0x%04x through bring-up ioctl\n", request.command);
				return B_NOT_ALLOWED;
			}

			size_t actual_in_size = 0;
			uint16_t result = CrosEc::kResultError;
			status_t status = sDriverState.transport.Command(request.command,
				request.version, request.data, request.out_size, request.data,
				request.in_size, actual_in_size, result);
			request.result = result;
			request.in_size = static_cast<uint32>(actual_in_size);
			if (status != B_OK && status != B_BUFFER_OVERFLOW)
				return status;

			return user_memcpy(buffer, &request, sizeof(request));
#endif
		}

		case kIoctlReadMemmap:
		{
			if (length < sizeof(ReadMemmapRequest))
				return B_BAD_VALUE;

			ReadMemmapRequest request;
			if (user_memcpy(&request, buffer, sizeof(request)) != B_OK)
				return B_BAD_ADDRESS;

			if (request.size > sizeof(request.data)
				|| request.offset > CrosEc::kEcMemmapBytes
				|| request.size > CrosEc::kEcMemmapBytes
					- request.offset) {
				return B_BAD_VALUE;
			}

			status_t status = sDriverState.transport.Probe();
			if (status != B_OK)
				return status;

			status = sDriverState.transport.ReadMemmap(
				static_cast<uint8>(request.offset), request.data,
				request.size);
			if (status != B_OK)
				return status;

			return user_memcpy(buffer, &request, sizeof(request));
		}

		default:
			return B_DEV_INVALID_IOCTL;
	}
}


static status_t
cros_ec_keyboard_read(void* _cookie, off_t position, void* buffer, size_t* bytes)
{
	(void)_cookie;
	(void)position;
	(void)buffer;

	if (bytes != NULL)
		*bytes = 0;

	return B_NOT_ALLOWED;
}


static status_t
cros_ec_keyboard_write(void* _cookie, off_t position, const void* buffer,
	size_t* bytes)
{
	(void)_cookie;
	(void)position;
	(void)buffer;

	if (bytes != NULL)
		*bytes = 0;

	return B_NOT_ALLOWED;
}


device_hooks sDeviceHooks = {
	cros_ec_keyboard_open,
	cros_ec_keyboard_close,
	cros_ec_keyboard_free,
	cros_ec_keyboard_control,
	cros_ec_keyboard_read,
	cros_ec_keyboard_write,
	nullptr,
	nullptr,
	nullptr,
	nullptr
};

} /* anonymous namespace */


/* ------------------------------------------------------------------------- */
/* Haiku driver exports                                                      */
/* ------------------------------------------------------------------------- */

int32 api_version = B_CUR_DRIVER_API_VERSION;


status_t
init_hardware(void)
{
	if (HAIKU_CROS_EC_START_HARDWARE_ON_OPEN != 0
		&& HAIKU_CROS_EC_ALLOW_SYNTHETIC_KEYMAP == 0) {
		return B_NOT_SUPPORTED;
	}
	CrosEcLpcTransport transport = {};
	return transport.Probe();
}


status_t
init_driver(void)
{
	/* Construct kernel C++ objects explicitly; no module static constructors. */
	sDriverState.keyboard_changed = new(std::nothrow) ConditionVariable;
	if (sDriverState.keyboard_changed == nullptr)
		return B_NO_MEMORY;
	sDriverState.event_changed = new(std::nothrow) ConditionVariable;
	if (sDriverState.event_changed == nullptr) {
		delete sDriverState.keyboard_changed;
		sDriverState.keyboard_changed = nullptr;
		return B_NO_MEMORY;
	}
	sDriverState.keyboard_changed->Init(&sDriverState.keyboard_stream,
		"cros_ec keyboard stream");
	sDriverState.event_changed->Init(&sDriverState.event_queue,
		"cros_ec raw events");
	sDriverState.transport.Reset();
	sDriverState.decoder.Clear();
	sDriverState.input_state.Reset();
	sDriverState.has_mkbp_event_fifo = false;
	sDriverState.mkbp_event_version = 0;
	sDriverState.keyboard_id = 0;
	sDriverState.repeat_rate = 350;
	sDriverState.repeat_delay = 300000;
	ResetQueues(sDriverState);
	sDriverState.initialized = true;
	return B_OK;
}


void
uninit_driver(void)
{
	if (sDriverState.poll_thread >= 0)
		StopHardware(sDriverState);

	delete sDriverState.event_changed;
	delete sDriverState.keyboard_changed;
	sDriverState.event_changed = nullptr;
	sDriverState.keyboard_changed = nullptr;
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

/* end of CrosEcKeyboardDriver.cpp */
