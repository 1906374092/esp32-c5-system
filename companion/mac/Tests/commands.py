"""A local fake board tests challenge binding, at-most-once replies, and bench isolation."""
import hashlib, hmac, os, socket, subprocess, sys, tempfile
from pathlib import Path
from cryptography.hazmat.primitives.ciphers.aead import AESGCM

with tempfile.TemporaryDirectory(dir=sys.argv[2]) as path, socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as udp:
    key = os.urandom(32)
    (Path(path) / 'pair.bin').touch(mode=0o600)
    (Path(path) / 'pair.bin').write_bytes(key)
    aes = AESGCM(key)
    sid = b'6b789abcdef12345'
    proof = hmac.new(key, sid, hashlib.sha256).hexdigest()[:16].encode()
    udp.bind(('127.0.0.1', 41015))
    udp.settimeout(3)
    args = [sys.argv[1], '--wifi', '127.0.0.1', '--control-bench', '--ping', '--rounds', '2',
            '--timeout', '10', '--csv', '--store', path]
    p = subprocess.Popen(args, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    try:
        def read():
            data, addr = udp.recvfrom(1500)
            assert addr == peer and data.startswith(b'QGX1 ')
            blob = bytes.fromhex(data[5:].decode())
            return aes.decrypt(blob[:12], blob[12:], None).split()
        def command(seq, action, token):
            body = b' '.join([b'C', sid, str(seq).encode(), token, str(action).encode(), b'0'])
            nonce = os.urandom(12)
            data = nonce + aes.encrypt(nonce, body, None)
            udp.sendto(b'QGX1 ' + data.hex().encode() + b'\n', peer)
        data, peer = udp.recvfrom(1500)
        assert data == b'QG?1\n'
        udp.sendto(b'QG!1 '+sid+b' 1 17 127.0.0.1 '+proof+b'\n', peer)
        s = read()
        assert s[0] == b'S' and len(s)==16 and len(s[9])==48 and int(s[4]) & 18432 == 18432
        deck=bytes.fromhex(s[9].decode())
        assert list(deck[:8])==[23,22,16,9,5,6,7,8] and min(deck)>=4
        challenge = s[3]
        # Retired actions must be discarded before dispatch, without advancing the sequence.
        for action in [1,2,3]:
            command(20+action,action,challenge)
        command(10, 31, b'wrong')
        command(1, 8, challenge)
        assert read() == [b'R',sid,b'1',challenge,b'1']
        command(2, 31, challenge)
        ok = [b'R',sid,b'2',challenge,b'0']
        assert read() == ok
        command(2, 31, challenge)
        assert read() == ok
        udp.sendto(b'QGB1 2 0 1320\n',peer)
        command(1, 31, challenge)
        command(3, 31, challenge)
        assert read() == [b'R',sid,b'3',challenge,b'0']
        udp.sendto(b'QGB1 3 0 1560\n',peer)
        out,err=p.communicate(timeout=3)
        assert p.returncode==0 and len(out.splitlines())==3 and "requests=2 acks=2 errors=0" in err,(out,err)
        assert key.hex() not in out+err
        print("PASS: encrypted command session, stale challenge, command whitelist, duplicate response, matching RTT reports")
    finally:
        if p.poll() is None:
            p.terminate()
            p.wait()
