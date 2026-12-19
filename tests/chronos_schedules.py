"""Adversarial short schedules checked independently from worker summaries."""
import argparse
import json
from pathlib import Path
import random
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from scripts.chronos_race import invoke


def scenario(seed):
    rng = random.Random(seed)
    commands = []
    for order in range(1, 25):
        actor = rng.choice((1, 13))
        action = 'buy' if actor == 1 else 'sell'
        commands.append(dict(actor=actor, action=action, price=rng.randrange(48, 53),
                             quantity=rng.randrange(1, 5), order=order, send_ns=str(rng.randrange(1, 22))))
        for _ in range(rng.randrange(3)):
            commands.append(dict(actor=actor, action='cancel', order=order, send_ns=str(rng.randrange(1, 30))))
    rng.shuffle(commands)
    paths = {k: ['0', '0', '3', '10'] for k in ('market', 'order', 'cancel', 'ack', 'report', 'service')}
    config = dict(version=1, population=24, tie_seed=seed, latency_seed=seed, service_limit=rng.randrange(1, 14),
                  defaults=paths, autonomous=False, commands=commands)
    return dict(schema=1, until_ns='1000', config=config, trace_limit=4096)


def check(output):
    rows = output['trace']
    if len(rows) != output['checkpoint']['events']:
        raise ValueError('trace truncated')
    events, reports, acks, receipts = {}, {}, set(), set()
    last_time = last_finish = 0
    snapshots = {}
    lifecycle = {'arrival': 'send', 'service': 'arrival', 'settle': 'service'}
    for row in rows:
        t, created = int(row['time_ns']), int(row['created_ns'])
        if t < max(created, last_time) or row['event'] in events:
            raise ValueError('backwards time or duplicate event')
        if row['parent']:
            parent = events[row['parent']]
            if int(parent['time_ns']) != created:
                raise ValueError('creation time mismatch')
            if row['phase'] in lifecycle and (parent['phase'] != lifecycle[row['phase']] or
                    parent['instruction'] != row['instruction']):
                raise ValueError('instruction changed across a transport boundary')
        if row['phase'] == 'market':
            quote = row['quote']
            key = (quote['market'], quote['seq'])
            if int(quote['published_ns']) != created or events[row['parent']]['phase'] != 'settle':
                raise ValueError('quote missing its authoritative settlement')
            recipients = snapshots.setdefault(key, {})
            if row['entity'] in recipients:
                raise ValueError('duplicate snapshot delivery')
            recipients[row['entity']] = quote
        last_time = t
        events[row['event']] = row
        if row['phase'] == 'settle':
            slot = row['slot']
            if (int(slot['start_ns']) != max(last_finish, int(slot['arrival_ns'])) or
                    t != int(slot['finish_ns']) or created != int(slot['start_ns'])):
                raise ValueError('service overlapped or skipped work')
            last_finish = t
        if row['phase'] in ('ack', 'report'):
            origin = row['response']['transmission']
            if row['phase'] == 'report':
                wallet = row['balance']
                actor = row['entity']
                if wallet['owner'] != actor or not (0 <= wallet['reserved_cash'] <= wallet['cash']
                        and 0 <= wallet['reserved_assets'] <= wallet['assets']):
                    raise ValueError('bad private projection')
                if wallet['revision'] > reports.get(actor, {}).get('revision', -1):
                    reports[actor] = wallet
            if origin:
                key = (row['entity'], origin)
                seen = acks if row['phase'] == 'ack' else receipts
                if key in seen or events[origin]['phase'] != 'send':
                    raise ValueError('duplicate or unrelated response')
                seen.add(key)
    if any(set(batch) != {1, 13} or batch[1] != batch[13] for batch in snapshots.values()):
        raise ValueError('subscribers received inconsistent quotes')
    if sorted(key[1] for key in snapshots) != list(range(1, output['summary']['quotes'] + 1)):
        raise ValueError('missing snapshot sequence')
    sent = {(e['entity'], e['event']) for e in rows if e['phase'] == 'send'}
    if sent != acks or sent != receipts:
        raise ValueError('lost acknowledgement or report')
    # Each preset trader has floor(total / 24) plus one residual unit
    # if its one-based account index falls within the remainder.
    for field, total in [('assets', 1980), ('cash', 1000000)]:
        initial = sum(total // 24 + (actor <= total % 24) for actor in (1, 13))
        if sum(reports[actor][field] for actor in (1, 13)) != initial:
            raise ValueError(f'{field} conservation failed')
    return len(rows), output['summary']['trades']


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('worker', type=Path)
    parser.add_argument('--seeds', type=int, default=64)
    args = parser.parse_args()
    if not 1 <= args.seeds <= 4096:
        parser.error('expected 1..4096 seeds')
    worker = args.worker.resolve(strict=True)
    events = fills = 0
    for seed in range(args.seeds):
        request = scenario(seed)
        output = invoke(worker, request)
        try:
            count, trades = check(output)
            events += count
            fills += trades
            cut = str(1 + seed % 30)
            checkpoint = invoke(worker, dict(request, until_ns=cut, trace_limit=0))['checkpoint']
            restored = invoke(worker, dict(schema=1, until_ns='1000', resume=checkpoint))
            if any(restored[k] != output[k] for k in ('checkpoint', 'observed', 'summary')):
                raise ValueError('restored schedule diverged')
        except Exception:
            print(json.dumps(dict(seed=seed, request=request, trace=output['trace'])), file=sys.stderr)
            raise
    print(json.dumps(dict(schedules=args.seeds, events=events, fills=fills)))


if __name__ == '__main__':
    main()
