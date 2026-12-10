#!/usr/bin/env python3
"""Neroli: 3DS games through the Mali Vulkan driver on BananaOS.

The app is started with a game path from the 3DS shelf's launcher (or by hand):

    run.py "/data/roms/3ds/game.3ds"

Without a path it uses BANANA_ROM, else the only 3DS game on the card.  While
the game runs the process owns the GPU: Panfrost is unloaded and EasyCast's
mali_kbase.ko takes its place.  The frontend (neroli) takes DRM master itself,
before it creates a Vulkan device, because libmali takes it at device creation.
On the way out Panfrost is put back, always, so the menu can draw again.

The Mali driver may be bundled with the app or borrowed from an installed
EasyCast; NEROLI_DRIVER names another copy for development.
"""
from __future__ import annotations

import datetime
import json
import os
import signal
import subprocess
import sys
import sys
import time
from pathlib import Path

import compat

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
VERSION = (HERE / 'VERSION').read_text().strip() if (HERE / 'VERSION').exists() else '?'
USER = ROOT / 'userdata'
LOGS = USER / 'logs'
LOCK = ROOT / '.runtime-lock'
FRONTEND = HERE / 'neroli'
CORE = HERE / 'neroli_vk.so'
ROM_DIR = Path('/data/roms/3ds')
DRIVER_NAMES = ('mali_kbase.ko', 'lib/mali.json')
KEEP_LOGS = 10

EXIT_COMPAT = 1
EXIT_DRIVER = 2
EXIT_GAME = 3
EXIT_RUN = 4
EXIT_LOCK = 5


def run(args, timeout=15):
    return subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=timeout)


class Log:
    def __init__(self) -> None:
        LOGS.mkdir(parents=True, exist_ok=True)
        self._prune()
        self.path = LOGS / ('run-' + datetime.datetime.now().strftime('%Y%m%d-%H%M%S') +
                            '-' + str(os.getpid()) + '.log')
        self.step = ('CV-000', 'starting')

    def _prune(self) -> None:
        for pattern, keep in (('run-*.log', KEEP_LOGS), ('frontend-*.log', 5)):
            old = sorted((p for p in LOGS.glob(pattern) if p.is_file()),
                         key=lambda p: p.stat().st_mtime_ns)
            for p in old[:-keep]:
                try:
                    p.unlink()
                except OSError:
                    pass

    def __call__(self, text: str) -> None:
        line = str(text)
        with self.path.open('a') as stream:
            stream.write(line + '\n')
        if os.environ.get('NEROLI_VERBOSE'):
            print(line, file=sys.stderr)

    def fail(self, code: str, message: str, detail: str = '') -> None:
        self.step = (code, message)
        self('ERROR ' + code + ': ' + message + ('; ' + detail if detail else ''))


def find_driver() -> Path:
    """A directory with mali_kbase.ko and lib/mali.json, nearest first."""
    candidates: list[Path] = []
    if os.environ.get('NEROLI_DRIVER'):
        candidates.append(Path(os.environ['NEROLI_DRIVER']))
    candidates += [HERE, ROOT]
    easycast = Path('/data/banana/easycast')
    try:
        version = (easycast / 'current').read_text().strip()
        candidates.append(easycast / 'runtime' / version)
    except OSError:
        pass
    candidates.append(Path('/data/vendor-gpu/easycast'))
    for candidate in candidates:
        if all((candidate / name).is_file() for name in DRIVER_NAMES):
            return candidate
    raise RuntimeError('the Mali driver (mali_kbase.ko / lib/mali.json) was not found; '
                       'install EasyCast or bundle the driver with the app')


def choose_game(argv: list[str], log: Log) -> Path | None:
    """The game to start, or None: the frontend then shows its own picker."""
    if argv:
        game = Path(argv[0])
    elif os.environ.get('BANANA_ROM'):
        game = Path(os.environ['BANANA_ROM'])
    else:
        found = sorted(p for p in ROM_DIR.rglob('*')
                       if p.suffix.lower() in ('.3ds', '.cci', '.cxi') and p.is_file())
        found = [p for p in found if not p.name.startswith('.')]
        if len(found) != 1:
            log('CV-110 no game given (' + str(len(found)) + ' in ' + str(ROM_DIR) + '), the frontend picks one')
            return None
        game = found[0]
    if not game.is_file():
        raise RuntimeError('game not found: ' + str(game))
    return game.resolve()


CLOCK_FILES = (
    Path('/sys/devices/system/cpu/cpufreq/policy0/scaling_governor'),
    Path('/sys/devices/system/cpu/cpufreq/policy0/scaling_min_freq'),
    Path('/sys/devices/system/cpu/cpufreq/policy0/scaling_max_freq'),
    Path('/sys/class/devfreq/fde60000.gpu/governor'),
)


def set_performance_profile(log: Log) -> dict[str, str]:
    """BananaOS's performance clock profile for the duration of the game.

    The menu applies the 3DS system's `perf = performance` before it starts a
    game, but a start from the Apps shelf does not; doing it here keeps both the
    same.  The values found now are put back on the way out.
    """
    saved = {}
    for path in CLOCK_FILES:
        try:
            saved[str(path)] = path.read_text().strip()
        except OSError:
            pass
    if saved:
        log('CV-120 clocks before: ' + ', '.join('%s=%s' % (Path(k).name, v) for k, v in saved.items()))
    try:
        result = run(['banana-perf', 'performance'])
        if result.returncode:
            raise OSError(result.stdout.decode(errors='replace').strip() or 'banana-perf failed')
    except (OSError, subprocess.SubprocessError) as exc:
        log('CV-120 banana-perf: ' + str(exc))
        try:
            Path('/sys/devices/system/cpu/cpufreq/policy0/scaling_governor').write_text('performance')
        except OSError:
            pass
    return saved


def restore_clocks(saved: dict[str, str], log: Log) -> None:
    # governor last: a min/max written under it must be valid for it
    for path in reversed(CLOCK_FILES):
        value = saved.get(str(path))
        if value is None:
            continue
        try:
            path.write_text(value)
        except OSError as exc:
            log('CV-120 clock restore %s: %s' % (path, exc))


def load_driver(driver: Path, log: Log) -> bool:
    if Path('/sys/module/mali_kbase').exists():
        raise RuntimeError('mali_kbase is already loaded; restart the handheld')
    for _ in range(20):
        result = run(['rmmod', 'panfrost'])
        output = result.stdout.decode(errors='replace').strip()
        if not result.returncode:
            break
        if not Path('/sys/module/panfrost').exists():
            break
        time.sleep(0.2)
    else:
        raise RuntimeError('could not unload panfrost: ' + output)
    if output:
        log('CV-201 ' + output)
    result = run(['insmod', str(driver / 'mali_kbase.ko')])
    output = result.stdout.decode(errors='replace').strip()
    if result.returncode:
        raise RuntimeError('could not load mali_kbase: ' + (output or 'insmod exit ' + str(result.returncode)))
    if not Path('/dev/mali0').exists():
        raise RuntimeError('mali0 did not appear after insmod')
    log('CV-202 mali_kbase loaded from ' + str(driver))
    return True


def unload_driver(log: Log) -> bool:
    if not Path('/sys/module/mali_kbase').exists():
        return True
    for _ in range(40):
        result = run(['rmmod', 'mali_kbase'])
        if not result.returncode or not Path('/sys/module/mali_kbase').exists():
            break
        time.sleep(0.25)
    result = run(['modprobe', 'panfrost'])
    if result.returncode:
        log('CV-210 could not reload panfrost: ' + result.stdout.decode(errors='replace').strip())
        return False
    log('CV-210 Panfrost restored')
    return True


def app_alive(pid: int) -> bool:
    """Whether the lock's PID is really the app: not a zombie, and its command
    line is the launcher or the frontend.  A reused or lingering /proc entry
    must not block every later launch."""
    try:
        stat = Path('/proc/%d/stat' % pid).read_text()
    except OSError:
        return False
    rest = stat.rsplit(')', 1)[1].split() if ')' in stat else []
    if not rest or rest[0] == 'Z':
        return False
    try:
        cmd = Path('/proc/%d/cmdline' % pid).read_bytes().replace(b'\0', b' ').decode(errors='replace')
    except OSError:
        cmd = ''
    return 'run.py' in cmd or 'neroli' in cmd


def acquire_lock() -> bool:
    """The app runs once at a time; a lock left by a killed process is taken over."""
    for _ in range(2):
        try:
            fd = os.open(LOCK, os.O_CREAT | os.O_EXCL | os.O_WRONLY, 0o644)
            os.write(fd, str(os.getpid()).encode())
            os.close(fd)
            return True
        except FileExistsError:
            try:
                old = int(LOCK.read_text().strip())
            except (OSError, ValueError):
                old = 0
            if old and app_alive(old):
                return False
            try:
                LOCK.unlink()
            except OSError:
                return False
    return False


def frontend_env(driver: Path) -> dict[str, str]:
    env = dict(os.environ)
    libs = [str(driver / 'lib')]
    if (HERE / 'lib').exists():
        libs.append(str(HERE / 'lib'))
    env.update({
        'LD_LIBRARY_PATH': ':'.join(libs),
        'VK_ICD_FILENAMES': str(driver / 'lib/mali.json'),
        'VK_DRIVER_FILES': str(driver / 'lib/mali.json'),
        'NEROLI_CORE': str(CORE),
        'NEROLI_SYSTEM': str(USER / 'system'),
        'NEROLI_SAVE': str(USER / 'save'),
        'NEROLI_CONFIG': str(USER / 'config/neroli.conf'),
        'NEROLI_TOUCH': os.environ.get('BANANA_TOUCH', 'fe5e0000'),
        'NEROLI_STATES': str(USER / 'states'),
        'NEROLI_NO_SMALL_DRAW_HASH': '1',
        'NEROLI_SKIP_VK_TEARDOWN': '1',
        'VK_KMS': '1',
        'HOME': str(USER / 'home'),
        'XDG_CONFIG_HOME': str(USER / 'config'),
        'XDG_DATA_HOME': str(USER / 'data'),
    })
    for name in ('NEROLI_GPU_GOVERNOR', 'NEROLI_KMS_DUMP', 'NEROLI_INPUT',
                 'PULSE_SERVER', 'SDL_VIDEODRIVER'):
        env.pop(name, None)
    if os.environ.get('NEROLI_INPUT'):
        env['VK_KMS_INPUT'] = os.environ['NEROLI_INPUT']
    return env


def ensure_icons() -> None:
    """Regenerate the game list/icons in the background so new ROMs get covers."""
    script = HERE / 'neroli-icons.py'
    romdir = Path('/data/roms/3ds')
    if not script.exists() or not romdir.is_dir():
        return
    try:
        subprocess.Popen([sys.executable, str(script), str(romdir)],
                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    except OSError:
        pass


def main(argv: list[str]) -> int:
    log = Log()
    log('Neroli ' + VERSION + '; ' + datetime.datetime.now().isoformat())
    ensure_icons()
    log.step = ('CV-100', 'requires root')
    if os.geteuid() != 0:
        log.fail('CV-100', 'the app must run as root (it loads a kernel module)')
        return EXIT_DRIVER

    try:
        driver = find_driver()
    except RuntimeError as exc:
        log.fail('CV-101', str(exc))
        return EXIT_DRIVER

    log('CV-102 driver ' + str(driver))
    if '--check' in argv:
        try:
            print(json.dumps(compat.check(driver / 'mali_kbase.ko'), indent=2, sort_keys=True))
        except (OSError, RuntimeError) as exc:
            print(json.dumps({'error': str(exc)}, indent=2))
            return EXIT_COMPAT
        return 0

    log.step = ('CV-103', 'system compatibility check failed')
    try:
        info = compat.check(driver / 'mali_kbase.ko')
    except (OSError, RuntimeError) as exc:
        log.fail('CV-103', str(exc))
        return EXIT_COMPAT
    log('CV-103 compat ' + json.dumps(info, sort_keys=True))

    log.step = ('CV-110', 'game not found')
    try:
        game = choose_game(argv, log)
    except RuntimeError as exc:
        log.fail('CV-110', str(exc))
        return EXIT_GAME
    if game:
        log('CV-110 game ' + str(game))
        # A Pocket Native .sh launcher is the image's own thing (it sets up the
        # kit's runtime); the shelf now lists those beside native dumps.
        if game.suffix.lower() == '.sh':
            launcher = Path('/usr/libexec/banana/run-3ds')
            if launcher.is_file():
                log('CV-111 Pocket Native launcher, handing it to ' + str(launcher))
                os.execv(str(launcher), [str(launcher), str(game)])
            log.fail('CV-111', 'a Pocket Native launcher was chosen but run-3ds is missing')
            return EXIT_GAME

    if not acquire_lock():
        log.fail('CV-111', 'the app is already running')
        return EXIT_LOCK

    child = None
    status = EXIT_RUN
    governor = None
    try:
        if not FRONTEND.is_file() or not CORE.is_file():
            raise RuntimeError('frontend or core missing in ' + str(HERE))
        log.step = ('CV-200', 'could not load the Mali driver')
        load_driver(driver, log)
        governor = set_performance_profile(log)
        log.step = ('CV-300', 'the frontend did not start')
        env = frontend_env(driver)
        env['NEROLI_GAME'] = str(game) if game else ''

        def forward(signum, _frame):
            if child is not None and child.poll() is None:
                child.send_signal(signum)

        for sig in (signal.SIGTERM, signal.SIGINT, signal.SIGHUP):
            signal.signal(sig, forward)
        frontend_log = LOGS / ('frontend-' + datetime.datetime.now().strftime('%Y%m%d-%H%M%S') +
                               '-' + str(os.getpid()) + '.log')
        log('CV-300 starting ' + str(FRONTEND) + ' (its log: ' + str(frontend_log) + ')')
        with frontend_log.open('wb') as out:
            command = [str(FRONTEND)] + ([str(game)] if game else [])
            child = subprocess.Popen(command, env=env, cwd=str(HERE),
                                     stdout=out, stderr=subprocess.STDOUT)
            try:
                status = child.wait()
            except KeyboardInterrupt:
                status = 130
        log('CV-301 frontend exit status=' + str(status))
        log.step = ('CV-301', 'the frontend stopped (status ' + str(status) + ')')
        status = 0 if status == 0 else EXIT_RUN
    except Exception as exc:  # noqa: BLE001 - every failure must restore the GPU
        log.fail(log.step[0], log.step[1], str(exc))
        status = EXIT_DRIVER
    finally:
        for sig in (signal.SIGTERM, signal.SIGINT, signal.SIGHUP):
            signal.signal(sig, signal.SIG_DFL)
        try:
            unload_driver(log)
        except Exception as exc:  # noqa: BLE001
            log('CV-210 driver restore failed: ' + str(exc))
        if governor:
            restore_clocks(governor, log)
        try:
            LOCK.unlink()
        except OSError:
            pass
        log('CV-900 done, status=' + str(status))
    return status


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
