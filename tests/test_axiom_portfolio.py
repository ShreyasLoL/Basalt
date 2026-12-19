import unittest
from scripts.axiom.portfolio import Investor


class InvestorAccounting(unittest.TestCase):
    def test_attribution_and_drawdown(self):
        trader = Investor([1,0,0,0,0,2],100,{2:2},{2:10})
        trader.sample(1,100,0,{2:10},10000,0,10)
        trader.fill(2,2,12,1,False)
        trader.fill(2,-1,15,0,True)
        trader.sample(2,90,90,{2:13},10000,100,10)
        result = trader.summary(1)
        self.assertEqual(result['realized'],4)
        self.assertEqual(result['terminal']['unrealized'],6)
        self.assertEqual(result['pnl'],9)
        self.assertEqual(result['unaffordable'],1)
        trader.sample(3,90,0,{2:10},10000,0,None)
        self.assertAlmostEqual(trader.summary(1)['drawdown'],9/129)
        trader.sample(4,90,0,{},10000,0,None)
        self.assertIsNone(trader.summary(1)['terminal'])

    def test_zero_wealth_and_no_mark(self):
        trader = Investor([1,0,0,0,0,0],0,{1:0},{1:10})
        trader.sample(1,0,0,{},0,0,None)
        trader.sample(2,0,0,{},0,0,None)
        result = trader.summary(1)
        for field in ('drawdown','period_return','return_to_risk','turnover'):
            self.assertIsNone(result[field])
