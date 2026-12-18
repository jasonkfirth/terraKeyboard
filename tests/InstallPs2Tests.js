/*
 * Project: Haiku Terra PS/2 hardening
 * File: InstallPs2Tests.js
 * Purpose: Check installer refusal and rollback behavior without touching Haiku.
 * Responsibilities: Run the real installer in an isolated destination with
 * a simulated uname, validating receipts, dry runs and replacement backups.
 * This file does not install a kernel module or access the real override path.
 */

'use strict';

const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const crypto = require('node:crypto');
const childProcess = require('node:child_process');
const assert = require('node:assert/strict');

const bash = process.argv[2] || 'bash';
const source = fs.readFileSync(path.join(__dirname,
	'../scripts/install_haiku_ps2_bus_manager.sh'), 'utf8');
const originalTarget = 'PS2_TARGET_DIR="/boot/home/config/non-packaged/add-ons/kernel/bus_managers"';
assert.equal(source.split(originalTarget).length, 2, 'Installer target changed');
const temporary = fs.mkdtempSync(path.join(os.tmpdir(), 'Haiku PS2 installer '));
const shellPath = value => value.replace(/\\/g, '/');
const shellQuote = value => "'" + shellPath(value).replace(/'/g, "'\\''") + "'";
const hash = value => crypto.createHash('sha256').update(value).digest('hex');
const revision = 'c7bb70de354d1d816785909391e86b349ae5a3b6';
const repoRoot = path.resolve(__dirname, '..');
const patchHash = name => hash(fs.readFileSync(path.join(repoRoot, 'patches/haiku', name)));
let passed = 0;

function receipt(data)
{
	return [
		'format=haiku-ps2-build-info-v1', 'artifact_sha256=' + hash(data),
		'target_arch=x86_64', 'build_machine=x86_64',
		'build_kernel_release=1', 'build_kernel_version=Beta6-test',
		'patch_base_commit=' + revision, 'source_commit=' + revision,
		'command_patch_sha256=' + patchHash('ps2_polling_command_wait.patch'),
		'keyboard_patch_sha256=' + patchHash('ps2_keyboard_polling_fallback.patch')
	].join('\n') + '\n';
}

function fixture(name)
{
	const root = path.join(temporary, name);
	fs.mkdirSync(root);
	const target = path.join(root, 'override');
	const artifact = path.join(root, 'ps2 module');
	// Only the ELF header is simulated. No test ever loads these bytes.
	const data = Buffer.alloc(64);
	Buffer.from('7f454c46020101', 'hex').copy(data);
	Buffer.from('03003e00', 'hex').copy(data, 16);
	fs.writeFileSync(artifact, data);
	fs.writeFileSync(artifact + '.build-info', receipt(data));
	const script = path.join(root, 'installer.sh');
	// Change only the fixed destination. The production parsing, validation,
	// backup and rename functions run unchanged; uname is a test shell function.
	const uname = '\nuname() { case "$1" in -s) printf "%s\\n" "${TEST_SYSTEM:-Haiku}";; '
		+ '-m) echo x86_64;; -r) echo 1;; -v) echo Beta6-test;; *) return 1;; esac; }\n';
	fs.writeFileSync(script, source.replace(originalTarget,
		'PS2_TARGET_DIR=' + shellQuote(target)).replace('main "$@"', uname
			+ 'REPO_ROOT=' + shellQuote(repoRoot) + '\nmain "$@"'));
	return {root, target, artifact, data, script};
}

function run(test, args = [], extraEnvironment = {})
{
	const result = childProcess.spawnSync(bash, [shellPath(test.script), ...args], {
		encoding: 'utf8', timeout: 30000,
		env: {...process.env, PS2_SOURCE: shellPath(test.artifact), ...extraEnvironment}
	});
	if (result.error)
		throw result.error;
	return result;
}

function check(name, callback)
{
	callback(fixture(name));
	passed++;
	process.stdout.write('[PASS] ' + name + '\n');
}

function refused(test, result, expected)
{
	assert.notEqual(result.status, 0, result.stdout);
	assert.match(result.stderr, expected);
	assert.equal(fs.existsSync(test.target), false, 'Refusal changed destination');
}

try {
	check('non-Haiku refused', test => {
		refused(test, run(test, [], {TEST_SYSTEM: 'Linux'}), /must be run on.*Haiku/);
	});
	check('missing receipt refused', test => {
		fs.unlinkSync(test.artifact + '.build-info');
		refused(test, run(test), /Missing build receipt/);
	});
	check('changed artifact refused', test => {
		fs.appendFileSync(test.artifact, 'tampered');
		refused(test, run(test), /hash does not match/);
	});
	check('wrong source refused', test => {
		fs.writeFileSync(test.artifact + '.build-info', receipt(test.data)
			.replace('source_commit=' + revision, 'source_commit=unknown'));
		refused(test, run(test), /pinned Beta 6/);
	});
	check('wrong kernel refused', test => {
		fs.writeFileSync(test.artifact + '.build-info', receipt(test.data)
			.replace('build_kernel_version=Beta6-test', 'build_kernel_version=nightly'));
		refused(test, run(test), /running kernel differ/);
	});
	check('duplicate field refused', test => {
		fs.appendFileSync(test.artifact + '.build-info', 'format=haiku-ps2-build-info-v1\n');
		refused(test, run(test), /Unrecognized build receipt/);
	});
	check('relocatable object refused', test => {
		const object = Buffer.from(test.data);
		object[16] = 1;
		fs.writeFileSync(test.artifact, object);
		fs.writeFileSync(test.artifact + '.build-info', receipt(object));
		refused(test, run(test), /not a linked x86_64 ELF module/);
	});
	check('old patches refused', test => {
		fs.writeFileSync(test.artifact + '.build-info', receipt(test.data)
			.replace(/command_patch_sha256=[a-f0-9]+/, 'command_patch_sha256=' + '0'.repeat(64)));
		refused(test, run(test), /different PS\/2 patches/);
	});
	check('dry run leaves destination absent', test => {
		const result = run(test, ['--dry-run']);
		assert.equal(result.status, 0, result.stderr);
		assert.match(result.stdout, /dry run made no changes/);
		assert.equal(fs.existsSync(test.target), false);
	});
	check('fresh install', test => {
		const result = run(test);
		assert.equal(result.status, 0, result.stderr);
		assert.deepEqual(fs.readFileSync(path.join(test.target, 'ps2')), test.data);
		assert.deepEqual(fs.readdirSync(test.target), ['ps2']);
	});
	check('replacement preserves unique backups', test => {
		fs.mkdirSync(test.target);
		fs.writeFileSync(path.join(test.target, 'ps2'), 'original override');
		assert.equal(run(test).status, 0);
		let backups = fs.readdirSync(test.target).filter(name => name.startsWith('ps2.backup-'));
		assert.equal(backups.length, 1);
		assert.equal(fs.readFileSync(path.join(test.target, backups[0], 'ps2'), 'utf8'),
			'original override');
		assert.equal(run(test).status, 0);
		backups = fs.readdirSync(test.target).filter(name => name.startsWith('ps2.backup-'));
		assert.equal(backups.length, 2);
		assert.deepEqual(fs.readFileSync(path.join(test.target, 'ps2')), test.data);
		assert.equal(fs.readdirSync(test.target).some(name => name.startsWith('.ps2-install.')), false);
	});
	check('directory target refused', test => {
		fs.mkdirSync(path.join(test.target, 'ps2'), {recursive: true});
		const result = run(test);
		assert.notEqual(result.status, 0);
		assert.match(result.stderr, /Override path is a directory/);
		assert.deepEqual(fs.readdirSync(test.target), ['ps2']);
	});
	process.stdout.write(passed + ' installer tests passed\n');
} finally {
	// Only the unique test directory created above is removed.
	fs.rmSync(temporary, {recursive: true, force: true});
}

/* end of InstallPs2Tests.js */
