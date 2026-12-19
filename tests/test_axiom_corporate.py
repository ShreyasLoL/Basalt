import unittest
from scripts.axiom.corporate import Accounts


class CashDiagnostics(unittest.TestCase):
    def test_zero_revenue_and_written_off_wages(self):
        ledger = Accounts(dict(allocations=[[2, 5, 0]], economy=dict(firms=[[1, 2, 0]])))
        data = dict(period=1, event=[0, 0], labour=5, inputs=0, consumption=0,
                    dividends=0, relief=2, firms=[[1, 8, 1, 0, 0, 0, 0, 0, 0, 7, -7, 0, 0, 0, 2, 1, True]])
        firm = ledger.close(data)['firms'][0]
        self.assertIsNone(firm['margin'])
        self.assertIsNone(firm['runway'])
        self.assertEqual(ledger.failures[0]['writeoff'], 2)
        data['firms'][0][12] = 10
        with self.assertRaises(ValueError):
            ledger.close(data)
