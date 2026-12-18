/*
 * Project: Haiku Terra Input
 * File: InstallInputSetTests.js
 * Purpose: Exercise the input-set installer in disposable host directories.
 * Responsibilities: Check dry runs, backups, stale-input refusal and rollback.
 * This file does not load driver bytes, contact Haiku or test kernel behavior.
 */

'use strict';

const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const crypto = require('node:crypto');
const assert = require('node:assert/strict');
const childProcess = require('node:child_process');
const bash = process.argv[2] || 'bash';
const installer = fs.readFileSync(path.join(__dirname,
	'../scripts/install_haiku_input_set.sh'), 'utf8');
const temporary = fs.mkdtempSync(path.join(os.tmpdir(), 'TerraInputSet-'));
const posix = file => file.replace(/\\/g, '/');
const hash = data => crypto.createHash('sha256').update(data).digest('hex');
const names = ['ps2', 'pch_i2c', 'i2c_elan', 'mouse'];
const oldHashes = [
	'ef06b48ee034c70e6b1c448bd9ab1a35d9760bc192911aac220879e721976700',
	'ce4865aa8f322152b1a5d43614ca625426fb63894bef458728835041b70076ca',
	'56c9790da505fbbfd6bddd856d253f50e1c237a6ac9627f3c6510b5aac3afd0d',
	'62e4f6f000ce42551225a9dc389a3a1ac38963076b23600de1a90404982a2d05'
];
const relativeTargets = [
	'home/config/non-packaged/add-ons/kernel/bus_managers/ps2',
	'home/config/non-packaged/add-ons/kernel/busses/i2c/pch_i2c',
	'home/config/non-packaged/add-ons/kernel/drivers/input/i2c_elan',
	'system/non-packaged/add-ons/input_server/devices/mouse'
];
const revision = 'c7bb70de354d1d816785909391e86b349ae5a3b6';

function write(file, data)
{
	fs.mkdirSync(path.dirname(file), {recursive: true});
	fs.writeFileSync(file, data);
}

function fixture(name)
{
	const root = path.join(temporary, name);
	const boot = path.join(root, 'boot');
	assert.doesNotMatch(boot, /[\s']/);
	const stage = path.join(boot, 'home/terra_input_beta6_20260912');
	const keyboard = path.join(stage, 'keyboard/out/native-beta6');
	const touchpad = path.join(stage, 'touchpad/out/native-beta6');
	const targets = relativeTargets.map(file => path.join(boot, file));
	const old = names.map(name => Buffer.from('old-' + name));
	const data = Buffer.alloc(80);
	Buffer.from('7f454c46020101', 'hex').copy(data);
	Buffer.from('03003e00', 'hex').copy(data, 16);
	for (let index = 0; index < targets.length; index++)
		write(targets[index], old[index]);
	write(path.join(keyboard, 'ps2_terra_keyboard_polling'), data);
	for (const name of names.slice(1))
		write(path.join(touchpad, name), data);
	write(path.join(touchpad, 'HAIKU_REVISION'), revision + '\n');
	write(path.join(stage, 'touchpad/patches/haiku-terra-touchpad.patch'), 'test patch\n');
	write(path.join(touchpad, 'PATCH_SHA256'), hash('test patch\n') + '\n');
	write(path.join(touchpad, 'SHA256SUMS'), names.slice(1)
		.map(name => hash(data) + '  ' + name).join('\n') + '\n');
	// Receipt validation has its own existing suite. Isolate the set transaction.
	write(path.join(stage, 'keyboard/scripts/install_haiku_ps2_bus_manager.sh'), 'exit 0\n');
	const mocks = `
hostname() { echo haiku64-fbc; }
uname() { case "$1" in -r) echo 'R1~beta6';; -m) echo x86_64;; *) return 1;; esac; }
df() { printf 'Device: /dev/disk/mmc/0/2\\nFile System: bfs\\n'; }
sync() { :; }
mv() {
    if [[ $3 == *-install.* || $3 == *-restore.* ]]; then
        [[ $3 == */input-backup/.* ]] || return 1
    fi
    if [[ \${TEST_FAIL_RENAME:-0} == 1 && $3 == *-install.* && $4 == */mouse ]]; then
        return 1
    fi
    command mv "$@"
}
`;
	let source = installer.replaceAll('/boot', posix(boot));
	for (let index = 0; index < names.length; index++)
		source = source.replace(oldHashes[index], hash(old[index]));
	source = source.replace('umask 077', 'umask 077\n' + mocks);
	const script = path.join(root, 'installer.sh');
	write(script, source);
	return {script, stage, touchpad, targets, old, data};
}

function run(test, args = [], environment = {})
{
	const result = childProcess.spawnSync(bash, [posix(test.script), ...args], {
		encoding: 'utf8', timeout: 60000,
		env: {...process.env, ...environment}
	});
	if (result.error)
		throw result.error;
	return result;
}

function unchanged(test)
{
	for (let index = 0; index < names.length; index++)
		assert.deepEqual(fs.readFileSync(test.targets[index]), test.old[index]);
}

try {
	const dry = fixture('dry');
	const dryResult = run(dry, ['--dry-run']);
	assert.equal(dryResult.status, 0, dryResult.stdout + dryResult.stderr);
	unchanged(dry);
	assert.equal(fs.existsSync(path.join(dry.stage, 'input-backup')), false);
	console.log('PASS: dry run preserves all four overrides');

	const success = fixture('success');
	const result = run(success);
	assert.equal(result.status, 0, result.stdout + result.stderr);
	for (let index = 0; index < names.length; index++) {
		assert.deepEqual(fs.readFileSync(success.targets[index]), success.data);
		assert.deepEqual(fs.readFileSync(path.join(success.stage, 'input-backup', names[index])),
			success.old[index]);
	}
	console.log('PASS: full set installed with exact backups');

	const stale = fixture('stale');
	fs.appendFileSync(path.join(stale.touchpad, 'mouse'), 'changed');
	assert.notEqual(run(stale).status, 0);
	unchanged(stale);
	assert.equal(fs.existsSync(path.join(stale.stage, 'input-backup')), false);
	console.log('PASS: changed artifact refused before live writes');

	const rollback = fixture('rollback');
	assert.notEqual(run(rollback, [], {TEST_FAIL_RENAME: '1'}).status, 0);
	unchanged(rollback);
	console.log('PASS: fourth rename failure restores the entire original set');
} finally {
	fs.rmSync(temporary, {recursive: true, force: true});
}

/* end of InstallInputSetTests.js */
