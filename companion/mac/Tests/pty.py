"""Exercise the USB framing and pairing only against a local pseudo-terminal."""
from pathlib import Path
import datetime,json,hashlib,hmac,os,sys,tempfile,subprocess,select,time,stat
from cryptography.hazmat.primitives.ciphers.aead import AESGCM

exe=Path(sys.argv[1]).resolve()
temp=Path(sys.argv[2]).resolve()
with tempfile.TemporaryDirectory(dir=temp) as folder:
    master,slave=os.openpty()
    name=os.ttyname(slave)
    assert name.startswith('/dev/ttys') and name[9:].isdigit()
    extra=['--usb',name,'--rounds','4','--csv','--interval-ms','150','--timeout','7','--store',folder]
    # Simulate the smallest useful local Codex interval. No user's home or session file is read.
    base=Path(folder)
    now=int(time.time())
    work=base/'sessions'/time.strftime('%Y/%m/%d')
    work.mkdir(parents=True)
    records=[]
    for stamp,count in [(now-10,800),(now-5,1000)]:
        records.append(dict(type='token_usage_record',timestamp=datetime.datetime.fromtimestamp(stamp,datetime.timezone.utc).isoformat(timespec='milliseconds'),payload=dict(turn_id='a',root_turn_id='a',turn_token_usage=dict(output_tokens=count))))
    records.insert(0,dict(type='event_msg',timestamp=datetime.datetime.fromtimestamp(now-12,datetime.timezone.utc).isoformat(timespec='milliseconds'),payload=dict(type='task_started',turn_id='a',started_at=now-12)))
    records.insert(0,dict(type='session_meta',payload=dict(source='desktop')))
    (work/'rollout-main.jsonl').write_text(''.join(json.dumps(r,separators=(',',':'))+'\n' for r in records))
    profile=dict(os.environ,CODEX_HOME=folder,TMPDIR=folder)
    profile.pop('CODEX_THREAD_ID',None)
    proc=subprocess.Popen([str(exe),*extra,'--pair','--codex-on'],stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True,env=profile)
    sid=b'abcdef1098765432'
    key=None
    frames=0
    try:
        buf=b''
        while frames<4 and proc.poll() is None:
            ready,_,_=select.select([master],[],[],1.5)
            if not ready:continue
            buf+=os.read(master,2048)
            while b'\n' in buf:
                line,buf=buf.split(b'\n',1)
                if line==b'QG?1':
                    os.write(master,b'I (4567) app: ready\r\n'+b'x'*500+b'\n')
                    if key is None:
                        os.write(master,b'QG!1 '+sid+b' 0 14 0.0.0.0 0\r\n')
                    else:
                        tag=hmac.new(key,sid,hashlib.sha256).hexdigest()[:16].encode('ascii')
                        os.write(master,b'QG!1 '+sid+b' 1 14 0.0.0.0 '+tag+b'\r\n')
                elif line.startswith(b'QGP1 '):
                    key=bytes.fromhex(line.split()[1].decode())
                    assert len(key)==32
                elif line.startswith(b'QGD1 '):
                    assert key
                    v=bytes.fromhex(line.split()[1].decode())
                    d=AESGCM(key).decrypt(v[:12],v[12:],None)
                    cmd,s,seq,*fields=d.split()
                    assert cmd==b'D' and s==sid and len(fields)==45
                    if int(fields[0])&2:
                        assert int(fields[21])==0
                    else:
                        assert [int(fields[i]) for i in [24,25,27,42]]==[400,1000,3,5000],(fields[0],fields[21:28],fields[42])
                    os.write(master,b'QGA1 '+sid)
                    time.sleep(0.003)
                    os.write(master,b' '+seq+b' 14 1530 0\r\n')
                    frames+=1
        out,err=proc.communicate(timeout=4)
        assert proc.returncode==0 and frames==4,err
        assert key.hex() not in out+err
        file=Path(folder)/'pair.bin'
        assert stat.S_IMODE(file.stat().st_mode)==0o600 and file.read_bytes()==key
        print("PASS: local PTY onboarding, private key file, log isolation, fragmented ACKs and 4 encrypted frames")
    finally:
        if proc.poll() is None:proc.terminate();proc.wait()
        os.close(master);os.close(slave)
