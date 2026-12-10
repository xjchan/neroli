"""Hardware compatibility check for the Neroli app.

The one rule that matters is that EasyCast's Mali kernel module (`mali_kbase.ko`)
was built for exactly the running kernel: its `vermagic` must name `uname -r`,
on a 64-bit ARM system.  Everything else (OS, device model) is reported so a
failure can be read from the log.

The module may be bundled with the app or borrowed from an installed EasyCast;
the caller passes its path.  Run this file directly for a JSON report:

    python3 -I compat.py [path/to/mali_kbase.ko]
"""
from __future__ import annotations

import json
import platform
import re
import shlex
import sys
from pathlib import Path

# The configuration the app has been run on.  A kernel match on another one is
# still allowed, but the report says it is untested.
TESTED = {('bananaos', '0.6.0.1', 'Anbernic RG DS')}


def parse_release(text: str) -> dict[str, str]:
    values = {}
    for line in text.splitlines():
        if not line.strip() or line.lstrip().startswith('#') or '=' not in line:
            continue
        key, value = line.split('=', 1)
        parts = shlex.split(value, comments=True)
        values[key.strip()] = parts[0] if len(parts) == 1 else value.strip()
    return values


def module_vermagic(module: Path | str) -> str:
    match = re.search(rb'\bvermagic=([^\0]+)', Path(module).read_bytes())
    if not match:
        raise RuntimeError('the GPU module has no vermagic')
    return match[1].decode('ascii')


def validate(kernel: str, arch: str, vermagic: str, os_id: str = '',
             os_version: str = '', model: str = '') -> dict[str, str]:
    if arch != 'aarch64':
        raise RuntimeError('requires a 64-bit ARM (aarch64) system; this is ' + arch)
    built_for = vermagic.split()[0]
    if built_for != kernel:
        raise RuntimeError(
            'the GPU module is built for kernel ' + built_for +
            ', this system runs ' + kernel + '; update the app after a BananaOS update')
    return {
        'os': os_id,
        'os_version': os_version,
        'kernel': kernel,
        'arch': arch,
        'model': model,
        'module_vermagic': vermagic,
        'validation': 'tested' if (os_id, os_version, model) in TESTED else 'untested (kernel matches)',
    }


def system_info() -> dict[str, str]:
    try:
        release = parse_release(Path('/etc/os-release').read_text())
    except OSError:
        release = {}
    try:
        model = Path('/proc/device-tree/model').read_bytes().decode(errors='replace').rstrip('\0\n')
    except OSError:
        model = ''
    return {
        'os': release.get('ID', ''),
        'os_version': release.get('VERSION_ID', ''),
        'model': model,
        'kernel': platform.release(),
        'arch': platform.machine(),
    }


def check(module: Path | str | None = None) -> dict[str, str]:
    module = Path(module) if module is not None else Path(__file__).resolve().parent / 'mali_kbase.ko'
    info = system_info()
    return validate(vermagic=module_vermagic(module), kernel=info['kernel'],
                    arch=info['arch'], os_id=info['os'],
                    os_version=info['os_version'], model=info['model'])


def main(argv: list[str]) -> int:
    module = argv[0] if argv else None
    try:
        print(json.dumps(check(module), indent=2, sort_keys=True))
    except (OSError, RuntimeError) as exc:
        print(json.dumps({'error': str(exc), **system_info()}, indent=2, sort_keys=True))
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
