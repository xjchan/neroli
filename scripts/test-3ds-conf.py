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

sys.exit(1 if failures else 0)
