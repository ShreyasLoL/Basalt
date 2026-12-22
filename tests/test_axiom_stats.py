import unittest
from scripts.axiom.stats import describe, correlation, paired, serial, hhi


class Inference(unittest.TestCase):
    def test_distribution_and_missing(self):
        d = describe([1,None,2,3,4,float('inf')])
        self.assertEqual((d['median'],d['iqr'],d['missing']), (2.5,1.5,2))
        self.assertAlmostEqual(d['variance'],5/3)
        self.assertIsNone(describe([])['median'])
        self.assertIsNone(describe([1])['sd'])
        self.assertEqual(hhi([2,2]),.5)
        self.assertIsNone(hhi([0]))

    def test_pairing_and_constant_series(self):
        x = dict.fromkeys(range(6), 4)
        self.assertIsNone(paired(x,x)['mean_ci95'])
        out = paired(x,{i:i+4 for i in range(1,6)})
        self.assertEqual(out['missing'],1)
        self.assertEqual(out['mean'],3)
        lo, hi = out['mean_ci95']
        self.assertTrue(lo < 3 < hi)
        self.assertEqual(out,paired(x,{i:i+4 for i in reversed(range(1,6))}))

    def test_correlations_are_descriptive(self):
        self.assertEqual(correlation([0,None,1,2],[4,8,3,2]),dict(n=3,pearson=-1))
        self.assertIsNone(serial([0,0,0,0])['lag']['pearson'])
        self.assertIsNone(serial([])['lag']['pearson'])
        missing = serial([0.1, None, -0.1, float('nan'), 0.2])
        self.assertEqual(missing['returns']['n'], 3)
        self.assertEqual(missing['outside_three_sd'], 0.0)
