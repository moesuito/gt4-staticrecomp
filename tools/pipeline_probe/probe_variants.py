"""Compiles CoreGS 2.0 pipeline variants one per process and reports which ones end the driver (docs/AMD-PIPELINE-CRASH.md).

The variants come from the renderer's own files in a shader cache folder: `variants.bin` (every key the prepare compiled)
and `quarantine.bin` (the keys that ended it). Only interlock variants (rop word 0) are probed.

  python tools/pipeline_probe/probe_variants.py --probe <pipeline_probe.exe> --cache <shader cache folder> \
      --vert <hw_vertex_core2.spv> --frag <hw_pixel_uber_core2_interlock.spv> [--quarantined] [--early 0|1|2] \
      [--set Field=hex]... [--scales N] [--fuzz N --seed S] [--repeat N] [--jobs N] [--extra <probe option>]... [--json <out>]
"""

import argparse
import collections
import concurrent.futures
import json
import random
import struct
import subprocess
import sys
from pathlib import Path

# The key's words in order (core2_gpu.cpp kSpecFields) with the specialization constant id of each.
FIELDS = (('Format', 1), ('Fba', 3), ('Dither', 4), ('Ate', 7), ('Atst', 8), ('Afail', 9), ('DateOn', 11), ('Datm', 12),
          ('Ztest', 13), ('Ztst', 14), ('Zmsk', 15), ('Zformat', 16), ('BlendOn', 17), ('Pabe', 18), ('BlendA', 19),
          ('BlendB', 20), ('BlendC', 21), ('BlendD', 22), ('Colclamp', 24), ('TexOn', 25), ('Tfx', 26), ('Tcc', 27),
          ('TexelKind', 28), ('Aem', 31), ('FogOn', 32), ('TexFst', 36), ('TexLinear', 37), ('WrapS', 38), ('WrapT', 39),
          ('KeepTopByte', 48), ('push', 100), ('aniso', 101), ('rop', None))
EARLY_Z_CONSTANT = 103
KEY_WORDS = len(FIELDS)
INDEX = {name: i for i, (name, _) in enumerate(FIELDS)}


def split_keys(data, start, words, count, name):
    if words != KEY_WORDS or len(data) != start + 4 * words * count:
        raise ValueError(f'{name}: not a list of {KEY_WORDS}-word keys')
    return [struct.unpack_from(f'<{words}I', data, start + 4 * words * i) for i in range(count)]


def read_variants(path):
    data = Path(path).read_bytes()
    if data[:8] != b'GT4VARS1':
        raise ValueError(f'{path}: not a variant list')
    words, count = struct.unpack_from('<II', data, 16)
    return split_keys(data, 24, words, count, path)


def read_quarantine(path):
    path = Path(path)
    if not path.is_file():
        return []
    data = path.read_bytes()
    if data[:8] != b'GT4GRD1\0':
        raise ValueError(f'{path}: not a guard file')
    words, _flags, count = struct.unpack_from('<III', data, 28)
    return split_keys(data, 40, words, count, path)


def describe(key):
    return ' '.join(f'{name}={value:x}' for (name, _), value in zip(FIELDS, key) if value)


def command(options, key):
    line = [str(options.probe), '--vert', str(options.vert), '--frag', str(options.frag)]
    for (_, constant), value in zip(FIELDS, key):
        if constant is not None:
            line += ['--spec', f'{constant}={value:x}']
    return line + ['--spec', f'{EARLY_Z_CONSTANT}={options.early:x}'] + options.extra


def probe(options, key):
    try:
        done = subprocess.run(command(options, key), capture_output=True, text=True, timeout=options.timeout, check=False)
    except subprocess.TimeoutExpired:
        return 'timeout'
    return done.stdout.strip() or f'exit {done.returncode} {done.stderr.strip()}'


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--probe', type=Path, required=True)
    parser.add_argument('--cache', type=Path, required=True)
    parser.add_argument('--vert', type=Path, required=True)
    parser.add_argument('--frag', type=Path, required=True)
    parser.add_argument('--quarantined', action='store_true', help='only the quarantined keys')
    parser.add_argument('--early', type=int, default=2, help='SPEC_EARLY_Z (2 = the renderer default)')
    parser.add_argument('--set', action='append', default=[], metavar='FIELD=HEX', help='override a field of every key')
    parser.add_argument('--scales', type=int, default=0, metavar='N', help='every sampled target at render scales 1..N')
    parser.add_argument('--fuzz', type=int, default=0, metavar='N', help='N random mixes of the known field values instead')
    parser.add_argument('--seed', type=int, default=1)
    parser.add_argument('--repeat', type=int, default=1)
    parser.add_argument('--jobs', type=int, default=6)
    parser.add_argument('--timeout', type=float, default=120)
    parser.add_argument('--extra', action='append', default=[])
    parser.add_argument('--json', type=Path)
    parser.add_argument('--quiet', action='store_true', help='totals only')
    options = parser.parse_args()

    quarantined = read_quarantine(options.cache / 'quarantine.bin')
    keys = list(quarantined) if options.quarantined else list(dict.fromkeys(
        quarantined + read_variants(options.cache / 'variants.bin')))
    keys = [key for key in keys if key[INDEX['rop']] == 0]
    for change in options.set:
        name, value = change.split('=')
        keys = [key[:INDEX[name]] + (int(value, 16),) + key[INDEX[name] + 1:] for key in keys]
    if options.scales:
        # A target sampled at the render scale carries the scale in the low bits of the push word (bit 24 set).
        push = INDEX['push']
        keys = [key[:push] + (key[push] & ~0xFFFFF | scale,) + key[push + 1:] if key[push] & 0x01000000 else key
                for key in keys for scale in range(1, options.scales + 1)]
    keys = list(dict.fromkeys(keys))
    if options.fuzz:
        # New combinations: each field takes the value it has in a random known key. Not all are states GT4 draws.
        source, chance = list(keys), random.Random(options.seed)
        mixed = {tuple(chance.choice(source)[i] for i in range(KEY_WORDS)) for _ in range(options.fuzz)}
        keys = [key for key in mixed if key not in set(source)]

    results = collections.defaultdict(list)
    with concurrent.futures.ThreadPoolExecutor(options.jobs) as pool:
        pending = [(key, pool.submit(probe, options, key)) for key in keys for _ in range(options.repeat)]
        for key, future in pending:
            results[key].append(future.result())
    bad = {key: runs for key, runs in results.items() if any(not run.startswith('ok') for run in runs)}
    if not options.quiet:
        for key, runs in bad.items():
            print(f'{sum(not run.startswith("ok") for run in runs)}/{len(runs)}',
                  '; '.join(sorted({run for run in runs if not run.startswith("ok")})), '|', describe(key),
                  '' if key in quarantined else '| (not quarantined)')
    compile_times = [float(run.split()[1]) for runs in results.values() for run in runs if run.startswith('ok')]
    slowest = f', slowest ok {max(compile_times):.0f} ms' if compile_times else ''
    print(f'{len(keys)} variants, {len(bad)} with a crash or error{slowest}')
    if options.json:
        options.json.write_text(json.dumps([{'key': [f'{word:x}' for word in key], 'fields': describe(key), 'runs': runs}
                                            for key, runs in results.items()], indent=1) + '\n', encoding='utf-8')
    return 0


if __name__ == '__main__':
    sys.exit(main())
