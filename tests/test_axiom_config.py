import unittest
from scripts.axiom.config import expand, decode, partition


class Plans(unittest.TestCase):
    def setUp(self):
        self.plan = dict(schema=1, seeds=[0, 2**64-1], cases=[dict(name='steady')])

    def test_rejects_ambiguous_values(self):
        for bad in ('{"x":1,"x":2}', '[NaN]', '3.0'):
            with self.assertRaises(ValueError):
                decode(bad)
        for override in (dict(steps=True), dict(steps=0), dict(firm=4), dict(risk=-1),
                         dict(pause_steps=1), dict(variable=1), dict(quiet=True, fees=10),
                         dict(traders=9987, fees=1), dict(steps=100000, sample=1)):
            with self.assertRaises(ValueError):
                expand(self.plan | dict(base=override))

    def test_operating_history_and_allocation_admission(self):
        for settings in (dict(steps=300030,traders=25,sample=600),
                         dict(maker_weight=0,styles=[2])):
            with self.assertRaises(ValueError):
                expand(self.plan | dict(base=settings))
        custom = dict(version=8,scenario_name='steady',participants=[[]]*12,
                      economy=dict(period_steps=1),allocations=[[]]*20,additional_instruments=[])
        with self.assertRaisesRegex(ValueError, 'history budget'):
            expand(self.plan | dict(genesis=custom,base=dict(steps=10001)))

    def test_grid_and_duplicate_identifiers(self):
        self.plan['sweep'] = dict(rotate=[True,False], bonus_bps=[0,5000])
        self.assertEqual(len(expand(self.plan)), 8)
        for change in (dict(seeds=[1,1]), dict(sweep=dict(steps=[2,2])),
                       dict(cases=self.plan['cases']*2), dict(base=dict(rotate=True))):
            with self.assertRaises(ValueError):
                expand(self.plan | change)

    def test_weighted_allocation_preserves_totals(self):
        for n in range(47):
            parts = partition(n, [0,1,2,3])
            self.assertEqual(sum(parts), n)
            self.assertEqual(parts[0], 0)
        self.assertEqual(partition(4, [1,1,1]), [2,1,1])
