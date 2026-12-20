"""Private temporary directory shared by the Python adapter and the native process."""
from pathlib import Path
import tempfile, os, sys, time, subprocess
executable=Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory(dir=Path(sys.argv[2]).resolve()) as temp:
    os.environ.update(CODEX_HOME=temp,TMPDIR=temp)
    os.environ.pop('CODEX_THREAD_ID',None)
    tempfile.tempdir=None
    sys.path.insert(0,str(Path(__file__).resolve().parents[2]/'codex'))
    import codex_feed as feed
    assert feed.DEST.parent.resolve()==Path(temp)
    def run(age):
        now=int(time.time())
        feed.publish(dict(stamp=now-age,started=now-20,kind=1,state=1,speed10=700,output=777,ms=3000))
        return subprocess.check_output([executable,'--codex-probe'],text=True).strip()
    current=run(0)
    print(current)
    assert 'speed_kind=1 speed_x10=700 window_ms=3000 output=777' in current,current
    assert 'speed_kind=0' in run(10)
    print('PASS: Python feed and native probe share an isolated TMPDIR, stale frame ignored')
