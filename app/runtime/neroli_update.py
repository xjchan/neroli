#!/usr/bin/env python3
"""Install or update the Neroli app runtime.

The Store runs this as the app's own installer when it installs a release:

    python3 neroli_update.py --setup <unpacked package> --dest /data/banana/neroli

It also does hand installs from a checkout.  It checks that the Mali kernel
module (bundled or borrowed from EasyCast) matches the running kernel, copies
the version's runtime directory into <dest>/runtime/<version>, moves <dest>/current
to it and writes the tile on the menu's Apps shelf.  On a real install, an old
/data/banana/azahar/userdata is copied into <dest>/userdata once; existing files
are never overwritten.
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
LEGACY_DEST = Path('/data/banana/azahar')
STORE_DEST = Path('/storage/banana/neroli')
DEFAULT_TILES = Path('/data/store/tiles')
DEFAULT_SYSTEMS = Path('/data/banana/systems.conf')
DEFAULT_PEEL = Path('/data/peel')
IMAGE_3DS_RUN = '/usr/libexec/banana/run-3ds %ROM%'
SHELF_LAUNCHER = 'neroli-3ds'
MIGRATION_MARKER = '.peel-migrated'
LEGACY_MARKER = '.azahar-migrated'
LEGACY_TILE_NAME = 'azahar'
TILE_NAME = 'neroli'  # the tile folder the Store maps /storage/.config/rocknixds/apps/neroli to
ENTRY = 'Neroli.sh'
APP_NAME = 'Neroli'
APP_DEVELOPER = 'Neroli'
DESC = ('Neroli: Nintendo 3DS games through the Mali Vulkan driver instead of Panfrost: '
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


def module_in(runtime: Path, driver: Path | None) -> Path | None:
    """The kernel module that the installed app will prefer.

    A module packaged in the runtime directory wins over the one in the
    userspace driver directory; this mirrors run.py's search order.
    """
    module = runtime / 'mali_kbase.ko'
    if module.is_file():
        return module
    if driver is not None:
        module = driver / 'mali_kbase.ko'
        if module.is_file():
            return module
    return None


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
                    '# BananaOS 3DS launcher: the installed Neroli runtime for the game the menu started.\n'
                    '# Written by the app\'s installer (neroli_update.py); an update writes it again.\n'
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


def _copy_missing(source: Path, target: Path) -> int:
    copied = 0
    for root, _dirs, files in os.walk(source):
        rel = Path(root).relative_to(source)
        out = target / rel
        out.mkdir(parents=True, exist_ok=True)
        for name in files:
            src = Path(root) / name
            dst = out / name
            if not dst.exists():
                shutil.copy2(src, dst)
                copied += 1
    return copied


def migrate_legacy(dest: Path, legacy: Path | None = None) -> dict:
    """Copy an old /data/banana/azahar userdata tree into the Neroli root.

    Only runs for the real install path, never for a --dest test directory.
    Existing files in the new tree are never overwritten.
    """
    if legacy is None:
        legacy = LEGACY_DEST
    if legacy == dest or not legacy.is_dir():
        return {'skipped': 'no legacy install'}
    old_user = legacy / 'userdata'
    if not old_user.is_dir():
        return {'from': str(legacy), 'skipped': 'no legacy userdata'}
    dest.mkdir(parents=True, exist_ok=True)
    new_user = dest / 'userdata'
    moved = False
    copied = 0
    if not new_user.exists() or not any(new_user.iterdir()):
        if new_user.exists():
            new_user.rmdir()
        shutil.copytree(old_user, new_user)
        copied = sum(1 for p in new_user.rglob('*') if p.is_file())
    else:
        copied = _copy_missing(old_user, new_user)
    old_conf = new_user / 'config' / 'azahar.conf'
    new_conf = new_user / 'config' / 'neroli.conf'
    if old_conf.exists():
        if not new_conf.exists():
            old_conf.replace(new_conf)
        else:
            old_conf.unlink()
    new_user.mkdir(parents=True, exist_ok=True)
    (new_user / LEGACY_MARKER).write_text('migrated from %s, moved=%s, copied=%d\n' %
                                         (legacy, moved, copied))
    return {'from': str(legacy), 'moved': moved, 'copied': copied,
            'userdata': str(new_user)}


def cleanup_legacy(tiles: Path, tile_dir: Path | None, legacy: Path | None = None) -> dict:
    """Remove the old azahar tile and runtime after the Neroli tile exists."""
    if legacy is None:
        legacy = LEGACY_DEST
    removed = []
    if tile_dir is not None:
        for name in (LEGACY_TILE_NAME, 'neroli'):
            old_tile = tiles / name
            if old_tile.is_dir() and old_tile != tile_dir:
                try:
                    shutil.rmtree(old_tile)
                    removed.append(str(old_tile))
                except OSError:
                    pass
    if legacy.is_dir() and legacy != DEFAULT_DEST:
        try:
            shutil.rmtree(legacy)
            removed.append(str(legacy))
        except OSError:
            pass
    return {'removed': removed}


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
            systems: Path = DEFAULT_SYSTEMS, peel: Path = DEFAULT_PEEL,
            legacy: Path | None = None) -> dict:
    version = version or package_version(source)
    runtime = source / 'runtime' / version
    for name in ('neroli', 'neroli_vk.so', 'run.py', 'compat.py', 'neroli-icons.py'):
        if not (runtime / name).is_file():
            raise RuntimeError('package is incomplete: runtime/%s/%s is missing' % (version, name))

    drivers = drivers_in(source)
    driver = drivers[0] if drivers else None
    module = module_in(runtime, driver)
    if not skip_driver_check:
        if driver is None:
            raise RuntimeError('no Mali userspace driver (lib/mali.json) installed; install EasyCast first')
        if module is None:
            raise RuntimeError('no Mali kernel module (mali_kbase.ko) in the package or driver')
    check = None
    if module is not None:
        check = compat.check(module)
        if driver is not None and driver != source:
            check['borrowed_from'] = str(driver)

    legacy_info = migrate_legacy(dest, legacy) if legacy else {'skipped': 'test install'}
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
              'driver': str(driver) if driver else None,
              'module': str(module) if module else None, 'compat': check,
              'tile': str(tile_dir) if tile_dir else None}
    if enable_shelf:
        result['3ds'] = enable_3ds(dest, systems)
        result['peel'] = migrate_peel(dest, peel)
    result['legacy'] = legacy_info
    result['legacy_cleanup'] = cleanup_legacy(tiles, tile_dir, legacy) if legacy else {'removed': []}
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
        dest = Path(args.dest)
        legacy = LEGACY_DEST if dest in (DEFAULT_DEST, STORE_DEST) else None
        result = install(source, dest, Path(args.tiles), args.version,
                         args.skip_driver_check, not args.no_3ds, systems, peel, legacy)
    except (OSError, RuntimeError) as exc:
        print(json.dumps({'error': str(exc)}, indent=2))
        return 1
    print(json.dumps(result, indent=2, sort_keys=True))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
