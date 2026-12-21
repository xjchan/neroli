#!/usr/bin/env python3
"""Tests for the 3DS shelf wiring in neroli_update.py (temp files only)."""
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


with tempfile.TemporaryDirectory() as tmp:
    conf = Path(tmp) / 'systems.conf'
    conf.write_text('# the card\'s systems\n'
                    '[n64]\n'
                    'run = /usr/libexec/banana/run-retroarch mupen64plus_next %ROM%\n'
                    'perf = performance\n'
                    '\n'
                    '[3ds]\n'
                    '# Native ROM formats launch through the installed app.\n'
                    'name = Nintendo 3DS\n'
                    'run = /usr/libexec/banana/run-3ds %ROM%\n'
                    'perf = performance\n'
                    '\n'
                    '[psx]\n'
                    'run = /usr/libexec/banana/run-ps1 %ROM%\n')
    upd.set_system_run(conf, '3ds', '/data/banana/neroli/neroli-3ds %ROM%')
    text = conf.read_text()
    check('3ds run replaced', 'run = /data/banana/neroli/neroli-3ds %ROM%' in text)
    check('other systems kept', 'run-ps1' in text and 'mupen64plus_next' in text)
    check('comments kept', 'Native ROM formats launch through the installed app.' in text)
    check('name kept', 'name = Nintendo 3DS' in text)

    # a section without a run line gets one, before the next section
    conf.write_text('[3ds]\nname = Nintendo 3DS\n\n[psx]\nrun = x\n')
    upd.set_system_run(conf, '3ds', 'L %ROM%')
    text = conf.read_text()
    before, _, after = text.partition('[psx]')
    check('missing run inserted', 'run = L %ROM%' in before and before.index('[3ds]') < before.index('run = L'), text)

    # a file without the section gets one
    conf.write_text('[n64]\nrun = y\n')
    upd.set_system_run(conf, '3ds', 'L %ROM%')
    text = conf.read_text()
    check('missing section appended', '[3ds]\nrun = L %ROM%\n' in text, text)

    # the 3DS shelf lists cartridge dumps, never CIA installers
    dest = Path(tmp) / 'dest'
    dest.mkdir()
    upd.enable_3ds(dest, conf)
    text = conf.read_text()
    ext = next((line for line in text.splitlines() if line.startswith('ext = ')), '')
    check('3ds shelf extension omits cia', 'cia' not in ext.split(), ext)
    check('3ds shelf extension keeps cartridge formats',
          all(fmt in ext.split() for fmt in ('3ds', 'cci', 'cxi')), ext)
    check('3ds shelf launcher written', (dest / 'neroli-3ds').is_file())

    # A Store-installed app remembers the previous 3DS shelf reference and
    # restores it (and its listing pictures) when the Store removes it.
    shelf_dest = Path(tmp) / 'shelf-dest'
    shelf_conf = Path(tmp) / 'shelf-systems.conf'
    shelf_conf.write_text('[3ds]\nrun = /usr/libexec/banana/run-3ds %ROM%\next = sh\n\n[psx]\nrun = x\n')
    shelf_tiles = Path(tmp) / 'store'
    (shelf_tiles / 'images').mkdir(parents=True)
    (shelf_tiles / 'media' / 'box').mkdir(parents=True)
    (shelf_tiles / 'images' / 'neroli-icon.png').write_bytes(b'x')
    (shelf_tiles / 'media' / 'box' / 'Neroli.png').write_bytes(b'x')
    upd.enable_3ds(shelf_dest, shelf_conf)
    shelf_text = shelf_conf.read_text()
    check('shelf backup written', (shelf_dest / 'shelf-backup.json').is_file())
    check('pre remove script written', (shelf_dest / 'neroli-pre-remove').is_file())
    check('shelf points at Neroli launcher',
          'run = %s %%ROM%%' % (shelf_dest / 'neroli-3ds') in shelf_text, shelf_text)
    upd.remove_3ds(shelf_dest, shelf_conf, shelf_tiles)
    restored = shelf_conf.read_text()
    check('shelf reference restored',
          'run = /usr/libexec/banana/run-3ds %ROM%' in restored and 'ext = sh' in restored, restored)
    check('other systems survive removal', '[psx]\nrun = x' in restored, restored)
    check('listing pictures removed on Store remove',
          not (shelf_tiles / 'images' / 'neroli-icon.png').exists() and
          not (shelf_tiles / 'media' / 'box' / 'Neroli.png').exists())
    check('shelf backup removed', not (shelf_dest / 'shelf-backup.json').exists())

    # If another app took the shelf after ours, removal must not overwrite it.
    shelf_dest = Path(tmp) / 'shelf-dest-other'
    shelf_conf = Path(tmp) / 'shelf-systems-other.conf'
    shelf_conf.write_text('[3ds]\nrun = /usr/libexec/banana/run-3ds %ROM%\next = sh\n')
    upd.enable_3ds(shelf_dest, shelf_conf)
    upd.set_system_run(shelf_conf, '3ds', '/other/run-3ds %ROM%')
    upd.remove_3ds(shelf_dest, shelf_conf, shelf_tiles)
    check('another app shelf reference is left alone',
          'run = /other/run-3ds %ROM%' in shelf_conf.read_text(), shelf_conf.read_text())


sys.exit(1 if failures else 0)
