"""Measure synthetic file writes through the real CLI and a loopback-only fake display."""
from pathlib import Path
from datetime import datetime, timezone
from cryptography.hazmat.primitives.ciphers.aead import AESGCM
import hashlib, hmac, json, os, socket, statistics, subprocess, sys, tempfile, time

exe=Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory(dir=Path(sys.argv[2]).resolve()) as temp, socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as sock:
    env=dict(os.environ,CODEX_HOME=temp,TMPDIR=temp)
    env.pop('CODEX_THREAD_ID',None)
    key=os.urandom(32)
    store=Path(temp)/'pair.bin'
    store.touch(mode=0o600)
    store.write_bytes(key)
    session=Path(temp)/'sessions'/datetime.now().strftime('%Y/%m/%d')
    session.mkdir(parents=True)
    file=session/'rollout-test.jsonl'
    epoch=time.time()-60
    def line(kind,index,payload):
        d=datetime.fromtimestamp(epoch+index,timezone.utc)
        record=dict(timestamp=d.isoformat(timespec='milliseconds'),type=kind,payload=payload)
        return (json.dumps(record,separators=(',',':'))+'\n').encode()
    def usage(index):
        return line('token_usage_record',index,dict(turn_id='u',turn_token_usage=dict(output_tokens=100+70*index)))
    def append(blob):
        with file.open('ab',buffering=0) as writer:
            writer.write(blob)
        return time.monotonic_ns()
    append(line('session_meta',-1,dict(source='desktop'))+usage(0))
    sid=b'd72b11a03456a7cd'
    tag=hmac.new(key,sid,hashlib.sha256).hexdigest()[:16].encode()
    sock.bind(('127.0.0.1',41015))
    sock.settimeout(4)
    proc=subprocess.Popen([str(exe),'--wifi','127.0.0.1','--store',temp,'--csv','--rounds','12',
                           '--interval-ms','1000','--timeout','15','--codex-on','--push'],
                          stdout=subprocess.PIPE,stderr=subprocess.PIPE,env=env,text=True)
    def frame(output):
        raw,peer=sock.recvfrom(1024)
        assert raw.startswith(b'QGD1 '),raw[:6]
        msg=bytes.fromhex(raw.split()[1].decode())
        marker,session,seq,*fields=AESGCM(key).decrypt(msg[:12],msg[12:],None).split()
        assert marker==b'D' and session==sid and len(fields)==45
        f=list(map(int,fields))
        assert not f[0]&2,'unlock Mac to run this synthetic test'
        if output is None:
            assert f[0]&4 and not f[0]&24 and f[21]==0
        else:
            assert f[0]&24==24 and f[25]==output,(f[0],f[25],output)
            if output>100:assert f[24]==700 and f[27]==3
        return seq,peer
    def ack(tx,app=14):
        seq,peer=tx
        sock.sendto(b'QGA1 '+sid+b' '+seq+b' '+str(app).encode()+b' 0 0\n',peer)
        row=proc.stdout.readline()
        assert row.startswith(seq.decode()+','),row
        return time.monotonic_ns()
    def quiet(period):
        sock.settimeout(period)
        try:
            sock.recvfrom(1024)
            raise AssertionError('unexpected packet')
        except socket.timeout:pass
        finally:sock.settimeout(4)
    try:
        msg,peer=sock.recvfrom(1024)
        assert msg==b'QG?1\n'
        sock.sendto(b'QG!1 '+sid+b' 1 14 127.0.0.1 '+tag+b'\n',peer)
        assert proc.stdout.readline().startswith('seq,')
        ack(frame(100))
        times=[]
        for i in range(1,8):
            time.sleep(.09)
            if i==3:
                append(usage(i-1)+line('irrelevant',i,{})+usage(i)[:-1])
                quiet(.12)
                start=append(b'\n')
            else:start=append(usage(i))
            end=ack(frame(100+70*i))
            times.append((end-start)/1e6)
        print('synthetic append -> loopback ACK observed in CLI CSV (ms)',[round(t,1) for t in times])
        assert statistics.median(times)<150 and max(times)<500,times
        append(usage(8))
        prev=frame(660)
        append(usage(9))
        time.sleep(.08)
        append(usage(10))
        quiet(.12)
        ack(prev)
        ack(frame(800),13)
        append(usage(11))
        quiet(.22)
        ack(frame(None),14)
        ack(frame(870))
        proc.wait(timeout=3)
        assert proc.returncode==0,proc.stderr.read()
        print('PASS: merged writes, partial lines, duplicate filtering, ACK backpressure, stop and restart')
    finally:
        if proc.poll() is None:proc.terminate();proc.wait()
