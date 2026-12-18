/*
 * Project: Haiku Terra PS/2 hardening
 * File: PS2PollingTests.cpp
 * Purpose: Exercise actual patched PS/2 functions using controlled faults.
 * Responsibilities: Check command replies, unrelated input, deadlines,
 * receive serialization and keyboard buffer lifetime.
 * This file does not claim Haiku ABI or physical Terra validation.
 */

static void
reset_test()
{
	assert(sTimers.empty());
	sNow = 0;
	sBytes.clear();
	sWrites.clear();
	sPrefixes.clear();
	sInput.clear();
	sDevices.clear();
	sSemaphores.clear();
	sInputBusy = false;
	sBusyAfterWrites = -1;
	sContinuousInput = false;
	sContinuousStatus = PS2_STATUS_AUX_DATA;
	sFailTimer = false;
	sTimerCallbacks = 0;
	sCancelledTimers = 0;
	sReads = 0;
	sHotplug = 0;
	sWriteResponse = nullptr;
	sInputHook = nullptr;
	sIgnoreInterrupts = false;
	gSetupComplete = true;
	gActiveMultiplexingEnabled = false;
	sKeyboardOpenCount = 1;
	sFreedBuffer = false;
	for (int i = 0; i < PS2_DEVICE_COUNT; i++) {
		ps2_device[i] = ps2_dev();
		ps2_device[i].idx = i;
		ps2_device[i].flags = PS2_FLAG_ENABLED;
		ps2_device[i].result_sem = i + 1;
		ps2_device[i].handle_int = input_handler;
		sSemaphores[i + 1] = 0;
	}
	ps2_device[PS2_DEVICE_KEYB].flags |= PS2_FLAG_KEYB;
}

static status_t
command(ps2_dev* dev, uint8 cmd, uint8* result = nullptr, int count = 0,
	bigtime_t timeout = 20000)
{
	status_t status = standard_command_timeout(dev, cmd, nullptr, 0, result,
		count, timeout);
	assert(sTimers.empty());
	assert(dev->result_buf == nullptr && dev->result_buf_cnt == 0);
	assert((atomic_get(&dev->flags) & PS2_FLAG_CMD) == 0);
	return status;
}

static void
test_command_input()
{
	reset_test();
	ps2_dev* keyboard = &ps2_device[PS2_DEVICE_KEYB];
	uint8 result[2] = {};
	sWriteResponse = [](uint8) {
		sBytes = {{0, 0x1e}, {PS2_STATUS_AUX_DATA, 0x08}, {0, 0x9e},
			{0, PS2_REPLY_ACK}, {0, 0xab}, {0, 0x83}};
	};
	assert(command(keyboard, PS2_CMD_GET_DEVICE_ID, result, 2) == B_OK);
	assert(result[0] == 0xab && result[1] == 0x83);
	assert(sInput.size() == 3 && sReads == 6);
	assert(sInput[0].data == 0x1e && sInput[2].data == 0x9e);
	assert(sDevices == std::vector<int>({5, 0, 5}));
	assert(sCancelledTimers == 1);

	// A late interrupt must not retain the caller's reply buffer.
	sBytes = {{0, PS2_REPLY_ACK}, {0, 0x1e}};
	interrupt_call([] { return ps2_interrupt(nullptr); });
	interrupt_call([] { return ps2_interrupt(nullptr); });
	assert(result[0] == 0xab && result[1] == 0x83);
}

static void
test_command_protocol()
{
	reset_test();
	uint8 result[2] = {};
	ps2_dev* mouse = &ps2_device[PS2_DEVICE_MOUSE];
	sWriteResponse = [](uint8) { sBytes = {{PS2_STATUS_AUX_DATA, 3}}; };
	assert(command(mouse, PS2_CMD_GET_DEVICE_ID, result, 1) == B_OK);
	assert(result[0] == 3);
	assert(sPrefixes == std::vector<uint8>({PS2_CTRL_WRITE_AUX}));

	reset_test();
	sWriteResponse = [](uint8) {
		sBytes = {{PS2_STATUS_AUX_DATA, 0xaa}, {PS2_STATUS_AUX_DATA, 0}};
	};
	assert(command(mouse, PS2_CMD_RESEND, result, 2) == B_OK);
	assert(result[0] == 0xaa && result[1] == 0);

	for (uint8 nack : {PS2_REPLY_RESEND, PS2_REPLY_ERROR}) {
		reset_test();
		sWriteResponse = [=](uint8) { sBytes = {{PS2_STATUS_AUX_DATA, nack}}; };
		assert(command(mouse, PS2_CMD_RESET, result, 2) == B_IO_ERROR);
	}

	reset_test();
	gActiveMultiplexingEnabled = true;
	sWriteResponse = [](uint8) { sBytes = {{0xe0, PS2_REPLY_ACK}}; };
	assert(command(&ps2_device[3], PS2_CMD_ENABLE) == B_OK);
	assert(sPrefixes == std::vector<uint8>({0x93}));

	reset_test();
	uint8 leds = 3;
	sWriteResponse = [](uint8) { sBytes = {{0, PS2_REPLY_ACK}}; };
	assert(standard_command_timeout(&ps2_device[5], PS2_CMD_KEYBOARD_SET_LEDS,
		&leds, 1, nullptr, 0, 10000) == B_OK);
	assert(sWrites == std::vector<uint8>({PS2_CMD_KEYBOARD_SET_LEDS, leds}));
	assert(sTimers.empty());
}

static void
test_deadlines_and_failures()
{
	for (uint8 status : {uint8(0), uint8(PS2_STATUS_AUX_DATA)}) {
		reset_test();
		sContinuousInput = true;
		sContinuousStatus = status;
		assert(command(&ps2_device[5], PS2_CMD_ENABLE, nullptr, 0, 10500)
			== B_TIMED_OUT);
		assert(sNow == 10500 && sTimerCallbacks == 10 && sInput.size() == 10);
	}

	reset_test();
	uint8 reply = 0xa5;
	sContinuousInput = true;
	sWriteResponse = [](uint8) { sBytes = {{0, PS2_REPLY_ACK}}; };
	assert(command(&ps2_device[5], PS2_CMD_GET_DEVICE_ID, &reply, 1, 10500)
		== B_TIMED_OUT);
	assert(sNow == 10500 && reply == 0xa5);

	reset_test();
	sInputBusy = true;
	assert(command(&ps2_device[0], PS2_CMD_ENABLE) == B_TIMED_OUT);
	assert(sNow == 20000 && sWrites.empty() && sPrefixes.empty());

	reset_test();
	sInputBusy = true;
	assert(command(&ps2_device[0], PS2_CMD_ENABLE, nullptr, 0, 1000000)
		== B_TIMED_OUT);
	assert(sNow == PS2_CTRL_WAIT_TIMEOUT);

	reset_test();
	sBusyAfterWrites = 1;
	sWriteResponse = [](uint8) { sBytes = {{0, PS2_REPLY_ACK}}; };
	uint8 out = 1;
	assert(standard_command_timeout(&ps2_device[5], PS2_CMD_KEYBOARD_SET_LEDS,
		&out, 1, nullptr, 0, 10000) == B_TIMED_OUT);
	assert(sWrites.size() == 1 && sNow == 10000);
	assert(ps2_device[5].result_buf == nullptr && sTimers.empty());

	reset_test();
	sFailTimer = true;
	assert(command(&ps2_device[5], PS2_CMD_GET_DEVICE_ID, &reply, 1) == B_ERROR);
	assert(sWrites.empty() && sCancelledTimers == 0);

	reset_test();
	assert(command(&ps2_device[5], PS2_CMD_ENABLE, nullptr, 0, 0) == B_TIMED_OUT);
	assert(standard_command_timeout(nullptr, 0, nullptr, 0, nullptr, 0, 1)
		== B_BAD_VALUE);
	assert(standard_command_timeout(&ps2_device[5], 0, nullptr, -1, nullptr, 0, 1)
		== B_BAD_VALUE);
	assert(standard_command_timeout(&ps2_device[5], 0, nullptr, 1, nullptr, 0, 1)
		== B_BAD_VALUE);
	assert(standard_command_timeout(&ps2_device[5], 0, nullptr, 0, nullptr, 1, 1)
		== B_BAD_VALUE);
	assert(sWrites.empty() && sTimers.empty());

	reset_test();
	sNow = 100000;
	sWriteResponse = [](uint8) { sBytes = {{0, PS2_REPLY_ACK}}; };
	assert(command(&ps2_device[5], PS2_CMD_ENABLE, nullptr, 0, B_INFINITE_TIMEOUT)
		== B_OK);
}

static void
test_keyboard_gating()
{
	reset_test();
	sBytes = {{PS2_STATUS_AUX_DATA, 0x08}, {0, 0x1e}};
	assert(interrupt_call([] { return ps2_keyboard_timer(nullptr); })
		== B_UNHANDLED_INTERRUPT);
	assert(sReads == 0);
	assert(interrupt_call([] { return ps2_command_timer(nullptr); })
		== B_INVOKE_SCHEDULER);
	assert(sReads == 1);
	gSetupComplete = false;
	interrupt_call([] { return ps2_keyboard_timer(nullptr); });
	assert(sReads == 1);
	gSetupComplete = true;
	ps2_device[5].flags &= ~PS2_FLAG_ENABLED;
	interrupt_call([] { return ps2_keyboard_timer(nullptr); });
	assert(sReads == 1);
	ps2_device[5].flags |= PS2_FLAG_ENABLED;
	assert(interrupt_call([] { return ps2_keyboard_timer(nullptr); })
		== B_INVOKE_SCHEDULER);
	assert(sReads == 2);

	assert(add_timer(&sKeyboardTimer, ps2_keyboard_timer, 1000, B_PERIODIC_TIMER)
		== B_OK);
	sKeyboardTimerInstalled = true;
	ps2_stop_keyboard_timer();
	ps2_stop_keyboard_timer();
	assert(sTimers.empty() && sCancelledTimers == 1);
}

static void
test_parallel_receive()
{
	reset_test();
	for (int i = 0; i < 1000; i++)
		sBytes.push_back({0, static_cast<uint8>(1 + i % 100)});
	std::thread irq([] {
		for (int i = 0; i < 1000; i++)
			interrupt_call([] { return ps2_interrupt(nullptr); });
	});
	std::thread polling([] {
		for (int i = 0; i < 1000; i++)
			interrupt_call([] { return ps2_keyboard_timer(nullptr); });
	});
	irq.join();
	polling.join();
	assert(sReads == 1000 && sInput.size() == 1000 && sBytes.empty());
	for (int i = 0; i < 1000; i++)
		assert(sInput[i].data == 1 + i % 100);
}

static void
test_drain(bool closing)
{
	reset_test();
	sBytes = {{0, 0x1e}, {0, 0x9e}};
	std::mutex gateLock;
	std::condition_variable gate;
	bool entered = false;
	bool release = false;
	std::atomic<bool> started(false);
	std::atomic<bool> finished(false);
	sInputHook = [&] {
		std::unique_lock<std::mutex> lock(gateLock);
		entered = true;
		gate.notify_all();
		gate.wait(lock, [&] { return release; });
		assert(!sFreedBuffer);
	};
	std::thread irq([] { interrupt_call([] { return ps2_interrupt(nullptr); }); });
	{
		std::unique_lock<std::mutex> lock(gateLock);
		gate.wait(lock, [&] { return entered; });
	}
	std::thread owner([&] {
		started = true;
		if (closing) {
			keyboard_cookie cookie = {true, false};
			keyboard_close(&cookie);
		} else {
			MutexLocker controller(gControllerLock);
			ps2_ignore_interrupts(true);
		}
		finished = true;
	});
	while (!started)
		std::this_thread::yield();
	std::this_thread::sleep_for(std::chrono::milliseconds(20));
	assert(!finished && !sFreedBuffer);
	{
		std::lock_guard<std::mutex> lock(gateLock);
		release = true;
	}
	gate.notify_all();
	irq.join();
	owner.join();
	sInputHook = nullptr;
	assert(finished);
	if (closing) {
		assert(sFreedBuffer && sKeyboardOpenCount == 0);
		interrupt_call([] { return ps2_interrupt(nullptr); });
		assert(sInput.size() == 1);
	} else {
		interrupt_call([] { return ps2_interrupt(nullptr); });
		assert(sReads == 1);
		{
			MutexLocker controller(gControllerLock);
			ps2_ignore_interrupts(false);
		}
		interrupt_call([] { return ps2_interrupt(nullptr); });
		assert(sReads == 2 && sInput.size() == 2);
	}
}

int
main()
{
	test_command_input();
	test_command_protocol();
	test_deadlines_and_failures();
	test_keyboard_gating();
	test_parallel_receive();
	test_drain(false);
	test_drain(true);
	std::puts("PASS: PS2 command, input, deadline, IRQ/timer and close regressions");
	return 0;
}

/* end of PS2PollingTests.cpp */
