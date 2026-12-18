/*
 * Project: Haiku Terra PS/2 hardening
 * File: PS2BuildChecks.js
 * Purpose: Check patch selection and receipts without running a native build.
 * Responsibilities: Exercise pristine, legacy, already-patched and conflicting
 * trees in disposable directories, including the builder's receipt hashes.
 * This file does not edit supplied trees, invoke jam or access hardware.
 */

'use strict';

const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const crypto = require('node:crypto');
const childProcess = require('node:child_process');

const [clean, legacy, final, bash = 'bash'] = process.argv.slice(2);
if (!clean || !legacy || !final)
	throw new Error('Usage: node PS2BuildChecks.js <clean> <legacy> <final> [bash]');
const root = path.resolve(__dirname, '..');
const relative = 'src/add-ons/kernel/bus_managers/ps2';
const names = ['ps2_common.cpp', 'ps2_common.h', 'ps2_dev.cpp', 'ps2_keyboard.cpp'];
const temporary = fs.mkdtempSync(path.join(os.tmpdir(), 'HaikuPS2BuildTests-'));
const hash = content => crypto.createHash('sha256').update(content).digest('hex');
const posix = file => file.replace(/\\/g, '/');

try {
	const builder = fs.readFileSync(path.join(root, 'scripts/build_haiku_ps2_bus_manager.sh'), 'utf8');
	const harness = path.join(temporary, 'PS2Builder.sh');
	fs.writeFileSync(harness, builder.replace(/^main "\$@"$/m,
		'apply_ps2_patches\nwrite_build_info "${PS2_TEST_ARTIFACT}"'));
	for (const [label, source] of [['clean', clean], ['legacy', legacy], ['final', final],
		['conflict', clean]]) {
		const target = path.join(temporary, label);
		fs.mkdirSync(path.join(target, relative), {recursive: true});
		for (const name of names) {
			fs.copyFileSync(path.join(source, relative, name), path.join(target, relative, name));
		}
		if (label === 'conflict') {
			const file = path.join(target, relative, 'ps2_keyboard.cpp');
			fs.writeFileSync(file, fs.readFileSync(file, 'utf8')
				.replace('keyboard_close(void *_cookie)', 'keyboard_close_conflict(void *_cookie)'));
		}
		const before = names.map(name => hash(fs.readFileSync(path.join(target, relative, name))));
		const artifact = path.join(target, 'PS2TestArtifact');
		fs.writeFileSync(artifact, 'PS2 test artifact, not a kernel module\n');
		const result = childProcess.spawnSync(bash, [posix(harness)], {
			encoding: 'utf8',
			env: {...process.env, HAIKU_TOP: posix(target), PS2_TEST_ARTIFACT: posix(artifact),
				PS2_PATCH_FILE: posix(path.join(root, 'patches/haiku/ps2_polling_command_wait.patch')),
				PS2_KEYBOARD_POLL_PATCH_FILE: posix(path.join(root, 'patches/haiku/ps2_keyboard_polling_fallback.patch')),
				PS2_UPGRADE_PATCH_FILE: posix(path.join(root, 'patches/haiku/PS2_legacy_polling_upgrade.patch'))}
		});
		if (result.error)
			throw result.error;
		if (label === 'conflict') {
			if (result.status === 0)
				throw new Error('Conflicting source was accepted');
			for (let i = 0; i < names.length; i++) {
				if (hash(fs.readFileSync(path.join(target, relative, names[i]))) !== before[i])
					throw new Error('Failed series preflight modified the source');
			}
			console.log('PASS: conflicting series rejected before source mutation');
			continue;
		}
		if (result.status !== 0)
			throw new Error(label + ': ' + result.stdout + result.stderr);
		for (const name of names) {
			if (!fs.readFileSync(path.join(target, relative, name))
				.equals(fs.readFileSync(path.join(final, relative, name))))
				throw new Error(label + ': final source mismatch: ' + name);
		}
		const receipt = Object.fromEntries(fs.readFileSync(artifact + '.build-info', 'utf8')
			.trim().split('\n').map(line => [line.slice(0, line.indexOf('=')), line.slice(line.indexOf('=') + 1)]));
		if (receipt.format !== 'haiku-ps2-build-info-v1' || receipt.source_commit !== 'unknown'
			|| receipt.artifact_sha256 !== hash(fs.readFileSync(artifact)))
			throw new Error('Incorrect artifact receipt');
		for (const name of names) {
			if (receipt['source_' + name.replaceAll('.', '_') + '_sha256']
				!== hash(fs.readFileSync(path.join(target, relative, name))))
				throw new Error('Incorrect source receipt: ' + name);
		}
		console.log('PASS: ' + label + ' patch route, exact final source, artifact/source receipt hashes');
	}
} finally {
	fs.rmSync(temporary, {recursive: true, force: true});
}

/* end of PS2BuildChecks.js */
