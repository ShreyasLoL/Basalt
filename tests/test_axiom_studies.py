import unittest
from pathlib import Path
from tempfile import TemporaryDirectory
from contextlib import chdir

from scripts.axiom.studies import expected_failure, study_plan


class RegisteredStudies(unittest.TestCase):
    def test_capacity_probe_requires_the_exact_terminal_failure(self):
        current = 'ValueError ORDER_CAPACITY at step 20108'
        legacy = 'ValueError prior cycle\r\n{"kind":"failed","reason":"ORDER_CAPACITY","step":20108}\r\n'
        for reason in (current, legacy):
            self.assertTrue(expected_failure('capacity', reason))
            self.assertFalse(expected_failure('validation', reason))
            self.assertFalse(expected_failure('capacity', reason.replace('20108', '201080')))
        self.assertFalse(expected_failure('capacity', legacy + 'unrelated error'))
        self.assertFalse(expected_failure('capacity', ''))

    def test_lookup_is_independent_of_working_directory(self):
        with TemporaryDirectory() as tmp, chdir(tmp):
            self.assertFalse(Path('experiments').exists())
            self.assertEqual(study_plan('scale_before'), study_plan('scale_after'))
            with self.assertRaisesRegex(ValueError, 'unknown reference study'):
                study_plan('../other')
