import unittest
from scripts.axiom.compare import compare, prices
from scripts.axiom.stats import serial


class PrintStudy(unittest.TestCase):
    def test_offline_alignment(self):
        metrics = serial([0,1,-.5])
        report = dict(schema=1,kind='axiom',selected=0,collection='study',runs=[dict(state='state')],
                      detail=dict(markets={'1':dict(metrics=metrics)}))
        raw = b'sequence,price\n3,10\n4,10\n5,20\n8,10\n'
        out = compare(report,raw,'1','Synthetic fixture')
        self.assertEqual(out['simulated'], out['observed'])
        self.assertEqual(out['observed']['returns']['n'],3)
        self.assertIsNone(serial([0]*5)['outside_three_sd'])
        self.assertEqual(serial([0]*19+[1])['outside_three_sd'], .05)

    def test_invalid_observations(self):
        for tail in ('', '1,0', '2,10\n1,15', '2,10\n2,20', '3,-2', '3,=4+5'):
            with self.assertRaises(ValueError):
                prices(('sequence,price\n'+tail).encode())
