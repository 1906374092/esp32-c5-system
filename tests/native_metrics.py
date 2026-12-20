"""Extract only benchmark numbers. Run from repo root with a serial log and output directory."""
from pathlib import Path
import csv
import math
import re
import statistics as st
import sys

APP = ('kind cycle startup_us draw_us read_us verify_us relocate_us span_bytes '
       'psram_net internal_net psram_peak internal_peak psram_before internal_before '
       'psram_after internal_after strips exit_us press_total_us').split()
APP += [f'key{i}_us' for i in range(1, 7)]
CARDS = 'suspended cycle psram_free internal_free enter_us home_us resume_us'.split()
CARDS += [f'frame{i}_us' for i in range(1, 11)]


def report(name, values, unit=1000):
    v = [x/unit for x in values]
    if not v:
        return
    q = sorted(v)[math.ceil(.95*len(v))-1]
    print(f'{name:15} {len(v):4d}   {st.median(v):9.3f}   {q:9.3f}   {max(v):9.3f}   {st.mean(v):9.3f}')


def extract(path, directory):
    raw = Path(path).read_text(errors='replace')
    assert re.search(r'qg_perf: done ok=1 heap=1 errors=0 stack=\d+', raw), 'Benchmark did not complete cleanly'
    apps, cards = [], []
    for line in raw.splitlines():
        match = re.search(r'qg_perf: (module|static|cards) ([0-9 -]+)\s*$', line)
        if not match:
            continue
        key, tokens = match.groups()
        values = list(map(int, tokens.split()))
        if key == 'cards':
            cards.append(dict(zip(CARDS, values, strict=True)))
        else:
            apps.append(dict(zip(APP, [key, *values], strict=True)))
    out = Path(directory)
    out.mkdir(parents=True, exist_ok=True)
    summarize(apps, cards)
    for filename, rows, fields in [('launch.csv', apps, APP), ('recents.csv', cards, CARDS)]:
        if rows:
            with (out/filename).open('w', newline='') as f:
                writer = csv.DictWriter(f, fields, lineterminator='\n')
                writer.writeheader()
                writer.writerows(rows)


def summarize(apps, cards, rounds=1):
    for label, cycles in [('static', range(0, 100, 4)), ('module', range(100))]:
        data = [a for a in apps if a['kind'] == label]
        assert [a['cycle'] for a in data] == list(cycles) * rounds
        print(label, 'n median p95 max mean (ms or bytes)')
        for f in APP[2:7] + ['exit_us'] + APP[7:12]:
            report(f, [a[f] for a in data], 1000 if f.endswith('_us') else 1)
        report('panel', [a['startup_us']-a['draw_us'] for a in data])
        report('release', [a[f] for a in data for f in APP[-6:]])
        report('release/cycle', [st.mean(a[f] for f in APP[-6:]) for a in data])
        report('both/cycle', [(a['press_total_us']+sum(a[f] for f in APP[-6:]))/6 for a in data])
        print('first', data[0]['startup_us'], 'strips', sorted({a['strips'] for a in data}))
    for n in range(rounds):
        r = apps[n*125:(n+1)*125]
        print('round', n+1, 'net change in free PSRAM and internal heap', *(r[-1][k+'_after']-r[0][k+'_before'] for k in ['psram','internal']))
    if cards:
        assert len(cards) == 20
        for flag in [0, 1]:
            data = [c for c in cards if c['suspended'] == flag]
            assert [c['cycle'] for c in data] == list(range(10))
            assert all((c['resume_us'] > 0) == bool(flag) for c in data)
            print('suspended', flag)
            for f in CARDS[4:7]:
                report(f, [a[f] for a in data])
            report('frame', [a[f] for a in data for f in CARDS[-10:]])
        for k in CARDS[2:4]:
            diffs = [next(c[k] for c in cards if c['cycle']==n and not c['suspended']) -
                     next(c[k] for c in cards if c['cycle']==n and c['suspended']) for n in range(10)]
            print('suspend costs', k, st.median(diffs), diffs)

def read_csv(path):
    with path.open() as f:
        return [{k: v if k == "kind" else int(v) for k, v in row.items()} for row in csv.DictReader(f)]


if __name__ == '__main__':
    if len(sys.argv) != 3:
        sys.exit("native_metrics.py LOG OUT or native_metrics.py --summary design/m8")
    if sys.argv[1] == '--summary':
        root = Path(sys.argv[2])
        apps = read_csv(root/'round1/launch.csv') + read_csv(root/'round2/launch.csv')
        summarize(apps, read_csv(root/'round2/recents.csv'), 2)
    else:
        extract(*sys.argv[1:])
