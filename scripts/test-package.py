#!/usr/bin/env python3
"""Tests for the installer's self-contained driver requirements (temp files only)."""
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / 'app' / 'runtime'))
import neroli_update as upd  # noqa: E402

failures = 0


def check(name, condition, detail=''):
    global failures
    if condition:
        print('ok   ' + name)
    else:
        failures += 1
        print('FAIL ' + name + (': ' + detail if detail else ''))


def make_package(root: Path) -> Path:
    runtime = root / 'runtime' / '0.1.0'
    for name in upd.RUNTIME_FILES:
        path = runtime / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(b'neroli test placeholder\n')
    return root


with tempfile.TemporaryDirectory() as tmp:
    tmp_path = Path(tmp)
    package = make_package(tmp_path / 'package')
    dest = tmp_path / 'neroli'
    tiles = tmp_path / 'store' / 'tiles'
    tiles.parent.mkdir()
    systems = tmp_path / 'systems.conf'

    result = upd.install(package, dest, tiles, None, True, False, systems)
    runtime = dest / 'runtime' / '0.1.0'
    check('installer copies the bundled userspace driver',
          (runtime / 'lib' / 'libmali.so.1').is_file())
    check('installer copies the self-built kernel module',
          (runtime / 'mali_kbase.ko').is_file())
    check('installer reports the installed driver path',
          result['driver'] == str(runtime), repr(result.get('driver')))
    check('installer skips the compat check when asked',
          result['compat'] is None, repr(result.get('compat')))

    fake = tmp_path / 'root' / 'data' / 'banana' / 'neroli'
    check('store fake-root paths follow the destination',
          upd.support_paths(fake) == (tmp_path / 'root' / 'data' / 'store' / 'tiles',
                                      tmp_path / 'root' / 'data' / 'banana' / 'systems.conf'))
    check('non-store destinations keep the defaults',
          upd.support_paths(tmp_path / 'custom') == (upd.DEFAULT_TILES, upd.DEFAULT_SYSTEMS))

    broken = make_package(tmp_path / 'broken')
    (broken / 'runtime' / '0.1.0' / 'lib' / 'libmali.so.1').unlink()
    try:
        upd.install(broken, tmp_path / 'dest2', tiles, None, True, False, systems)
        check('missing bundled driver is refused', False)
    except RuntimeError as exc:
        check('missing bundled driver is refused', 'lib/libmali.so.1' in str(exc), str(exc))

sys.exit(1 if failures else 0)
