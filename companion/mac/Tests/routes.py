"""One loopback-only transaction switches Mac -> Codex -> Mac and checks the actual app frames."""
from pathlib import Path
import tempfile, os, sys, time, subprocess, hashlib, hmac, socket
from cryptography.hazmat.primitives.ciphers.aead import AESGCM

exe=Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory(dir=Path(sys.argv[2]).resolve()) as temp, socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as sock:
    os.environ.update(CODEX_HOME=temp,TMPDIR=temp)
    os.environ.pop('CODEX_THREAD_ID',None)
    tempfile.tempdir=None
    sys.path.insert(0,str(Path(__file__).resolve().parents[2]/'codex'))
    import codex_feed as feed
    assert feed.DEST.parent.resolve()==Path(temp)
    secret=os.urandom(32)
    key=Path(temp)/'pair.bin'
    key.touch(mode=0o600)
    key.write_bytes(secret)
    sid=b'd72b11a03456a7cd'
    tag=hmac.new(secret,sid,hashlib.sha256).hexdigest()[:16].encode('ascii')
    sock.bind(('127.0.0.1',41015))
    sock.settimeout(8)
    proc=subprocess.Popen([str(exe),'--wifi','127.0.0.1','--store',temp,'--csv','--rounds','4','--interval-ms','220','--timeout','10','--codex-on'],stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
    apps=[13,14,14,13,13]
    i=0
    try:
        while i<4:
            raw,src=sock.recvfrom(1024)
            if raw==b'QG?1\n':
                sock.sendto(b'QG!1 '+sid+b' 1 13 127.0.0.1 '+tag+b'\n',src)
                continue
            assert raw.startswith(b'QGD1 ')
            msg=bytes.fromhex(raw.split()[1].decode())
            frame=AESGCM(secret).decrypt(msg[:12],msg[12:],None)
            cmd,_sid,seq,*numbers=frame.split()
            f=[int(a) for a in numbers]
            assert cmd==b'D' and _sid==sid and len(f)==45
            if apps[i]==13:
                assert f[0]&4 and not f[0]&24 and f[5] not in (0,4294967295) and f[21]==0 and f[27]==0
            elif f[0]&2:
                raise RuntimeError("The user session is locked. Codex values were redacted.")
            else:
                assert not f[0]&4 and f[0]&24==24 and f[5]==4294967295
                assert [f[n] for n in (21,22,24,25,27,42)]==[9999,1,700,777,1,3000],f[21:28]
            print('PASS app',apps[i],'flags',f[0],'kind',f[27])
            i+=1
            if apps[i]==14:
                now=int(time.time())
                feed.publish(dict(stamp=now,started=now-20,kind=1,state=1,speed10=700,output=777,ms=3000))
            sock.sendto(b'QGA1 '+sid+b' '+seq+b' '+str(apps[i]).encode()+b' 1300 0\n',src)
        out,err=proc.communicate(timeout=6)
        assert proc.returncode==0 and len(out.splitlines())==5 and "displayed=4" in err
    finally:
        if proc.poll() is None:proc.terminate();proc.wait()
