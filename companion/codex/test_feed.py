"""Run in a scratch TMPDIR. No live service or user events required."""
import json
import os
from pathlib import Path
import statistics
import subprocess
import sys
import tempfile
import time
from unittest.mock import patch
import tiktoken
import codex_feed as feed

ENC = tiktoken.encoding_for_model("gpt-5")
UNKNOWN=feed.UNKNOWN


def delta(s, thread="a", item="m"):
    return {"method":"item/agentMessage/delta", "params":{"threadId":thread,"turnId":"t","itemId":item,"delta":s}}


def tests():
    meter=feed.StreamMeter(ENC)
    assert not meter.consume({"method":"item/reasoning/textDelta","params":{"threadId":"a","delta":"private"}})
    prev=0
    for i in range(41):
        f=meter.consume(delta(" test"*7),i*.1)
        assert f["output"]==7*(i+1)
        if i<10:
            assert (f["kind"],f["speed10"])==(0,UNKNOWN)
        else:
            assert f["kind"]==1 and f["ms"]<=3000 and f["speed10"]==700
        prev=f["output"]
    assert not meter.consume(delta("other",thread="ignored"),4.01)
    assert meter.total==prev
    f=meter.consume({"method":"thread/status/changed","params":{"threadId":"a","status":{"type":"active","activeFlags":["waitingOnApproval"]}}})
    assert f["kind"]==0 and f["state"]==3 and f["speed10"]==UNKNOWN
    assert meter.consume(delta(" next"),8)["speed10"]==UNKNOWN
    f=meter.consume({"method":"item/started","params":{"threadId":"a","item":{"type":"commandExecution"}}})
    assert f["state"]==2 and not f["kind"]
    f=meter.consume({"method":"turn/completed","params":{"threadId":"a","turn":{"id":"t","status":"completed"}}})
    assert f["state"]==5 and not f["kind"]
    meter=feed.StreamMeter(ENC)
    fixture=("栖光 — foo_bar(x) = 12.75. 中文和 English \n"*120)
    for i in range(0,len(fixture),4):
        meter.consume(delta(fixture[i:i+4]),i/40)
    exact=len(ENC.encode_ordinary(fixture))
    assert abs(meter.total-exact)<=1,(meter.total,exact)
    print("PASS 3 s window, no cross-thread mixing, BPE boundaries, tool/approval/stop, expected",exact,"computed",meter.total)
    with tempfile.TemporaryDirectory() as directory:
        with patch.object(feed,"DEST",Path(directory)/"adapter"):
            pre=dict(hook_event_name="PreModelRequest",turn_id="demo")
            post=dict(hook_event_name="PostModelRequest",turn_id="demo",status="completed",token_usage={"output_tokens":624})
            with patch("time.monotonic_ns",side_effect=[1000000000,11000000000]):
                feed.request_hook(pre)
                feed.request_hook(post)
            snap=json.loads((feed.DEST/"sample.json").read_text())
            assert snap["kind"]==2 and snap["ms"]==10000 and snap["speed10"]==624
            assert all(type(v) is int for v in snap.values())
            print("PASS request observation, no text or identifiers in sample")


def paced(seconds,probe):
    # Replay an entirely generated, one-token-per-word test fixture at 10 Hz.
    proc=subprocess.Popen([sys.executable,"-B",str(Path(feed.__file__)),"--stream","--model","gpt-5","--ready"],stdin=subprocess.PIPE,stdout=subprocess.PIPE,text=True)
    assert proc.stdout.readline().strip()=="READY"
    start=time.monotonic()
    readings=[]
    try:
        for i in range(int(seconds*10)):
            time.sleep(max(0,start+i/10-time.monotonic()))
            proc.stdin.write(json.dumps(delta(" test"*7))+"\n")
            proc.stdin.flush()
            if i>=25 and i%10==5:
                d=json.loads((feed.DEST/"sample.json").read_text())
                assert d['kind']==1,d
                readings.append(d["speed10"]/10)
                if probe and i==25:
                    msg=subprocess.check_output([probe,"--codex-probe"],text=True)
                    assert "speed_kind=1" in msg,msg
                print("sample",i,"token/s",readings[-1],"window_ms",d["ms"],flush=True)
        if readings:
            print("replay N",len(readings),"target",70,"median",statistics.median(readings),"max absolute error",round(max(abs(n-70) for n in readings),2))
    finally:
        proc.stdin.close()
        proc.wait(timeout=10)


if __name__=="__main__":
    tests()
    if len(sys.argv)>1:
        paced(float(sys.argv[1]),sys.argv[2] if len(sys.argv)>2 else "")
