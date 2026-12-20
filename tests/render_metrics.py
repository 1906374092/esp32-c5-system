"""Extract anonymized render measurements or compare the two supplied CSVs (Python 3.10+)."""
from pathlib import Path
import sys, math, statistics, csv, re

FIELDS = ('cycle grid_us grid_to_home_us tasks_us tasks_to_home_us snapback_us '
          'strips psram_free internal_free').split() + [f'move{i}_us' for i in range(10)] + ['prepare_us']


def data(path):
    if path.suffix == '.csv':
        with path.open() as f:
            return {int(r['cycle']):{k:int(v) for k,v in r.items()} for r in csv.DictReader(f)}
    raw = path.read_text(errors='ignore')
    if not re.search('qg_render: done ok=1 errors=0 heap=1',raw):
        raise ValueError(f'no successful completion in {path.name}')
    rows = {}
    prep = dict(re.findall(r'qg_render: prep (\d+) (\d+)',raw))
    for line in raw.splitlines():
        match = re.search(r'qg_render: row ([0-9 ]+)$',line)
        if not match:
            continue
        values = match[1].split()
        if len(values)!=len(FIELDS)-1:
            continue
        values.append(prep.get(values[0],'0'))
        row = dict(zip(FIELDS,map(int,values),strict=True))
        assert row['cycle'] not in rows
        rows[row['cycle']]=row
    return rows


def stats(xs):
    xs = sorted(xs)
    return [statistics.median(xs),xs[math.ceil(len(xs)*.95)-1],max(xs)]


def compare(before,after):
    pairs=sorted(before.keys() & after.keys())
    if len(pairs)<8 or 0 not in pairs:
        raise ValueError('insufficient paired data')
    print('paired',pairs)
    for label,keys in [('grid',[1]),('grid_home',[2]),('tasks',[3]),('tasks_home',[4]),
                       ('snapback',[5]),('drag',range(9,19)),('prepare',[19])]:
        def get(d, indices):
            return [d[i][FIELDS[k]]/1000 for i in indices for k in keys]
        a,b=stats(get(before,pairs)),stats(get(after,pairs))
        delta=100*(1-b[0]/a[0]) if a[0] else 0
        print(f'{label:11} ms p50/p95/worst {a} -> {b}, {delta:+.1f}%, '
              f'first {get(before,[0])[0]} -> {get(after,[0])[0]}, '
              f'warm p50 {stats(get(before,pairs[1:]))[0]} -> {stats(get(after,pairs[1:]))[0]}')
    for name in ['psram_free','internal_free']:
        print(name,'median bytes before, after, difference',
              *[statistics.median(d[i][name] for i in pairs) for d in [before,after]],
              statistics.median(before[i][name]-after[i][name] for i in pairs))


if __name__=='__main__':
    if len(sys.argv) not in (3,4):
        sys.exit('render_metrics.py BEFORE AFTER [CSV_DIR]')
    inputs = [data(Path(v)) for v in sys.argv[1:3]]
    compare(*inputs)
    if len(sys.argv)==4:
        folder=Path(sys.argv[3])
        folder.mkdir(parents=True,exist_ok=True)
        for name,rows in zip(['before','after'],inputs):
            with (folder/(name+'.csv')).open('w',newline='') as f:
                w=csv.DictWriter(f,FIELDS,lineterminator='\n')
                w.writeheader()
                for i in sorted(rows):
                    w.writerow(rows[i])

