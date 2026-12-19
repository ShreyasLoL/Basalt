import unittest
from scripts.axiom.tape import Market
from scripts.axiom.valuation import discovery, references


class Disclosures(unittest.TestCase):
    def test_paired_window_volatility(self):
        row = dict(profit=1,dividends=0,equity=10,failed=False)
        m = Market(10)
        for t,price in enumerate([10,10,10,10,20,20],start=17):
            m.fill(t,1,price-1,price,price,1)
        m.sample(29,9,10,1,1,6,6)
        r = discovery(m,1,[(20,1,row)])['publication']['shock']
        self.assertAlmostEqual(r['volatility_change']['mean'], .5 ** .5)
        self.assertEqual(r['after'],3)

    def test_release_boundary(self):
        row = dict(profit=7,dividends=0,equity=100,failed=False)
        market = Market(10)
        market.fill(19,1,9,10,10,1)
        market.sample(19,9,10,1,1,1,1)
        market.fill(20,1,10,11,11,1)
        market.sample(30,10,11,1,1,2,2)
        result = discovery(market,10,[(20,1,row),(40,1,row)])
        self.assertEqual(result['references']['book']['gap']['n'],1)
        self.assertEqual(result['references']['payout']['gap']['n'],0)
        self.assertAlmostEqual(result['publication']['shock']['response']['mean'],.1)
        self.assertFalse(references(row,0,12))
        self.assertFalse(references(row | dict(failed=True,equity=-1),10,12))
