"""The AMD pipeline compile crash (TASK-223, docs/AMD-PIPELINE-CRASH.md).

Checks without a graphics card: the variant prober reads the renderer's files and names the fields right, and the pixel
shader has an early discard only in the variants that can reject a pixel, the shape AMD's compiler accepts.
"""

import importlib.util
import re
import struct
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SHADER = ROOT / 'native/hw_gs/shaders/hw_pixel_uber.frag'

spec = importlib.util.spec_from_file_location('probe_variants', ROOT / 'tools/pipeline_probe/probe_variants.py')
probe = importlib.util.module_from_spec(spec)
spec.loader.exec_module(probe)


class VariantFiles(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.addCleanup(self.folder.cleanup)
        self.path = Path(self.folder.name) / 'file.bin'
        self.keys = [tuple(range(33)), tuple(range(100, 133))]
        self.body = b''.join(struct.pack('<33I', *key) for key in self.keys)

    def test_reads_the_variant_list(self):
        self.path.write_bytes(b'GT4VARS1' + struct.pack('<QII', 7, 33, 2) + self.body)
        self.assertEqual(probe.read_variants(self.path), self.keys)

    def test_reads_the_quarantine(self):
        self.path.write_bytes(b'GT4GRD1\0' + struct.pack('<QIIIIII', 7, 0x1002, 0x73ff, 1, 33, 1, 2) + self.body)
        self.assertEqual(probe.read_quarantine(self.path), self.keys)

    def test_a_missing_quarantine_is_empty(self):
        self.assertEqual(probe.read_quarantine(self.path), [])

    def test_a_cut_or_foreign_file_is_refused(self):
        self.path.write_bytes(b'GT4VARS1' + struct.pack('<QII', 7, 33, 2) + self.body[:-4])
        with self.assertRaises(ValueError):
            probe.read_variants(self.path)
        self.path.write_bytes(b'another file, not a list')
        with self.assertRaises(ValueError):
            probe.read_variants(self.path)


class ShaderContract(unittest.TestCase):
    def setUp(self):
        self.source = SHADER.read_text(encoding='utf-8')

    def test_field_constants_match_the_shader(self):
        declared = dict((name, int(number)) for number, name in
                        re.findall(r'constant_id = (\d+)\) const uint SPEC_(\w+)', self.source))
        names = {'push': 'PUSH_WORD', 'aniso': 'MIP_ANISO'}
        for field, constant in probe.FIELDS:
            if constant is None:
                continue
            name = names.get(field) or re.sub(r'(?<!^)(?=[A-Z])', '_', field).upper()
            self.assertEqual(declared[name], constant, field)
        self.assertEqual(declared['EARLY_Z'], probe.EARLY_Z_CONSTANT)

    def test_early_discards_exist_only_when_the_variant_can_reject(self):
        """AMD's compiler crashes on a discard before the interlock that its optimiser proves can never happen."""
        start = self.source.index('bool rejected = false;')
        end = self.source.index('beginInvocationInterlockARB();', start)
        code = re.sub(r'\s+', ' ', re.sub(r'//[^\n]*', '', self.source[start:end]))
        sheen = 'if (SPEC_EARLY_Z == 3u) { if ((imageLoad(hw_frame, pixel).x >> 24) == 0u) discard; }'
        guarded = 'if (depth_can_reject || alpha_can_reject) { if (rejected) discard; }'
        self.assertEqual(code.count(sheen), 1)
        self.assertEqual(code.count(guarded), 1)
        self.assertEqual(len(re.findall(r'\bdiscard\b', code)), 2)
        # The guards are made of the variant's constants only, never of a value of the pixel.
        self.assertIn('const bool depth_can_reject = s.ztest != 0u && s.ztst >= HW_DEPTH_GEQUAL;', code)
        self.assertIn('const bool alpha_can_reject = s.ate != 0u && s.atst != 1u && s.afail == 0u;', code)


if __name__ == '__main__':
    unittest.main()
