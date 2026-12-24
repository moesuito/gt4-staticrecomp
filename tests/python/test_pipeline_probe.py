"""The AMD pipeline compile crash (TASK-223, docs/AMD-PIPELINE-CRASH.md).

Checks without a graphics card: the variant prober reads the renderer's files and names the fields right, and the pixel
shader keeps ONE discard among its early rejections, the shape AMD's compiler accepts.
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

    def test_one_discard_between_the_first_early_rejection_and_the_interlock(self):
        start = self.source.index('bool rejected = false;')
        end = self.source.index('beginInvocationInterlockARB();', start)
        code = re.sub(r'//[^\n]*', '', self.source[start:end])
        # The road sheen's exit (SPEC_EARLY_Z 3) exists in the plain module's variants only.
        code, sheen = re.subn(r'if \(SPEC_EARLY_Z == 3u &&[^;]*discard;', '', code)
        self.assertEqual(sheen, 1)
        self.assertEqual(re.findall(r'\bdiscard\b', code), ['discard'])
        self.assertIn('if (rejected) discard;', code)


if __name__ == '__main__':
    unittest.main()
