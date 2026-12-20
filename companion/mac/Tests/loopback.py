"""USB and UDP use the same authenticated payload. This local verifier never touches a board."""
from pathlib import Path
from cryptography.hazmat.primitives.ciphers.aead import AESGCM
import hashlib, hmac, os, socket, subprocess, sys, tempfile, threading, time, re

exe=Path(sys.argv[1]).resolve()
temp=Path(sys.argv[2]).resolve()
with tempfile.TemporaryDirectory(dir=temp) as d, socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as sock:
    secret=os.urandom(32)
    p=Path(d)/'pair.bin'
    p.touch(mode=0o600)
    p.write_bytes(secret)
    sock.bind(('127.0.0.1',41015))
    sock.settimeout(6)
    sid=b'abcdef1234567890'
    tag=hmac.new(secret,sid,hashlib.sha256).hexdigest()[:16].encode('ascii')
    proc=subprocess.Popen([str(exe),'--wifi','127.0.0.1','--store',d,'--csv','--rounds','6','--interval-ms','220','--timeout','5'],stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
    frames=[]
    try:
        while len(frames)<6:
            data,peer=sock.recvfrom(2048)
            if data==b'QG?1\n':
                echo=b'QG!1 '+sid+b' 1 13 127.0.0.1 '
                sock.sendto(echo+b'badbadbadbadbadb\n',peer)
                sock.sendto(echo+tag+b'\n',peer)
                continue
            assert data.startswith(b'QGD1 ') and data.endswith(b'\n') and len(data)<1000
            combined=bytes.fromhex(data.split()[1].decode())
            plain=AESGCM(secret).decrypt(combined[:12],combined[12:],None)
            marker,session,seq,*fields=plain.split()
            assert marker==b'D' and session==sid and len(fields)==45
            assert all(0<=int(x)<(1<<32) for x in fields)
            assert int(fields[0])&4 and (int(fields[0])&24)==0
            assert int(fields[21])==0 and int(fields[24])==0xffffffff
            assert int(fields[4])<=int(fields[5])
            assert not frames or int(seq)>frames[-1]
            frames.append(int(seq))
            sock.sendto(b'QGA1 '+sid+b' 123 13 123 0\n',peer)
            ack=b'QGA1 '+sid+b' '+seq+b' 13 123 0\n'
            sock.sendto(ack,peer)
            sock.sendto(ack,peer)
        out,err=proc.communicate(timeout=6)
        assert proc.returncode==0 and len(out.splitlines())==7, (out,err)
        assert secret.hex() not in out+err
        assert 'displayed=6' in err
        print("PASS: 6 encrypted UDP loopback frames, verified 45 fields, deduplicated ACKs")
    finally:
        if proc.poll() is None: proc.terminate();proc.wait()
