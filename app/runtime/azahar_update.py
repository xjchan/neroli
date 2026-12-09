#!/usr/bin/env python3
"""Install or update the Azahar app runtime.

The Store runs this as the app's own installer when it installs a release:

    python3 azahar_update.py --setup <unpacked package> --dest /data/banana/azahar

It also does hand installs from a checkout.  It checks that the Mali kernel
module (bundled or borrowed from EasyCast) matches the running kernel, copies
the version's runtime directory into <dest>/runtime/<version>, moves <dest>/current
to it and writes the tile on the menu's Apps shelf.  Saves and settings in
<dest>/userdata are never touched.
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

DEFAULT_DEST = Path('/data/banana/azahar')
DEFAULT_TILES = Path('/data/store/tiles')
DEFAULT_SYSTEMS = Path('/data/banana/systems.conf')
DEFAULT_PEEL = Path('/data/peel')
IMAGE_3DS_RUN = '/usr/libexec/banana/run-3ds %ROM%'
SHELF_LAUNCHER = 'azahar-3ds'
MIGRATION_MARKER = '.peel-migrated' 
TILE_NAME = 'azahar'  # the tile folder the Store maps /storage/.config/rocknixds/apps/azahar to
ENTRY = 'Azahar.sh'
APP_NAME = 'Azahar'
DESC = ('Nintendo 3DS games through the Mali Vulkan driver instead of Panfrost: '
        'both screens, touch and sound.  Put games in roms/3ds.')
TILE_FILES = ('icon.png', 'screen.png')


def drivers_in(root: Path) -> list[Path]:
    """Directories holding a Mali module and ICD: the package itself, then EasyCast."""
    found = []
    if (root / 'mali_kbase.ko').is_file() and (root / 'lib/mali.json').is_file():
        found.append(root)
    easycast = Path('/data/banana/easycast')
    try:
        version = (easycast / 'current').read_text().strip()
        if (easycast / 'runtime' / version / 'mali_kbase.ko').is_file():
            found.append(easycast / 'runtime' / version)
    except OSError:
        pass
    if Path('/data/vendor-gpu/easycast/mali_kbase.ko').is_file():
        found.append(Path('/data/vendor-gpu/easycast'))
    return found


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


def shelf_launcher(dest: Path) -> Path:
    """The stable launcher the 3DS shelf's `run` line points at."""
    path = dest / SHELF_LAUNCHER
    path.write_text('#!/bin/sh\n'
                    '# BananaOS 3DS launcher: the installed Azahar runtime for the game the menu started.\n'
                    '# Written by the app\'s installer (azahar_update.py); an update writes it again.\n'
                    'R=%s\n'
                    'V=$(cat "$R/current" 2>/dev/null)\n'
                    '[ -f "$R/runtime/$V/run.py" ] || V=$(cat "$R/previous" 2>/dev/null)\n'
                    'exec python3 "$R/runtime/$V/run.py" "$@"\n' % dest)
    path.chmod(0o755)
    return path


def enable_3ds(dest: Path, systems: Path) -> dict:
    launcher = shelf_launcher(dest)
    set_system_run(systems, '3ds', str(launcher) + ' %ROM%')
    # The image's shelf lists only Pocket Native .sh files on the 3DS system;
    # add the native dumps so they appear and come to this app (run.py sends a
    # .sh back to the image's run-3ds, which is its Pocket Native launcher).
    set_system_key(systems, '3ds', 'ext', '3ds cci cxi cia 3dsx zcci sh')
    return {'launcher': str(launcher), 'systems': str(systems)}


def revert_3ds(systems: Path) -> dict:
    set_system_run(systems, '3ds', IMAGE_3DS_RUN)
    set_system_key(systems, '3ds', 'ext', 'sh')
    return {'systems': str(systems), 'run': IMAGE_3DS_RUN, 'ext': 'sh'}


def migrate_peel(dest: Path, peel: Path = DEFAULT_PEEL) -> dict:
    """Copy Peel's saves/system files the app does not have yet.

    Never overwrites an existing app file, and runs once (the marker file), so
    an update cannot put old Peel data over newer in-app saves.
    """
    marker = dest / 'userdata' / MIGRATION_MARKER
    if marker.exists():
        return {'skipped': 'already migrated'}
    copied = 0
    for sub in ('save', 'system'):
        source = peel / sub
        if not source.is_dir():
            continue
        for root, _dirs, files in os.walk(source):
            rel = Path(root).relative_to(source)
            target = dest / 'userdata' / sub / rel
            target.mkdir(parents=True, exist_ok=True)
            for name in files:
                src = Path(root) / name
                dst = target / name
                if not dst.exists():
                    shutil.copy2(src, dst)
                    copied += 1
    marker.parent.mkdir(parents=True, exist_ok=True)
    marker.write_text('peel copy: %d files\n' % copied)
    return {'files': copied, 'from': str(peel)}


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
    if not tiles.parent.exists():
        return None
    folder = tiles / TILE_NAME
    (folder / 'images').mkdir(parents=True, exist_ok=True)
    for name in TILE_FILES:
        source = assets / name
        if source.is_file():
            shutil.copyfile(source, folder / 'images' / name)
    entry = folder / ENTRY
    entry.write_text('#!/bin/sh\n'
                     '# Azahar, written by the app\'s installer (an update writes it again)\n'
                     'R=%s\n'
                     'V=$(cat "$R/current" 2>/dev/null)\n'
                     'exec python3 "$R/runtime/$V/run.py" "$@"\n' % dest)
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
        if path is not None and path.text in ('./' + ENTRY, ENTRY):
            root.remove(game)
    game = ET.SubElement(root, 'game')
    ET.SubElement(game, 'path').text = './' + ENTRY
    ET.SubElement(game, 'name').text = APP_NAME
    ET.SubElement(game, 'desc').text = DESC
    if (folder / 'images' / 'icon.png').is_file():
        ET.SubElement(game, 'image').text = './images/icon.png'
    if (folder / 'images' / 'screen.png').is_file():
        ET.SubElement(game, 'thumbnail').text = './images/screen.png'
    ET.SubElement(game, 'developer').text = 'BananaOS'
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
            systems: Path = DEFAULT_SYSTEMS, peel: Path = DEFAULT_PEEL) -> dict:
    version = version or package_version(source)
    runtime = source / 'runtime' / version
    for name in ('vk_kms', 'azahar_vk.so', 'run.py', 'compat.py'):
        if not (runtime / name).is_file():
            raise RuntimeError('package is incomplete: runtime/%s/%s is missing' % (version, name))

    drivers = drivers_in(source)
    driver = drivers[0] if drivers else None
    if driver is None and not skip_driver_check:
        raise RuntimeError('no Mali driver (mali_kbase.ko) bundled or installed; install EasyCast first')
    check = None
    if driver is not None:
        check = compat.check(driver / 'mali_kbase.ko')
        if driver != source:
            check['borrowed_from'] = str(driver)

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
              'driver': str(driver) if driver else None, 'compat': check,
              'tile': str(tile_dir) if tile_dir else None}
    if enable_shelf:
        result['3ds'] = enable_3ds(dest, systems)
        result['peel'] = migrate_peel(dest, peel)
    return result


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--setup', metavar='PACKAGE', help='the unpacked package to install')
    parser.add_argument('--dest', default=str(DEFAULT_DEST))
    parser.add_argument('--tiles', default=str(DEFAULT_TILES))
    parser.add_argument('--version')
    parser.add_argument('--skip-driver-check', action='store_true')
    parser.add_argument('--no-3ds', action='store_true',
                        help='do not point the 3DS shelf at this install')
    parser.add_argument('--enable-3ds', action='store_true',
                        help='only (re)point the 3DS shelf at an installed runtime')
    parser.add_argument('--revert-3ds', action='store_true',
                        help='point the 3DS shelf back at the image launcher')
    parser.add_argument('--systems-conf', default=str(DEFAULT_SYSTEMS))
    parser.add_argument('--peel', default=str(DEFAULT_PEEL))
    args = parser.parse_args(argv)
    systems = Path(args.systems_conf)
    peel = Path(args.peel)
    try:
        if args.revert_3ds:
            result = revert_3ds(systems)
            print(json.dumps(result, indent=2, sort_keys=True))
            return 0
        if args.enable_3ds:
            result = enable_3ds(Path(args.dest), systems)
            result['peel'] = migrate_peel(Path(args.dest), peel)
            print(json.dumps(result, indent=2, sort_keys=True))
            return 0
    except (OSError, RuntimeError) as exc:
        print(json.dumps({'error': str(exc)}, indent=2))
        return 1
    source = Path(args.setup).resolve() if args.setup else Path(__file__).resolve().parent.parent.parent
    try:
        result = install(source, Path(args.dest), Path(args.tiles), args.version,
                         args.skip_driver_check, not args.no_3ds, systems, peel)
    except (OSError, RuntimeError) as exc:
        print(json.dumps({'error': str(exc)}, indent=2))
        return 1
    print(json.dumps(result, indent=2, sort_keys=True))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
