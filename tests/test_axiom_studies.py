import unittest
from pathlib import Path
from tempfile import TemporaryDirectory
from contextlib import chdir

from scripts.axiom.studies import study_plan


class RegisteredStudies(unittest.TestCase):
    def test_lookup_is_independent_of_working_directory(self):
        with TemporaryDirectory() as tmp, chdir(tmp):
            self.assertFalse(Path('experiments').exists())
            self.assertEqual(study_plan('scale_before'), study_plan('scale_after'))
            with self.assertRaisesRegex(ValueError, 'unknown reference study'):
                study_plan('../other')
