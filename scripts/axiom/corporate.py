"""Ex-post accounting diagnostics. Never passed back to the scheduler."""

FIELDS = ('id capacity demand produced units sales inputs_sold supplies wages overhead '
          'profit dividends cash payable writeoff missed failed').split()


def ratio(n, d):
    return n / d if d else None


class Accounts:
    def __init__(self, genesis):
        self.g = genesis
        self.policy = {f[0]: f for f in genesis['economy']['firms']}
        cash = {a[0]: a[1] for a in genesis['allocations']}
        self.start = {i: cash[f[1]] for i, f in self.policy.items()}
        self.previous = {}
        self.failures = []
        self.totals = dict.fromkeys('labour consumption inputs dividends relief'.split(), 0)
        self.first_arrears = {}
        self.loss_since = {}
        self.peak = self.start.copy()
        self.first_shortfall = {}
        self.exposure = {i: dict(direct=0, downstream=0, constrained=0, lost_units=0)
                         for i in self.policy}

    def close(self, data):
        rows = {row[0]: dict(zip(FIELDS, row, strict=True)) for row in data['firms']}
        if len(rows) != len(data['firms']) or list(rows) != list(self.policy):
            raise ValueError('unexpected issuer sequence')
        for key in self.totals:
            self.totals[key] += data[key]
        cause, target, *_ = data['event']
        for i, r in rows.items():
            f = self.policy[i]
            supplier = f[2]
            last = self.previous.get(i, {})
            opening = last.get('cash', self.start[i])
            revenue = r['sales'] + r['inputs_sold']
            change = r['cash'] - opening
            if change != r['profit'] + r['writeoff'] - r['dividends'] + r['payable'] - last.get('payable', 0):
                raise ValueError('issuer equity did not reconcile')
            period = data['period']
            self.peak[i] = max(self.peak[i], r['cash'])
            if r['profit'] >= 0:
                self.loss_since.pop(i, None)
            else:
                self.loss_since.setdefault(i, period)
            if r['missed']:
                self.first_arrears.setdefault(i, period)
            upstream = rows.get(supplier)
            short = max(0, r['demand'] - r['units'])
            constrained = bool(short and upstream and (upstream['failed'] or upstream['missed']
                                or upstream['produced'] == upstream['capacity']))
            if short:
                self.first_shortfall.setdefault(i, period)
            exposure = self.exposure[i]
            exposure['direct'] += int(cause != 0 and target in (0, i))
            exposure['downstream'] += int(cause == 2 and target == supplier)
            exposure['constrained'] += int(constrained)
            exposure['lost_units'] += short
            r.update(revenue=revenue, cash_change=change, equity=r['cash'] - r['payable'],
                     margin=ratio(r['profit'], revenue), supplier=supplier, shortfall=short,
                     utilization=ratio(r['produced'], r['capacity']),
                     runway=ratio(r['cash'], -change) if change < 0 and not r['failed'] else None,
                     roa=ratio(2*r['profit'], opening + r['cash']),
                     payout=ratio(r['dividends'], r['profit']) if r['profit'] > 0 else None,
                     growth=ratio(revenue, last.get('revenue')) - 1 if last.get('revenue') else None,
                     input_share=ratio(r['supplies'], r['supplies'] + r['wages'] + r['overhead']),
                     constrained=constrained)
            if r['failed'] and not last.get('failed'):
                self.failures.append(dict(id=i, period=period, supplier=supplier,
                    opening=self.start[i], peak=self.peak[i], losses_from=self.loss_since.get(i),
                    first_shortfall=self.first_shortfall.get(i), arrears_from=self.first_arrears[i],
                    writeoff=r['writeoff'], upstream_failed=bool(upstream and upstream['failed']),
                    **exposure))
        self.previous = rows
        return {**data, 'firms': list(rows.values())}
