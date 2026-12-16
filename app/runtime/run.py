#!/usr/bin/env python3
"""Neroli: 3DS games through the Mali Vulkan driver on BananaOS.

The app is started with a game path from the 3DS shelf's launcher (or by hand):

    run.py "/data/roms/3ds/game.3ds"

Without a path it uses BANANA_ROM, else the only 3DS game on the card.  While
the game runs the process owns the GPU: Panfrost is unloaded and the Mali
mali_kbase.ko takes its place.  The frontend (neroli) takes DRM master itself,
before it creates a Vulkan device, because libmali takes it at device creation.
On the way out Panfrost is put back, always, so the menu can draw again.

The Mali kernel module and the userspace libmali may be bundled with the app or
borrowed from an installed EasyCast.  A bundled module takes precedence over
the one in the userspace driver directory.  NEROLI_DRIVER names another driver
directory for development.
"""
from __future__ import annotations

import ctypes
import datetime
import filecmp
import json
import os
import shutil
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
DEFAULT_CORE = HERE / 'neroli_vk.so'
CORE = DEFAULT_CORE
_CORE_NOTE = ''
_CANDIDATE = os.environ.get('NEROLI_CORE_CANDIDATE', '').strip()
if _CANDIDATE:
    _candidate_path = Path(_CANDIDATE).expanduser()
    if not _candidate_path.is_absolute():
        _candidate_path = HERE / _candidate_path
    _elf = False
    if _candidate_path.is_file():
        try:
            with _candidate_path.open('rb') as _stream:
                _elf = (_candidate_path.stat().st_size >= (1 << 20) and
                        _stream.read(4) == b'\x7fELF')
        except OSError:
            _elf = False
    if _elf:
        CORE = _candidate_path
    else:
        _CORE_NOTE = ('candidate core missing, too small or not an ELF, using ' +
                      str(DEFAULT_CORE) + ': ' + str(_candidate_path))
ROM_DIR = Path('/data/roms/3ds')
DRIVER_NAMES = ('mali_kbase.ko', 'lib/mali.json')
KEEP_LOGS = 10

EXIT_COMPAT = 1
EXIT_DRIVER = 2
EXIT_GAME = 3
EXIT_RUN = 4
EXIT_LOCK = 5
EXIT_INSTALL = 6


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
    """A directory with lib/mali.json (and a module), nearest first."""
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
    raise RuntimeError('the Mali userspace driver (lib/mali.json) was not found; '
                       'install EasyCast or bundle the libmali drivers with the app')


def find_module(driver: Path) -> Path:
    """The mali_kbase.ko to load: a bundled module first, then the driver's."""
    candidates: list[Path] = []
    if os.environ.get('NEROLI_DRIVER'):
        candidates.append(Path(os.environ['NEROLI_DRIVER']))
    candidates += [HERE, ROOT, driver]
    for candidate in candidates:
        module = candidate / 'mali_kbase.ko'
        if module.is_file():
            return module
    raise RuntimeError('mali_kbase.ko was not found in the app or the Mali driver')


def choose_game(argv: list[str], log: Log) -> Path | None:
    """The game to start, or None: the frontend then shows its own picker."""
    if argv:
        game = Path(argv[0])
    elif os.environ.get('BANANA_ROM') and not (
            Path(os.environ['BANANA_ROM']).suffix.lower() == '.sh' and
            Path(os.environ['BANANA_ROM']).parent == Path('/data/store/tiles')):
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


GPU_DEV = Path('/sys/class/devfreq/fde60000.gpu')
GPU_MAX = '800000000'
MALI_MODULE = Path('/sys/module/mali_kbase')
PANFROST_MODULE = Path('/sys/module/panfrost')
RENDER_NODE = Path('/dev/dri/renderD128')

CLOCK_FILES = (
    Path('/sys/devices/system/cpu/cpufreq/policy0/scaling_governor'),
    Path('/sys/devices/system/cpu/cpufreq/policy0/scaling_min_freq'),
    Path('/sys/devices/system/cpu/cpufreq/policy0/scaling_max_freq'),
    GPU_DEV / 'governor',
    GPU_DEV / 'min_freq',
    GPU_DEV / 'max_freq',
)


def force_gpu_max(log: Log) -> None:
    """The Mali devfreq node can appear after /dev/mali0.

    `banana-perf performance` only writes the governor; when it runs before the
    node exists the GPU stays at its 200 MHz default, which costs about 10 ms a
    frame.  Wait for the node, repeat the profile if needed, and pin the
    frequency for the game; restore_clocks puts the old values back.
    """
    for _ in range(20):
        if (GPU_DEV / 'governor').exists():
            break
        time.sleep(0.1)
    for _ in range(20):
        try:
            (GPU_DEV / 'max_freq').write_text(GPU_MAX)
            (GPU_DEV / 'min_freq').write_text(GPU_MAX)
        except OSError:
            pass
        governor = ''
        try:
            governor = (GPU_DEV / 'governor').read_text().strip()
        except OSError:
            pass
        if governor == 'performance':
            break
        try:
            result = run(['banana-perf', 'performance'])
            if result.returncode:
                break
        except (OSError, subprocess.SubprocessError) as exc:
            log('CV-120 banana-perf retry: ' + str(exc))
            break
        time.sleep(0.1)
    try:
        log('CV-120 GPU ' + (GPU_DEV / 'governor').read_text().strip() +
            ' max=' + (GPU_DEV / 'max_freq').read_text().strip() +
            ' cur=' + (GPU_DEV / 'cur_freq').read_text().strip())
    except OSError:
        pass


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
    force_gpu_max(log)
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


def load_driver(module: Path, log: Log) -> bool:
    if MALI_MODULE.exists():
        raise RuntimeError('mali_kbase is already loaded; restart the handheld')
    for _ in range(20):
        result = run(['rmmod', 'panfrost'])
        output = result.stdout.decode(errors='replace').strip()
        if not result.returncode:
            break
        if not PANFROST_MODULE.exists():
            break
        time.sleep(0.2)
    else:
        raise RuntimeError('could not unload panfrost: ' + output)
    if output:
        log('CV-201 ' + output)
    result = run(['insmod', str(module)])
    output = result.stdout.decode(errors='replace').strip()
    if result.returncode:
        raise RuntimeError('could not load mali_kbase: ' + (output or 'insmod exit ' + str(result.returncode)))
    if not Path('/dev/mali0').exists():
        raise RuntimeError('mali0 did not appear after insmod')
    log('CV-202 mali_kbase loaded from ' + str(module))
    return True


def render_node_ready(timeout: float = 2.0) -> bool:
    """Whether the GPU's DRM render node exists (Panfrost is bound)."""
    deadline = time.monotonic() + timeout
    while not RENDER_NODE.exists():
        if time.monotonic() >= deadline:
            return False
        time.sleep(0.1)
    return True


def unload_driver(log: Log) -> bool:
    """Put Panfrost back, bound to the GPU, before the menu returns.

    `modprobe panfrost` only loads the module; it will not bind the GPU while
    mali_kbase still owns it.  Loading it in that state leaves the module
    present but the GPU unbound, so /dev/dri/renderD128 is missing and Peel's
    game frontend fails at gbm_create_device.  Wait for mali_kbase to go away,
    and if the module was already loaded without a device (an earlier launch
    left it that way), reload it so Panfrost probes the GPU again.
    """
    if MALI_MODULE.exists():
        output = ''
        for _ in range(40):
            result = run(['rmmod', 'mali_kbase'])
            output = result.stdout.decode(errors='replace').strip()
            if not result.returncode or not MALI_MODULE.exists():
                break
            time.sleep(0.25)
        if MALI_MODULE.exists():
            log('CV-210 could not unload mali_kbase: ' + (output or 'still loaded'))
            return False
        if output:
            log('CV-210 ' + output)
    if RENDER_NODE.exists():
        log('CV-210 Panfrost restored')
        return True
    result = run(['modprobe', 'panfrost'])
    if result.returncode:
        log('CV-210 could not reload panfrost: ' +
            (result.stdout.decode(errors='replace').strip() or 'modprobe exit ' + str(result.returncode)))
        return False
    if not render_node_ready():
        # The module can already have been loaded by an earlier launch while
        # the GPU stayed unbound; modprobe then does nothing.  Reload it.
        log('CV-210 panfrost loaded without a render node; reloading')
        result = run(['modprobe', '-r', 'panfrost'])
        if not result.returncode:
            result = run(['modprobe', 'panfrost'])
        if result.returncode or not render_node_ready():
            log('CV-210 could not bind ' + GPU_DEV.name + ' to panfrost: ' +
                (result.stdout.decode(errors='replace').strip() or str(RENDER_NODE) + ' missing'))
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
        'NEROLI_GPU_DECODER': os.environ.get('NEROLI_GPU_DECODER', '1'),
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


CARD_FONT_DIR = ROM_DIR / 'fonts'


def valid_shared_font(path: Path) -> bool:
    """A shared_font.bin is a 0x80-byte header followed by a BCFNT archive."""
    try:
        with path.open('rb') as f:
            head = f.read(0x90)
    except OSError:
        return False
    if len(head) < 0x90:
        return False
    if head[0x80:0x84] not in (b'CFNT', b'CFNU'):
        return False
    size = int.from_bytes(head[8:12], 'little')
    return size == 0 or path.stat().st_size == size + 0x80


def install_card_font(log: Log) -> None:
    """A font copied to roms/3ds/fonts needs no SSH: install it at launch."""
    for source in (CARD_FONT_DIR / 'shared_font.bin', ROM_DIR / 'shared_font.bin'):
        if not source.is_file():
            continue
        if not valid_shared_font(source):
            log('CV-410 ignored invalid font ' + str(source))
            continue
        for target in (USER / 'system' / 'shared_font.bin',
                       USER / 'save' / 'Azahar' / 'sysdata' / 'shared_font.bin'):
            try:
                if target.is_file() and filecmp.cmp(source, target, shallow=False):
                    continue
                target.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(source, target)
                log('CV-411 installed font from card: ' + str(source))
            except OSError as exc:
                log('CV-410 could not copy font: ' + str(exc))


def install_shared_font() -> None:
    """A user-supplied Chinese/Korean font in userdata/system is copied to the
    core's sysdata before launch.  The ACG/3DS shared font is not shipped."""
    source = USER / 'system' / 'shared_font.bin'
    target = USER / 'save' / 'Azahar' / 'sysdata' / 'shared_font.bin'
    if not source.is_file():
        return
    try:
        target.parent.mkdir(parents=True, exist_ok=True)
        if not target.is_file() or source.stat().st_mtime_ns > target.stat().st_mtime_ns:
            shutil.copy2(source, target)
    except OSError:
        pass


def install_cia(game: Path, log: Log) -> int:
    """Install a .cia into the emulated NAND; the core exports the installer."""
    log.step = ('CV-400', 'the CIA did not install')
    log('CV-400 installing CIA ' + str(game))
    if not game.is_file():
        log.fail('CV-400', 'CIA not found: ' + str(game))
        return EXIT_INSTALL
    if not CORE.is_file():
        log.fail('CV-400', 'core missing: ' + str(CORE))
        return EXIT_INSTALL
    os.environ['NEROLI_SAVE'] = str(USER / 'save')
    try:
        library = ctypes.CDLL(str(CORE))
        install = library.neroli_install_cia
        install.argtypes = [ctypes.c_char_p]
        install.restype = ctypes.c_int
        result = install(str(game).encode('utf-8'))
    except (OSError, AttributeError) as exc:
        log.fail('CV-400', 'CIA installer unavailable', str(exc))
        return EXIT_INSTALL
    if result == 0:
        log('CV-401 installed ' + str(game))
        return 0
    log.fail('CV-401', 'CIA install failed (code %d)' % result)
    return EXIT_INSTALL


def main(argv: list[str]) -> int:
    log = Log()
    log('Neroli ' + VERSION + '; ' + datetime.datetime.now().isoformat())
    if _CORE_NOTE:
        log('CV-102 ' + _CORE_NOTE)
    install_card_font(log)
    install_shared_font()
    ensure_icons()
    log.step = ('CV-100', 'requires root')
    if os.geteuid() != 0:
        log.fail('CV-100', 'the app must run as root (it loads a kernel module)')
        return EXIT_DRIVER

    if argv and Path(argv[0]).suffix.lower() == '.cia':
        return install_cia(Path(argv[0]), log)

    try:
        driver = find_driver()
        module = find_module(driver)
    except RuntimeError as exc:
        log.fail('CV-101', str(exc))
        return EXIT_DRIVER

    log('CV-102 driver ' + str(driver))
    log('CV-102 module ' + str(module))
    log('CV-102 core ' + str(CORE))
    if '--check' in argv:
        try:
            print(json.dumps(compat.check(module), indent=2, sort_keys=True))
        except (OSError, RuntimeError) as exc:
            print(json.dumps({'error': str(exc)}, indent=2))
            return EXIT_COMPAT
        return 0

    log.step = ('CV-103', 'system compatibility check failed')
    try:
        info = compat.check(module)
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
        load_driver(module, log)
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
            restored = unload_driver(log)
        except Exception as exc:  # noqa: BLE001
            log('CV-210 driver restore failed: ' + str(exc))
            restored = False
        if not restored and status == 0:
            status = EXIT_DRIVER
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
