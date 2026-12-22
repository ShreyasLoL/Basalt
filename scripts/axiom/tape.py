"""Join orders by receipt ID. Price metrics remain per instrument in minor units."""
from bisect import bisect_left
from .stats import describe, ratio, serial
from .config import require


def midpoint(bid, ask):
    return (bid+ask)/2 if bid and ask and ask>bid else None


class Market:
    def __init__(self, anchor):
        self.anchor = anchor
        self.samples = []
        self.fills = []
        self.returns = []
        self.volume = self.orders = self.cancels = self.previous = 0
        self.delay = []
        self.ever = self.partial = self.full = 0
        self.large = []
        self.last_price = self.last_time = None
        self.slip = []

    def fill(self, t, sign, bid, ask, price, qty):
        mid = midpoint(bid,ask)
        touch = ask if sign==1 else bid
        require(touch and sign*(price-touch)>=0, 'fill better than the observed executable touch')
        if self.last_price is not None:
            self.returns.append(price/self.last_price-1)
        self.fills.append((t,sign,mid,price,qty))
        self.volume += qty
        self.slip.append(sign*(price-touch)*qty)
        self.last_time, self.last_price = t,price

    def sample(self, step, bid, ask, bdepth, adepth, count, volume):
        require(count==len(self.fills) and volume==self.volume, 'tape does not match cumulative fills')
        age = step-self.last_time if self.last_time is not None else None
        mid = midpoint(bid,ask)
        data = dict(step=step, bid=bid or None, ask=ask or None, midpoint=mid, volume=volume-self.previous,
                    bid_depth=bdepth, ask_depth=adepth, imbalance=ratio(bdepth-adepth,bdepth+adepth),
                    spread=ask-bid if mid else None, last=self.last_price, age=age,
                    mark=self.last_price if age is not None and age<=300 else None,
                    locked=bool(bid and bid==ask), crossed=bool(ask and bid>ask))
        self.samples.append(data)
        self.previous = volume
        return data

    def summary(self, interval):
        times = [x['step'] for x in self.samples]
        horizon = times[-1]
        effective, realized, impact = [], [], []
        for t,sign,mid,price,_ in self.fills:
            if mid is None:
                continue
            effective.append(2*sign*(price-mid))
            k = bisect_left(times,t+30)
            if k < len(times) and times[k] < t+30+interval:
                later = self.samples[k]['midpoint']
                if later is not None:
                    realized.append(2*sign*(price-later))
                    impact.append(sign*(later-mid))
        delays = []
        for t,spread in self.large:
            start = bisect_left(times,t+1)
            delay = next((b['step']-t for b in self.samples[start:start+10]
                          if b['spread'] is not None and b['spread']<=spread),None)
            delays.append(delay)
        longest = drought = recoveries = 0
        for s in self.samples:
            if s['midpoint'] is None:
                drought += 1
                longest = max(longest,drought)
            else:
                recoveries += int(drought >= 3)
                drought = 0
        distribution = serial(self.returns)
        prices = [p for _,_,_,p,_ in self.fills]
        n = len(times)
        return dict(orders=self.orders, cancellations=self.cancels, fills=len(prices), units=self.volume,
                    arrivals_per_step=self.orders/horizon, cancels_per_step=self.cancels/horizon,
                    cancel_fraction=ratio(self.cancels,self.orders), prints_per_step=len(prices)/horizon,
                    order_to_trade=ratio(self.orders,len(prices)), fill_probability=ratio(self.ever,self.orders),
                    partial_frequency=ratio(self.partial,self.orders), fully_filled=self.full,
                    first_fill_steps=describe(self.delay), execution_prices=describe(prices),
                    paired=len([x for x in self.samples if x['midpoint']])/n,
                    idle=sum(x['volume']==0 for x in self.samples)/n,
                    missing=sum(x['age'] is None for x in self.samples),
                    stale=sum((x['age'] or 0)>300 for x in self.samples),
                    locked=sum(x['locked'] for x in self.samples), crossed=sum(x['crossed'] for x in self.samples),
                    spread=describe(x['spread'] for x in self.samples),
                    normalized_spread=describe(10000*x['spread']/x['midpoint'] if x['midpoint'] else None
                                               for x in self.samples),
                    imbalance=describe(x['imbalance'] for x in self.samples),
                    depth=describe(x['bid_depth']+x['ask_depth'] for x in self.samples),
                    effective=describe(effective),realized=describe(realized), impact=describe(impact),
                    slippage=ratio(sum(self.slip),self.volume),resilience=describe(delays),
                    maximum_deviation=max((abs(p/self.anchor-1) for p in prices),default=None),
                    drought_samples=longest, recoveries=recoveries,
                    crashes=sum(r<=-.3 for r in self.returns),
                    jumps=sum(r>=.3 for r in self.returns),**distribution)


class Tape:
    def __init__(self, portfolios):
        self.portfolios = portfolios
        self.markets = {k:Market(v) for k,v in portfolios.anchors.items()}
        self.orders = {}
        self.last_step = 0

    def cycle(self, event):
        t = event['step']
        require(t>self.last_step, 'duplicate cycle')
        self.last_step = t
        for oid,person,instrument,sign,limit,quantity,bid,ask,prints in event['orders']:
            require(oid not in self.orders and sign in (1,-1) and quantity>0, 'invalid order')
            self.portfolios.people[person].arrivals += 1
            m = self.markets[instrument]
            m.orders += 1
            # ID maps to owner, instrument, sign, original units, residual units, time, limit.
            incoming = [person,instrument,sign,quantity,quantity,t,limit]
            self.orders[oid] = incoming
            executed = 0
            for counter,price,qty,fee in prints:
                resting = self.orders[counter]
                require(resting[1]==instrument and resting[0]!=person and resting[2]==-sign
                        and price==resting[6] and sign*(limit-price)>=0 and fee>=0, 'inconsistent match')
                for order in (incoming, resting):
                    require(0 < qty <= order[4], 'overfill')
                    first = order[4]==order[3]
                    if first:
                        m.ever += 1
                        m.delay.append(t-order[5])
                    order[4] -= qty
                    if first and order[4]:
                        m.partial += 1
                    if not order[4]:
                        m.full += 1
                m.fill(t,sign,bid,ask,price,qty)
                self.portfolios.trade(instrument,person,resting[0],sign,price,qty,fee)
                executed += qty
            if executed >= 2 and midpoint(bid,ask):
                m.large.append((t,ask-bid))
        # Earlier participants can fill part of an order before its owner's turn.
        for oid in event['cancel']:
            order = self.orders[oid]
            require(order[4]>0, 'cancel without remaining order')
            self.markets[order[1]].cancels += 1
            order[4] = 0

    def sample(self, data):
        prices,asks = {},{}
        observed = [row[0] for row in data['markets']]
        require(len(observed) == len(self.markets) and set(observed) == self.markets.keys(),
                'incomplete market census')
        for instrument,*values in data['markets']:
            s = self.markets[instrument].sample(data['step'], *values)
            if s['mark']:
                prices[instrument] = s['mark']
            asks[instrument] = s['ask']
        self.portfolios.sample(data,prices,asks)
