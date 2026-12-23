"""Derive the IOP library source whose cancelled alarms are forgotten (issues #247, #264, #290: the game slows down with a wheel).

The donor's CancelAlarm only marks an alarm inactive, and an inactive alarm is never erased, not even when its time comes. Every
SetAlarm/CancelAlarm pair therefore leaves an entry behind, and each CancelAlarm walks all of them. The game's USB driver sets
and cancels an alarm for its transfers, so with the virtual Driving Force Pro plugged in the list grows for as long as the game
runs and every frame costs more. The derived runtime/src/iop/libs.cpp erases a cancelled alarm at once. The guest sees the same
thing: a cancelled alarm never fires, and its pending event finds no alarm and does nothing, as before.

Overlay sections are anchored on unique donor text. Removing them must restore the normalized input, as
scripts/prepare_perf_runtime.py checks for its overlays.

usage: prepare_iop_libs_runtime.py <fresh output folder under private/> [--assets-root <checkout>]
Writes libs.cpp and runtime.json (with the derived file's SHA-256, which CMake checks: GT4_IOP_LIBS_RUNTIME_SOURCE).
"""

import argparse
import hashlib
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DONOR_LIBS = 'runtime/src/iop/libs.cpp'
DONOR_LIBS_SHA256 = '768d67abea4d1bc2ee61d0da12e2198e9dcc1f617a553631aaf4bafebe7b40ff'

# (name, donor text, derived text), each found exactly once.
EDITS = [
    ('cancel_alarm',
     '        for (auto &[k, a] : g_alarms)\n'
     '            if (a.handler == arg(c, 0) && a.arg == arg(c, 1)) a.active = false;\n',
     '        // Issue #264: erased at once. The donor kept every cancelled alarm and walked them all here.\n'
     '        std::erase_if(g_alarms, [&c](const auto &entry) {\n'
     '            return entry.second.handler == arg(c, 0) && entry.second.arg == arg(c, 1);\n'
     '        });\n'),
]


def derive(source):
    """The derived text of a normalized (LF) donor text. Refuses a text where an edit point is missing or repeated."""
    for name, old, new in EDITS:
        if source.count(old) != 1:
            raise ValueError(f'{name}: the edit point must appear exactly once in the donor source')
        source = source.replace(old, new)
    return source


def remove_overlay(derived):
    for name, old, new in reversed(EDITS):
        if derived.count(new) != 1:
            raise ValueError(f'{name}: the derived source lacks this edit')
        derived = derived.replace(new, old)
    return derived


def read_donor(assets_root):
    raw = (assets_root / 'private/references/ps2-web-recomp' / DONOR_LIBS).read_bytes()
    if hashlib.sha256(raw).hexdigest() != DONOR_LIBS_SHA256:
        raise ValueError(f'Donor source differs from the pinned version: {DONOR_LIBS}')
    return raw.decode('utf-8').replace('\r\n', '\n')


def prepare(output, assets_root=None):
    assets_root = Path(assets_root or ROOT).resolve()
    output = Path(output).resolve()
    private = assets_root / 'private'
    if not output.is_relative_to(private) or output == private:
        raise ValueError('Derived donor code must stay inside the assets checkout private/')
    source = read_donor(assets_root)
    derived = derive(source)
    if remove_overlay(derived) != source:
        raise ValueError('IOP library overlay does not reverse to the donor input')
    output.mkdir(parents=True, exist_ok=False)
    (output / 'libs.cpp').write_text(derived, encoding='utf-8', newline='\n')
    receipt = {
        'schema_version': 1,
        'donor_source': DONOR_LIBS,
        'donor_sha256': DONOR_LIBS_SHA256,
        'libs_sha256': hashlib.sha256(derived.encode('utf-8')).hexdigest(),
        'overlay': 'issue #264: CancelAlarm erases the alarm instead of keeping it inactive for ever',
        'tool': 'scripts/prepare_iop_libs_runtime.py',
    }
    (output / 'runtime.json').write_text(json.dumps(receipt, indent=2) + '\n', encoding='utf-8', newline='\n')
    return receipt


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('output', type=Path)
    parser.add_argument('--assets-root', type=Path)
    options = parser.parse_args()
    print(json.dumps(prepare(options.output, options.assets_root), indent=2))
