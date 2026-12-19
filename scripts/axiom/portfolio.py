"""Investor accounting from executed receipt sides and pre-step ownership."""
from collections import defaultdict
from .stats import describe, hhi, ratio
from .config import require


class Investor:
    def __init__(self, participant, cash, positions, prices):
        self.id, self.style = participant[0], participant[5]
        self.cash = cash
        self.qty = positions
        self.basis = prices.copy()
        self.realized = self.fees = self.income = self.rebates = self.notional = 0
        self.opening_proxy = cash + sum(q*prices[i] for i,q in positions.items())
        self.sides = self.units = self.passive = self.arrivals = 0
        self.n = self.missing = self.zero_free = self.stuck = 0
        self.path = []
        self.reserved = []
        self.weights = None
        self.last = None

    def fill(self, market, qty, price, fee, passive):
        old = self.qty[market]
        if qty > 0:
            self.basis[market] = (old*self.basis[market]+price*qty)/(old+qty)
        else:
            self.realized += -qty*(price-self.basis[market])
        self.qty[market] += qty
        self.cash -= price*qty + fee
        self.fees += fee
        self.notional += price*abs(qty)
        self.units += abs(qty)
        self.sides += 1
        self.passive += int(passive)*abs(qty)
        require(self.qty[market]>=0 and self.cash>=0, 'negative reconstructed balance')

    def sample(self, step, cash, reserve, prices, risk, fee_bps, ask):
        require(cash==self.cash and 0 <= reserve <= cash, 'trader cash mismatch')
        self.n += 1
        free = cash-reserve
        self.reserved.append(reserve)
        self.zero_free += int(free == 0)
        if ask and free*risk//10000 < ask + (ask*fee_bps+9999)//10000:
            self.stuck += 1
        self.last = None
        values = [cash]
        unrl = 0
        for i, q in self.qty.items():
            if not q:
                continue
            price = prices.get(i)
            if not price:
                self.missing += 1
                return
            values.append(price*q)
            unrl += q*(price-self.basis[i])
        total = sum(values)
        self.weights = hhi(values)
        self.last = dict(step=step, wealth=total, unrealized=unrl,
                         exposure=ratio(total-cash,total), concentration=self.weights)
        require(abs(total-self.opening_proxy-self.realized-unrl-self.income-self.rebates+self.fees)
                <= max(.001, total*1e-12), 'portfolio attribution mismatch')
        self.path.append((step,total))

    def summary(self, interval):
        returns = [(v-u)/u for (s,u),(t,v) in zip(self.path,self.path[1:])
                   if t-s==interval and u]
        peak, dd = 0, None
        for _,v in self.path:
            peak = max(v, peak)
            if peak:
                dd = max(dd or 0, (peak-v)/peak)
        dist = describe(returns)
        start = self.path[0] if self.path else None
        finish = self.path[-1] if self.path else None
        changed = len(self.path)>1
        gain = finish[1]-start[1] if changed else None
        return dict(id=self.id, strategy=self.style, submissions=self.arrivals,
                    sides=self.sides, units=self.units, passive=self.passive,
                    realized=self.realized, dividends=self.income, fees=self.fees,
                    fee_income=self.rebates, terminal=self.last, cash=self.cash,
                    gross_notional=self.notional, turnover=ratio(self.notional,self.opening_proxy),
                    zero_free=self.zero_free, unaffordable=self.stuck,
                    mean_reserved=ratio(sum(self.reserved),self.n),
                    samples=len(self.path), missing=self.missing,
                    first=start[0] if start else None, last=finish[0] if finish else None,
                    peak=peak if start else None, drawdown=dd if changed else None,
                    pnl=gain, period_return=ratio(gain,start[1]) if changed else None,
                    return_count=len(returns), return_to_risk=ratio(dist['mean'],dist['sd']))


class Portfolios:
    def __init__(self,g):
        self.g = g
        self.params = {p[0]: p for p in g['participants']}
        cash = {i:v for i,v,_ in g['allocations']}
        self.instruments = {g['instrument_id']:g, **{m['instrument_id']:m for m in g['additional_instruments']}}
        primary = g['instrument_id']
        positions = {i:{primary:q} for i,_,q in g['allocations']}
        for m in g['additional_instruments']:
            amounts = dict(m['allocations'])
            for i,d in positions.items():
                d[m['instrument_id']] = amounts.get(i,0)
        self.companies = {c[0]:c[3] for c in g['companies']}
        self.anchors = {c[3]: c[4]*self.instruments[c[3]]['tick_size'] for c in g['companies']}
        require(self.anchors.keys()==self.instruments.keys(), 'analysis needs one issuer per instrument')
        self.people = {i:Investor(p,cash[i],positions[i],self.anchors) for i,p in self.params.items()}
        self.positions = positions
        self.history = []

    def close(self, reports):
        for r in reports:
            if r['dividends']:
                instrument = self.companies[r['id']]
                shares = self.instruments[instrument]['issued_assets']
                rate, dust = divmod(r['dividends'],shares)
                require(not dust and sum(p[instrument] for p in self.positions.values()) == shares,
                        'dividend/issuance mismatch')
                for a in self.people.values():
                    amount = rate*a.qty[instrument]
                    a.cash += amount
                    a.income += amount

    def trade(self, market, incoming, resting, sign, price, units, fee):
        a,b = self.people[incoming],self.people[resting]
        a.fill(market,sign*units,price,fee if sign==1 else 0,False)
        b.fill(market,-sign*units,price,fee if sign==-1 else 0,True)
        recipient = self.people.get(self.g['fee_recipient_participant_id'])
        if recipient and fee:
            recipient.rebates += fee
            recipient.cash += fee

    def sample(self, data, prices, asks):
        t = data['step']
        observed = [row[0] for row in data['accounts']]
        require(len(observed)==len(self.people) and set(observed)==self.people.keys(),
                'incomplete participant census')
        for i,cash,reserve in data['accounts']:
            p = self.params[i]
            market = p[6] or self.g['instrument_id']
            self.people[i].sample(t,cash,reserve,prices,p[7],self.g['buyer_fee_bps'],asks[market])
        values = [p.last['wealth'] for p in self.people.values() if p.last]
        complete = len(values)==len(self.people)
        self.history.append(dict(step=t, priced=len(values), wealth_hhi=hhi(values) if complete else None,
                                 top=ratio(max(values),sum(values)) if complete else None))

    def summary(self, interval):
        traders = [p.summary(interval) for p in self.people.values()]
        cohorts = defaultdict(list)
        for r in traders:
            cohorts[r['strategy']].append(r)
        totals = {k:sum(r[k] for r in traders) for k in ('units','passive','sides','submissions')}
        wealth = [r['terminal']['wealth'] for r in traders if r['terminal']]
        common = [h['step'] for h in self.history if h['priced'] == len(traders)]
        def comparable(row):
            if len(common) < 2:
                return None
            path = dict(self.people[row['id']].path)
            return path[common[-1]] - path[common[0]]
        styles = []
        for style, group in sorted(cohorts.items()):
            marked = [r['terminal']['wealth'] for r in group if r['terminal']]
            styles.append(dict(style=style, count=len(group),
                shares={k:ratio(sum(r[k] for r in group),n) for k,n in totals.items()},
                wealth_share=ratio(sum(marked),sum(wealth)) if len(wealth)==len(traders) else None,
                pnl=describe(comparable(r) for r in group), realized=describe(r['realized'] for r in group),
                fees=sum(r['fees'] for r in group), dividends=sum(r['dividends'] for r in group)))
        return traders, styles
