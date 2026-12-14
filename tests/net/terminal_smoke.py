"""Optional Windows console smoke test. Run with pywinpty and a build directory."""
import contextlib
import re
import sys
import tempfile
import threading
import time
from pathlib import Path

from winpty import PtyProcess
from integration import port, process


def run(directory):
    backend, front = port(), port()
    while backend == front:
        front = port()
    with tempfile.TemporaryDirectory() as tmp, contextlib.ExitStack() as stack:
        stack.enter_context(process(str(directory / 'poker_svr.exe'), str(backend),
                                    str(Path(tmp) / 'log.jsonl'), '6000'))
        stack.enter_context(process(str(directory / 'conn_svr.exe'), str(front), str(backend)))
        user = PtyProcess.spawn([str(directory / 'client_svr.exe'), 'Ada', str(front)],
                                dimensions=(26, 96))
        stack.callback(user.close)
        output = []

        def receive():
            try:
                while True:
                    chunk = user.read(4096)
                    if not chunk:
                        break
                    output.append(chunk)
            except (EOFError, OSError):
                pass

        threading.Thread(target=receive, daemon=True).start()

        def wait_for(pattern):
            end = time.monotonic() + 5
            while time.monotonic() < end:
                plain = re.sub(r'\x1b\[[0-9;?]*[A-Za-z]', '', ''.join(output))
                if re.search(pattern, plain):
                    return plain
                time.sleep(0.05)
            raise AssertionError((pattern, ascii(plain[-1200:])))

        wait_for("S0 YOU")
        user.write("start\r")
        wait_for(r"YOUR TURN\s+6s")
        user.write("a")
        wait_for("> a")
        wait_for(r"YOUR TURN\s+5s[\s\S]*> a")
        user.write("1\r")
        wait_for("Hand complete")
        user.write("quit\r")
        print("Console hand completed with input held across timer refresh.")


if __name__ == "__main__":
    run(Path(sys.argv[1]).resolve())
