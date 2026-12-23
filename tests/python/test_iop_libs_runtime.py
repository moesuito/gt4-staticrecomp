"""scripts/prepare_iop_libs_runtime.py: cancelled IOP alarms are erased (issues #247, #264, #290).

The tests run on a synthetic donor with the edit point, so they need no private/ checkout; the last test derives the real
pinned donor and compares it with the pin when it is present.
"""
import hashlib
import json
import os
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts'))
import prepare_iop_libs_runtime as iop_libs  # noqa: E402

ASSETS = Path(os.environ.get('GT4_ASSETS_ROOT', ROOT))
PIN = ROOT / 'docs/inputs/slice426-iop-libs-runtime.json'
SYNTHETIC_DONOR = '// before\n' + ''.join(old for _, old, _ in iop_libs.EDITS) + '// after\n'


class IopLibsRuntimeTests(unittest.TestCase):
    def test_cancelled_alarms_are_erased(self):
        derived = iop_libs.derive(SYNTHETIC_DONOR)
        self.assertIn('std::erase_if(g_alarms', derived)
        self.assertNotIn('active = false', derived)

    def test_overlay_reverses_to_the_donor(self):
        self.assertEqual(iop_libs.remove_overlay(iop_libs.derive(SYNTHETIC_DONOR)), SYNTHETIC_DONOR)

    def test_unknown_or_repeated_donor_text_is_refused(self):
        with self.assertRaises(ValueError):
            iop_libs.derive('// not the donor iop/libs.cpp\n')
        with self.assertRaises(ValueError):
            iop_libs.derive(SYNTHETIC_DONOR * 2)

    def test_output_must_stay_in_private_and_the_donor_hash_is_checked(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            with self.assertRaisesRegex(ValueError, 'private'):
                iop_libs.prepare(root / 'outside', root)
            donor = root / 'private/references/ps2-web-recomp' / iop_libs.DONOR_LIBS
            donor.parent.mkdir(parents=True)
            donor.write_text(SYNTHETIC_DONOR, encoding='utf-8')
            with self.assertRaisesRegex(ValueError, 'differs from the pinned version'):
                iop_libs.prepare(root / 'private/capsule', root)

    def test_the_real_donor_gives_the_pinned_capsule(self):
        if not (ASSETS / 'private/references/ps2-web-recomp' / iop_libs.DONOR_LIBS).exists():
            self.skipTest('donor not present')
        pin = {Path(entry['path']).name: entry['sha256'] for entry in json.loads(PIN.read_text(encoding='utf-8'))['files']}
        with tempfile.TemporaryDirectory(dir=ASSETS / 'private') as folder:
            iop_libs.prepare(Path(folder) / 'capsule', ASSETS)
            written = {path.name: hashlib.sha256(path.read_bytes()).hexdigest() for path in (Path(folder) / 'capsule').iterdir()}
        self.assertEqual(written, pin)


if __name__ == '__main__':
    unittest.main()
