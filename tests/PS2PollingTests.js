/*
 * Project: Haiku Terra PS/2 hardening
 * File: PS2PollingTests.js
 * Purpose: Compile actual patched receive and command routines on a host.
 * Responsibilities: Extract unmodified functions, build an isolated fixture,
 * and run the concurrency and controller-fault tests.
 * This file does not edit the supplied source tree or access PS/2 hardware.
 */

'use strict';

const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const childProcess = require('node:child_process');

const sourceRoot = process.argv[2];
const compiler = process.argv[3] || 'g++';
if (!sourceRoot) {
	throw new Error('Usage: node PS2PollingTests.js <patched-haiku-root> [g++]');
}

const sourceDirectory = path.join(sourceRoot,
	'src/add-ons/kernel/bus_managers/ps2');
const read = name => fs.readFileSync(path.join(sourceDirectory, name), 'utf8')
	.replace(/\r\n/g, '\n');
const common = read('ps2_common.cpp');
const device = read('ps2_dev.cpp');
const keyboard = read('ps2_keyboard.cpp');

function extract(source, name)
{
	// These C++ files use unindented top-level closing braces. Fail closed if
	// the expected function layout changes; never substitute a test copy.
	const signature = source.indexOf('\n' + name + '(');
	if (signature < 0)
		throw new Error('Missing patched function: ' + name);
	let start = source.lastIndexOf('\n', signature - 1) + 1;
	const end = source.indexOf('\n}\n', signature);
	if (end < 0)
		throw new Error('Missing function end: ' + name);
	return source.slice(start, end + 3);
}

const functions = [
	...['ps2_read_ctrl', 'ps2_read_data', 'ps2_write_ctrl', 'ps2_write_data',
		'ps2_ignore_interrupts', 'ps2_flush', 'ps2_receive_byte', 'ps2_interrupt',
		'ps2_command_timer', 'ps2_keyboard_timer', 'ps2_stop_keyboard_timer']
		.map(name => extract(common, name)),
	...['ps2_dev_handle_int', 'ps2_dev_wait_write', 'standard_command_timeout']
		.map(name => extract(device, name)),
	extract(keyboard, 'keyboard_close')
];

const temporary = fs.mkdtempSync(path.join(os.tmpdir(), 'HaikuPS2Tests-'));
const fixture = path.join(temporary, 'PS2Fixture.cpp');
const executable = path.join(temporary,
	process.platform === 'win32' ? 'PS2PollingTests.exe' : 'PS2PollingTests');
const include = name => '#include ' + JSON.stringify(
	path.join(__dirname, name).replace(/\\/g, '/')) + '\n';

try {
	// Only generated test artifacts are written, inside our temporary folder.
	fs.writeFileSync(fixture, include('PS2TestSupport.h') + functions.join('\n\n')
		+ '\n' + include('PS2PollingTests.cpp'));
	const result = childProcess.spawnSync(compiler, ['-std=c++17', '-pthread',
		'-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter', '-Wno-unused-function',
		'-I' + sourceDirectory, fixture, '-o', executable], {stdio: 'inherit'});
	if (result.error)
		throw result.error;
	if (result.status !== 0)
		throw new Error('Host compilation failed: ' + result.status);
	const tests = childProcess.spawnSync(executable, [], {stdio: 'inherit'});
	if (tests.error)
		throw tests.error;
	if (tests.status !== 0)
		throw new Error('PS/2 tests failed: ' + tests.status);
} finally {
	fs.rmSync(temporary, {recursive: true, force: true});
}

/* end of PS2PollingTests.js */
