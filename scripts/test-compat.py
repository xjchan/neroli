#!/usr/bin/env python3
"""Unit tests for app/runtime/compat.py (no device needed)."""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / 'app' / 'runtime'))
import compat  # noqa: E402

failures = 0


def check(name, condition, detail=''):
    global failures
    if condition:
        print('ok   ' + name)
    else:
        failures += 1
        print('FAIL ' + name + (': ' + detail if detail else ''))


info = compat.validate(kernel='7.2.7-banana', arch='aarch64',
                       vermagic='7.2.7-banana SMP preempt mod_unload aarch64',
                       os_id='bananaos', os_version='0.6.0.1', model='Anbernic RG DS')
check('matching kernel passes', info['kernel'] == '7.2.7-banana')
check('tested configuration reported', info['validation'] == 'tested', info['validation'])

try:
    compat.validate(kernel='6.1.0', arch='aarch64', vermagic='7.2.7-banana SMP preempt aarch64')
    check('kernel mismatch refused', False)
except RuntimeError as exc:
    check('kernel mismatch refused', 'kernel 7.2.7-banana' in str(exc), str(exc))

try:
    compat.validate(kernel='7.2.7-banana', arch='x86_64', vermagic='7.2.7-banana SMP aarch64')
    check('non-arm refused', False)
except RuntimeError as exc:
    check('non-arm refused', 'aarch64' in str(exc), str(exc))

try:
    compat.validate(kernel='7.2.7-banana', arch='aarch64', vermagic='6.1.0 SMP aarch64')
    check('module vermagic enforced', False)
except RuntimeError:
    check('module vermagic enforced', True)

tmp = Path('/tmp/neroli-vermagic-test.ko')
tmp.write_bytes(b'\x00' * 32 + b'vermagic=7.2.7-banana SMP preempt mod_unload aarch64\x00')
check('vermagic parsed from module', compat.module_vermagic(tmp) == '7.2.7-banana SMP preempt mod_unload aarch64')
tmp.unlink()

sys.exit(1 if failures else 0)
