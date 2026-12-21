#!/usr/bin/env python3
"""Install or update the Neroli app runtime.

The Store runs this as the app's own installer when it installs a release:

    python3 neroli_update.py --setup <unpacked package> --dest /data/banana/neroli

It also does hand installs from a checkout.  It checks that the bundled Mali
kernel module matches the running kernel, copies the version's runtime directory
(including the bundled kernel module and userspace libmali) into
<dest>/runtime/<version>, moves <dest>/current to it and writes the tile on the
menu's Apps shelf.
"""
from __future__ import annotations

import argparse
import json
import os
import shutil
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import compat  # noqa: E402

DEFAULT_DEST = Path('/data/banana/neroli')
DEFAULT_TILES = Path('/data/store/tiles')
DEFAULT_SYSTEMS = Path('/data/banana/systems.conf')


def support_paths(dest: Path) -> tuple[Path, Path]:
    """Where the shelf pieces live beside a Store destination.

    The Store runs the installer with a destination under its own root when it
    tests in a fake root (`.../data/banana/neroli`).  Keep the tile list and
    systems list under that same root; on the handheld the result is the usual
    /data/store/tiles and /data/banana/systems.conf.
    """
    if dest.name == 'neroli' and dest.parent.name == 'banana':
        base = dest.parent.parent
        return base / 'store' / 'tiles', base / 'banana' / 'systems.conf'
    return DEFAULT_TILES, DEFAULT_SYSTEMS

SHELF_LAUNCHER = 'neroli-3ds'
TILE_NAME = 'neroli'  # the tile folder the Store maps /storage/.config/rocknixds/apps/neroli to
ENTRY = 'Neroli.sh'
APP_NAME = 'Neroli'
APP_DEVELOPER = 'Neroli'
DESC = ('Neroli: Nintendo 3DS games through the Mali Vulkan driver instead of Panfrost: '
        'both screens, touch and sound.  Put games in roms/3ds.')
TILE_FILES = ('icon.png', 'screen.png')
RUNTIME_FILES = (
    'neroli', 'neroli_vk.so', 'run.py', 'compat.py', 'neroli-icons.py',
    'mali_kbase.ko',
    'lib/mali.json', 'lib/libvulkan.so.1', 'lib/libMaliVulkan.so.1',
    'lib/libmali.so.1', 'lib/libmali-hook.so.1', 'lib/libEGL.so.1',
    'lib/libgbm.so.1', 'lib/libGLESv1_CM.so.1', 'lib/libGLESv2.so.2',
)


def set_system_key(path: Path, system: str, key: str, value: str) -> str:
    """Set (or add) `key = value` in the [system] section of a systems list.

    The rest of the file, the other systems and any comments are left alone.
    Returns the text written.
    """
    import re as _re
    try:
        text = path.read_text()
    except OSError:
        text = ''
    lines = text.splitlines(True)
    out: list[str] = []
    cur = None
    found = False
    written = False

    def flush() -> None:
        nonlocal written
        if cur == system and found and not written:
            out.append(key + ' = ' + value + '\n')
            written = True

    for line in lines:
        stripped = line.strip()
        match = _re.match(r'^\[\s*([^\]]+?)\s*\]\s*$', stripped)
        if match:
            flush()
            cur = match.group(1).strip().lower()
            if cur == system:
                found = True
            out.append(line if line.endswith('\n') else line + '\n')
            continue
        if cur == system and _re.match(r'^' + _re.escape(key) + r'\s*=', line):
            out.append(key + ' = ' + value + '\n')
            written = True
            continue
        out.append(line if line.endswith('\n') else line + '\n')
    flush()
    if not found:
        if out and not out[-1].endswith('\n'):
            out[-1] += '\n'
        if out:
            out.append('\n')
        out.append('[%s]\n' % system)
        out.append(key + ' = ' + value + '\n')
    written_text = ''.join(out)
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_name(path.name + '.tmp')
    tmp.write_text(written_text)
    os.replace(tmp, path)
    return written_text


def set_system_run(path: Path, system: str, value: str) -> str:
    return set_system_key(path, system, 'run', value)



def get_system_key(path: Path, system: str, key: str) -> str | None:
    """Read one key from a systems list section, or None when it is absent."""
    import re as _re
    try:
        text = path.read_text()
    except OSError:
        return None
    cur = None
    pattern = _re.compile(r'^' + _re.escape(key) + r'\s*=\s*(.*)$')
    for line in text.splitlines():
        stripped = line.strip()
        match = _re.match(r'^\[\s*([^\]]+?)\s*\]\s*$', stripped)
        if match:
            cur = match.group(1).strip().lower()
            continue
        if cur == system:
            match = pattern.match(stripped)
            if match:
                return match.group(1).strip()
    return None


def remove_system_key(path: Path, system: str, key: str) -> None:
    """Remove one key from a systems list, leaving the other systems alone."""
    import re as _re
    try:
        text = path.read_text()
    except OSError:
        return
    out: list[str] = []
    cur = None
    pattern = _re.compile(r'^' + _re.escape(key) + r'\s*=')
    for line in text.splitlines(True):
        stripped = line.strip()
        match = _re.match(r'^\[\s*([^\]]+?)\s*\]\s*$', stripped)
        if match:
            cur = match.group(1).strip().lower()
            out.append(line if line.endswith('\n') else line + '\n')
            continue
        if cur == system and pattern.match(stripped):
            continue
        out.append(line if line.endswith('\n') else line + '\n')
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_name(path.name + '.tmp')
    tmp.write_text(''.join(out))
    os.replace(tmp, path)


def shelf_launcher(dest: Path) -> Path:
    """The stable launcher the 3DS shelf's `run` line points at."""
    path = dest / SHELF_LAUNCHER
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text('#!/bin/sh\n'
                    '# BananaOS 3DS launcher: the installed Neroli runtime for the game the menu started.\n'
                    '# Written by the app\'s installer (neroli_update.py); an update writes it again.\n'
                    'R=%s\n'
                    'V=$(cat "$R/current" 2>/dev/null)\n'
                    '[ -f "$R/runtime/$V/run.py" ] || V=$(cat "$R/previous" 2>/dev/null)\n'
                    'exec python3 "$R/runtime/$V/run.py" "$@"\n' % dest)
    path.chmod(0o755)
    return path


def remember_shelf(dest: Path, systems: Path, launcher: Path) -> None:
    """Remember the shelf reference before changing it, for a later remove."""
    launcher_run = str(launcher) + ' %ROM%'
    backup = dest / 'shelf-backup.json'
    saved = None
    if backup.is_file():
        try:
            saved = json.loads(backup.read_text())
        except (OSError, ValueError):
            saved = None
    if (saved and saved.get('launcher') == launcher_run and
            get_system_key(systems, '3ds', 'run') == launcher_run):
        return
    dest.mkdir(parents=True, exist_ok=True)
    backup.write_text(json.dumps({
        'launcher': launcher_run,
        'run': get_system_key(systems, '3ds', 'run'),
        'ext': get_system_key(systems, '3ds', 'ext'),
        'systems': str(systems),
    }, indent=2) + '\n')


def write_pre_remove(dest: Path) -> None:
    """Write the script the Store runs before removing the app."""
    path = dest / 'neroli-pre-remove'
    path.write_text('#!/bin/sh\n'
                    'R=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)\n'
                    'V=$(cat "$R/current" 2>/dev/null)\n'
                    '[ -f "$R/runtime/$V/neroli_update.py" ] || V=$(cat "$R/previous" 2>/dev/null)\n'
                    'exec python3 -I "$R/runtime/$V/neroli_update.py" --remove-3ds --dest "$R"\n')
    path.chmod(0o755)


def enable_3ds(dest: Path, systems: Path) -> dict:
    launcher = shelf_launcher(dest)
    remember_shelf(dest, systems, launcher)
    write_pre_remove(dest)
    set_system_run(systems, '3ds', str(launcher) + ' %ROM%')
    # The image's shelf lists only Pocket Native .sh files on the 3DS system;
    # add the native dumps so they appear and come to this app (run.py sends a
    # .sh back to the image's run-3ds, which is its Pocket Native launcher).
    # CIA files are installers, not launchable titles: the app's INSTALL CIA row
    # handles them, so they are kept out of the 3DS shelf.
    set_system_key(systems, '3ds', 'ext', '3ds cci cxi 3dsx zcci sh')
    return {'launcher': str(launcher), 'systems': str(systems)}


def remove_3ds(dest: Path, systems: Path, tiles: Path) -> dict:
    """Undo the shelf references and listing pictures (for the Store's remove)."""
    backup = dest / 'shelf-backup.json'
    if not backup.is_file():
        return {'restored': False, 'reason': 'no shelf backup'}
    try:
        saved = json.loads(backup.read_text())
    except (OSError, ValueError):
        saved = {}
    saved_systems = Path(saved.get('systems') or systems)
    launcher = saved.get('launcher')
    restored = False
    if launcher and get_system_key(saved_systems, '3ds', 'run') == launcher:
        previous_run = saved.get('run')
        if previous_run is None:
            remove_system_key(saved_systems, '3ds', 'run')
        else:
            set_system_run(saved_systems, '3ds', previous_run)
        previous_ext = saved.get('ext')
        if previous_ext is None:
            remove_system_key(saved_systems, '3ds', 'ext')
        else:
            set_system_key(saved_systems, '3ds', 'ext', previous_ext)
        restored = True
    for name in ('neroli-icon.png', 'neroli-tile.png', 'neroli-screen.png'):
        try:
            (tiles / 'images' / name).unlink()
        except OSError:
            pass
    try:
        (tiles / 'media' / 'box' / (APP_NAME + '.png')).unlink()
    except OSError:
        pass
    try:
        backup.unlink()
    except OSError:
        pass
    try:
        (dest / 'neroli-pre-remove').unlink()
    except OSError:
        pass
    return {'restored': restored, 'systems': str(saved_systems)}


def package_version(source: Path) -> str:
    for candidate in (source / 'VERSION', source / 'current'):
        try:
            text = candidate.read_text().strip()
        except OSError:
            continue
        if text:
            return text
    runtime = source / 'runtime'
    versions = sorted(p.name for p in runtime.iterdir() if p.is_dir()) if runtime.is_dir() else []
    if len(versions) == 1:
        return versions[0]
    raise RuntimeError('cannot tell the version inside ' + str(source))


def tile(dest: Path, version: str, assets: Path, tiles: Path) -> Path | None:
    """Write BananaOS's shared Apps-shelf entry: tiles/Neroli.sh, its
    pictures under tiles/images and its game line in tiles/gamelist.xml."""
    if not tiles.parent.exists():
        return None
    folder = tiles
    (folder / 'images').mkdir(parents=True, exist_ok=True)
    for source_name, tile_name in (('screen.png', 'neroli-screen.png'),):
        source = assets / source_name
        if source.is_file():
            shutil.copyfile(source, folder / 'images' / tile_name)
    for source_name in ('icon.png', 'screen.png'):
        source = assets / source_name
        if source.is_file():
            shutil.copyfile(source, dest / source_name)
    # The shelf art is one square, opaque picture (like GBA DS's): the menu
    # uses it for the row icon and the cart label, and its fit stays centred.
    tile_pic = assets / 'tile.png' if (assets / 'tile.png').is_file() else assets / 'box.png'
    if tile_pic.is_file():
        shutil.copyfile(tile_pic, folder / 'images' / 'neroli-icon.png')
        shutil.copyfile(tile_pic, folder / 'images' / 'neroli-tile.png')
        (folder / 'media' / 'box').mkdir(parents=True, exist_ok=True)
        shutil.copyfile(tile_pic, folder / 'media' / 'box' / (APP_NAME + '.png'))
    entry = folder / ENTRY
    entry.write_text('#!/bin/sh\n'
                     '# Neroli, written by the app\'s installer (an update writes it again)\n'
                     'R=%s\n'
                     'V=$(cat "$R/current" 2>/dev/null)\n'
                     'exec python3 "$R/runtime/$V/run.py"\n' % dest)
    entry.chmod(0o755)

    gl_path = folder / 'gamelist.xml'
    if gl_path.exists():
        try:
            tree = ET.parse(gl_path)
            root = tree.getroot()
        except ET.ParseError:
            root = ET.Element('gameList')
            tree = ET.ElementTree(root)
    else:
        root = ET.Element('gameList')
        tree = ET.ElementTree(root)
    for game in list(root.findall('game')):
        path = game.find('path')
        if path is not None and path.text in ('./' + ENTRY, ENTRY, './Azahar.sh', 'Azahar.sh'):
            root.remove(game)
    game = ET.SubElement(root, 'game')
    ET.SubElement(game, 'path').text = './' + ENTRY
    ET.SubElement(game, 'name').text = APP_NAME
    ET.SubElement(game, 'desc').text = DESC
    ET.SubElement(game, 'image').text = './images/neroli-icon.png'
    ET.SubElement(game, 'thumbnail').text = './images/neroli-tile.png'
    ET.SubElement(game, 'releasedate').text = '20261211T000000'
    ET.SubElement(game, 'developer').text = APP_DEVELOPER
    ET.SubElement(game, 'publisher').text = APP_DEVELOPER
    ET.SubElement(game, 'genre').text = 'Emulator'
    ET.SubElement(game, 'players').text = '1'
    if hasattr(ET, 'indent'):
        ET.indent(tree, space='\t')
    tmp = gl_path.with_suffix('.xml.tmp')
    tree.write(tmp, encoding='utf-8', xml_declaration=True)
    os.replace(tmp, gl_path)
    return folder


def install(source: Path, dest: Path, tiles: Path, version: str | None,
            skip_driver_check: bool, enable_shelf: bool = True,
            systems: Path = DEFAULT_SYSTEMS) -> dict:
    version = version or package_version(source)
    runtime = source / 'runtime' / version
    for name in RUNTIME_FILES:
        if not (runtime / name).is_file():
            raise RuntimeError('package is incomplete: runtime/%s/%s is missing' % (version, name))

    module = runtime / 'mali_kbase.ko'
    check = None
    if not skip_driver_check:
        check = compat.check(module)

    dest.mkdir(parents=True, exist_ok=True)
    target = dest / 'runtime' / version
    if target.exists():
        shutil.rmtree(target)
    shutil.copytree(runtime, target)

    previous = None
    try:
        previous = (dest / 'current').read_text().strip() or None
    except OSError:
        pass
    if previous and previous != version:
        (dest / 'previous').write_text(previous + '\n')
    (dest / 'current').write_text(version + '\n')

    for directory in ('save', 'system', 'config', 'logs', 'home', 'data'):
        (dest / 'userdata' / directory).mkdir(parents=True, exist_ok=True)

    tile_dir = tile(dest, version, target / 'assets', tiles)
    result = {'version': version, 'dest': str(dest), 'runtime': str(target),
              'driver': str(target), 'module': str(target / 'mali_kbase.ko'),
              'compat': check, 'tile': str(tile_dir) if tile_dir else None}
    if enable_shelf:
        result['3ds'] = enable_3ds(dest, systems)
    return result


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--setup', metavar='PACKAGE', help='the unpacked package to install')
    parser.add_argument('--dest', default=str(DEFAULT_DEST))
    parser.add_argument('--tiles',
                        help='tile folder (default: beside --dest when it ends in banana/neroli)')
    parser.add_argument('--version')
    parser.add_argument('--skip-driver-check', action='store_true',
                        help='skip the kernel/module compatibility check (tests only)')
    parser.add_argument('--no-3ds', action='store_true',
                        help='do not point the 3DS shelf at this install')
    parser.add_argument('--enable-3ds', action='store_true',
                        help='only (re)point the 3DS shelf at an installed runtime')
    parser.add_argument('--remove-3ds', action='store_true',
                        help='undo the 3DS shelf reference and listing pictures (Store remove)')
    parser.add_argument('--systems-conf',
                        help='systems.conf (default: beside --dest when it ends in banana/neroli)')
    args = parser.parse_args(argv)
    dest = Path(args.dest)
    tiles, systems = support_paths(dest)
    if args.tiles:
        tiles = Path(args.tiles)
    if args.systems_conf:
        systems = Path(args.systems_conf)
    try:
        if args.remove_3ds:
            result = remove_3ds(dest, systems, tiles)
            print(json.dumps(result, indent=2, sort_keys=True))
            return 0
        if args.enable_3ds:
            result = enable_3ds(dest, systems)
            print(json.dumps(result, indent=2, sort_keys=True))
            return 0
    except (OSError, RuntimeError) as exc:
        print(json.dumps({'error': str(exc)}, indent=2))
        return 1
    source = Path(args.setup).resolve() if args.setup else Path(__file__).resolve().parent.parent.parent
    try:
        result = install(source, dest, tiles, args.version,
                         args.skip_driver_check, not args.no_3ds, systems)
    except (OSError, RuntimeError) as exc:
        print(json.dumps({'error': str(exc)}, indent=2))
        return 1
    print(json.dumps(result, indent=2, sort_keys=True))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
