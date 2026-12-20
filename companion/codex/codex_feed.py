#!/usr/bin/env python3
"""Optional one-way adapters. A stream is a copy of already authorized app-server notifications."""
import argparse
import hashlib
import json
import os
from collections import deque
from pathlib import Path
import stat
import sys
import tempfile
import time

UNKNOWN = 0xffffffff
DEST = Path(tempfile.gettempdir()) / ("qiguang-codex-" + str(os.getuid()))


def safe_dir():
    DEST.mkdir(mode=0o700, exist_ok=True)
    info = DEST.lstat()
    if not stat.S_ISDIR(info.st_mode) or info.st_uid != os.getuid() or info.st_mode & 0o077:
        raise PermissionError("unsafe temporary directory")


def publish(frame):
    # One bounded, anonymous numeric snapshot. Expires in the reader even if this process crashes.
    safe_dir()
    with tempfile.NamedTemporaryFile(dir=DEST, mode="w", delete=False) as out:
        json.dump(frame, out, separators=(",", ":"))
    os.replace(out.name, DEST / "sample.json")


def request_hook(event):
    """Diagnostics only. Never return a decision or put metadata on stdout."""
    if event.get("agent_id") or event.get("agent_type"):
        return
    name = event.get("hook_event_name")
    turn = event.get("turn_id")
    if name not in ("PreModelRequest", "PostModelRequest") or not isinstance(turn, str) or not turn:
        return
    safe_dir()
    # The same user may have multiple concurrent turns. No original identifiers are stored.
    key = hashlib.sha256(turn.encode()).hexdigest()[:24]
    stamp = DEST / ("pending-" + key)
    now = time.monotonic_ns()
    if name == "PreModelRequest":
        for old in DEST.glob("pending-*"):
            try:
                if time.time() - old.lstat().st_mtime > 600:
                    old.unlink()
            except OSError:
                pass
        try:
            with stamp.open("xt") as f:
                f.write(str(now))
        except FileExistsError:
            # Overlapping attempts cannot be paired safely.
            stamp.unlink(missing_ok=True)
        return
    try:
        with stamp.open("rt") as f:
            start = int(f.read(32))
    except (ValueError, OSError):
        return
    finally:
        stamp.unlink(missing_ok=True)
    ms = (now-start)//1_000_000
    usage = event.get("token_usage") or {}
    if not isinstance(usage, dict):
        return
    n = usage.get("output_tokens", usage.get("outputTokens"))
    if event.get("status") != "completed" or type(n) is not int or not 0 <= n < UNKNOWN or not 100 <= ms <= 600_000:
        return
    end = int(time.time())
    publish(dict(stamp=end, started=end-ms//1000, kind=2, state=9,
                 speed10=round(n*10000/ms), output=n, ms=ms))


class StreamMeter:
    """Retokenize the last boundary, not individual transport chunks or an entire growing answer."""
    def __init__(self, enc):
        self.enc = enc
        self.thread = self.turn = None
        self.reset()

    def reset(self):
        self.total = 0
        self.started = int(time.time())
        self.item = self.last = None
        self.prev = 0
        self.tail = ""
        self.samples = deque()

    def idle(self, state, stamp):
        self.samples.clear()
        self.item = self.last = None
        self.tail = ""
        self.prev = 0
        return dict(stamp=stamp, started=self.started, kind=0, state=state,
                    speed10=UNKNOWN, output=self.total, ms=0)

    def consume(self, obj, now=None):
        now = time.monotonic() if now is None else now
        stamp = int(time.time())
        method, p = obj.get("method"), obj.get("params") or {}
        if not isinstance(p, dict):
            return None
        thread = p.get("threadId")
        if not thread or (self.thread is not None and thread != self.thread):
            return None
        if method not in ("turn/started", "turn/completed", "thread/status/changed",
                          "item/started", "item/completed", "item/agentMessage/delta"):
            return None
        if self.thread is None and method not in ("turn/started","item/agentMessage/delta"):
            return None
        self.thread = thread
        turn = p.get("turnId") or (p.get("turn") or {}).get("id")
        if method == "turn/started":
            self.turn = turn
            self.reset()
            return self.idle(7, stamp)
        if turn and self.turn and self.turn != turn:
            return None
        if method == "thread/status/changed":
            status = p.get("status") or {}
            flags = status.get("activeFlags") or []
            if "waitingOnApproval" in flags:
                return self.idle(3, stamp)
            if "waitingOnUserInput" in flags:
                return self.idle(4, stamp)
            if status.get("type") in ("idle","notLoaded","systemError"):
                return self.idle(0, stamp)
            return None
        if method == "turn/completed":
            return self.idle(5 if p.get("turn",{}).get("status")=="completed" else 6, stamp)
        if method == "item/started" and (p.get("item") or {}).get("type") in (
                "commandExecution","fileChange","mcpToolCall","dynamicToolCall","webSearch"):
            return self.idle(2, stamp)
        if method == "item/completed" and (p.get("item") or {}).get("id") == self.item:
            return self.idle(7, stamp)
        if method != "item/agentMessage/delta":
            return None
        delta = p.get("delta")
        if not isinstance(delta, str) or not delta or not p.get("itemId"):
            return None
        self.turn = turn or self.turn
        if self.item != p["itemId"] or (self.last is not None and now - self.last > 3):
            self.idle(7, stamp)
            self.item = p["itemId"]
        self.last = now
        chunk = self.tail + delta
        self.total += len(self.enc.encode_ordinary(chunk)) - self.prev
        self.tail = chunk[-512:]
        self.prev = len(self.enc.encode_ordinary(self.tail))
        self.samples.append((now, self.total))
        while len(self.samples) > 1 and self.samples[0][0] < now - 3:
            self.samples.popleft()
        then, count = self.samples[0]
        ms = round(1000 * (now-then))
        if ms < 1000 or self.total <= count:
            return dict(stamp=stamp, started=self.started, kind=0, state=1, speed10=UNKNOWN,
                        output=self.total, ms=0)
        return dict(stamp=stamp, started=self.started, kind=1, state=1,
                    speed10=round((self.total-count)*10000/ms), output=self.total, ms=ms)


def main():
    ap=argparse.ArgumentParser()
    which=ap.add_mutually_exclusive_group(required=True)
    which.add_argument("--hook",action="store_true")
    which.add_argument("--stream",action="store_true")
    ap.add_argument("--model")
    ap.add_argument("--ready", action="store_true", help="Emit READY once the tokenizer is loaded")
    args=ap.parse_args()
    if args.hook:
        try:
            request_hook(json.load(sys.stdin))
        except Exception:
            pass
        return
    if not args.model:
        ap.error("Specify the model used by the monitored stream.")
    try:
        import tiktoken
        enc=tiktoken.encoding_for_model(args.model)
    except Exception:
        ap.error("No available tokenizer for this model. No estimates were sent.")
    meter=StreamMeter(enc)
    if args.ready:
        print("READY", flush=True)
    last=None
    for line in sys.stdin.buffer:
        try:
            if len(line)>1_048_576:
                continue
            obj=json.loads(line)
            if not isinstance(obj,dict):
                continue
            frame=meter.consume(obj)
        except (ValueError,AttributeError,TypeError,UnicodeError):
            continue
        now=time.monotonic()
        if frame is not None and (last is None or frame["state"]!=1 or now-last>=.25):
            publish(frame)
            last=now


if __name__=="__main__":
    main()
