import unittest
from scripts.axiom.tape import Market, Tape
from scripts.axiom.portfolio import Portfolios
from types import SimpleNamespace


class Quotes(unittest.TestCase):
    def test_duplicate_identifiers_cannot_mask_missing_observations(self):
        p = SimpleNamespace(anchors={1:10,2:10},people={1:None,2:None})
        with self.assertRaisesRegex(ValueError, 'market census'):
            Tape(p).sample(dict(markets=[[1],[1]]))
        with self.assertRaisesRegex(ValueError, 'participant census'):
            Portfolios.sample(p, dict(step=1,accounts=[[2],[2]]), {}, {})

    def test_realized_spread_decomposition(self):
        m = Market(100)
        m.fill(1,1,98,102,103,2)
        m.sample(31,100,102,2,3,1,2)
        m.sample(332,0,0,0,0,1,2)
        result = m.summary(30)
        self.assertEqual(result['effective']['mean'],6)
        self.assertEqual(result['realized']['mean'],4)
        self.assertEqual(result['impact']['mean'],1)
        self.assertEqual(result['slippage'],1)
        self.assertEqual(result['stale'],1)
        self.assertIsNone(m.samples[-1]['mark'])
        self.assertAlmostEqual(m.samples[0]['imbalance'],-.2)

    def test_one_sided_book_and_no_volume(self):
        m = Market(25)
        m.sample(1,10,0,8,0,0,0)
        r = m.summary(30)
        for key in ('fill_probability','order_to_trade','slippage','maximum_deviation'):
            self.assertIsNone(r[key])
        self.assertEqual(r['spread']['n'],0)
        self.assertEqual(r['missing'],1)
        with self.assertRaises(ValueError):
            m.sample(2,10,20,8,2,2,1)

    def test_sample_age_handles_zero_last_time(self):
        m = Market(100)
        m.fill(0,1,98,102,102,1)
        row = m.sample(5,100,102,1,1,1,1)
        self.assertEqual(row['age'], 5)
        self.assertEqual(row['mark'], 102)
