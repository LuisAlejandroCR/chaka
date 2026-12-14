#!/usr/bin/env python3
"""pages.py: the public page on this computer: wrangler pages dev with its local table and a key made for the test. Nothing of it
touches the account of Cloudflare. test_relay.py and check_live.py use it. Differs from live_server.py, which has no receiver.
"""
import contextlib
import os
import secrets
import shutil
import socket
import subprocess
import tempfile
import time
import urllib.error
import urllib.request

WEB = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
PORT, HERE, URL = 8790, 8791, "http://127.0.0.1:8790"  # the public page, and live_server.py, the one that sends to it
KEY = secrets.token_urlsafe(32)


def wrangler(*what):
    return [shutil.which("npx"), "--no-install", "wrangler", *what]


def end(p):
    """wrangler is a family of processes, and the port goes with the last one."""
    if os.name == "nt":
        subprocess.run(["taskkill", "/T", "/F", "/PID", str(p.pid)], capture_output=True)
    else:
        p.terminate()
    p.wait()


def free(*ports):
    """A run that shares a port with somebody else's does not count."""
    for port in ports:
        with socket.socket() as s:
            if s.connect_ex(("127.0.0.1", port)) == 0:
                raise SystemExit(f"port {port} is busy: this run would not count")


@contextlib.contextmanager
def pages(key=KEY):
    """Starts it with an empty table, waits until it answers, and leaves nothing."""
    free(PORT, HERE)
    env = {**os.environ, "CI": "1", "WRANGLER_SEND_METRICS": "false"}
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as folder:
        subprocess.run(wrangler("d1", "execute", "chaka-live", "--local", "--persist-to", folder, "--file", "relay/table.sql"),
                       cwd=WEB, env=env, check=True, capture_output=True)
        with open(os.path.join(folder, "log"), "w+", encoding="utf-8", errors="replace") as log:
            p = subprocess.Popen(wrangler("pages", "dev", "--ip", "127.0.0.1", "--port", str(PORT), "--persist-to", folder, "--binding", f"CHAKA_LIVE_KEY={key}"),
                                 cwd=WEB, env=env, stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT)
            try:
                for _ in range(120):
                    with contextlib.suppress(OSError, urllib.error.URLError):
                        if urllib.request.urlopen(URL + "/live/state", timeout=5).status == 200:
                            break
                    if p.poll() is not None:
                        break
                    time.sleep(0.5)
                else:
                    raise RuntimeError("wrangler does not answer")
                if p.poll() is not None:
                    log.seek(0)
                    raise RuntimeError(log.read()[-2000:])
                yield URL
            finally:
                end(p)
