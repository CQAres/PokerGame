"""Real loopback integration test. Requires only the Python standard library."""
import contextlib
import json
from pathlib import Path
import socket
import struct
import subprocess
import sys
import tempfile
import time


def port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


@contextlib.contextmanager
def process(*args):
    proc = subprocess.Popen(args, stdout=subprocess.PIPE, stdin=subprocess.PIPE, text=True)
    try:
        assert proc.stdout.readline(), args
        yield proc
    finally:
        if proc.poll() is None:
            proc.terminate()
        proc.wait(timeout=5)
        proc.stdout.close()
        proc.stdin.close()


class Client:
    def __init__(self, address):
        self.sock = socket.create_connection(("127.0.0.1", address), timeout=5)
        self.stream = self.sock.makefile("rb")
        self.seq = 0

    def close(self):
        self.stream.close()
        self.sock.close()

    def read(self):
        length, = struct.unpack("!I", self.stream.read(4))
        message = json.loads(self.stream.read(length))
        assert message["v"] == 1
        return message

    def request(self, command, data=None, *, error=None, key=None):
        self.seq += 1
        key = key or str(self.seq)
        body = json.dumps(dict(v=1, type=command, request_id=key, data=data or {})).encode()
        self.sock.sendall(struct.pack("!I", len(body)) + body)
        while True:
            response = self.read()
            if response.get("type") != "snapshot":
                break
        assert response["request_id"] == key, response
        if error:
            assert response["error"]["code"] == error, response
            return
        assert response["ok"], response
        return response["data"]

    def wait(self, predicate):
        deadline = time.monotonic() + 6
        while time.monotonic() < deadline:
            state = self.request("get_state")
            if predicate(state):
                return state
            time.sleep(0.02)
        raise AssertionError(state)


def run(server, gateway, cli, sim):
    backend, front = port(), port()
    while front == backend:
        front = port()
    with tempfile.TemporaryDirectory() as tmp, contextlib.ExitStack() as stack:
        path = Path(tmp) / "archive.jsonl"
        stack.enter_context(process(gateway, str(front), str(backend)))
        # An unavailable backend must only close its own route.
        with socket.create_connection(("127.0.0.1", front), timeout=6) as early:
            try:
                assert early.recv(1) == b""
            except ConnectionResetError:
                pass
        stack.enter_context(process(server, str(backend), str(path), "1500"))
        a, b = Client(front), Client(front)
        stack.callback(a.close)
        stack.callback(b.close)
        a.request("start", error="login_required")
        for seat, client in enumerate((a, b)):
            client.request("login", {"name": str(seat)})
            assert client.request("join_table")["seat"] == seat
        a.request("start")
        view = a.wait(lambda s: "turn_id" in s)
        other = b.request("get_state")
        assert not other["legal_actions"] and "turn_id" not in other
        assert not other["players"][0]["hole_cards"]
        assert len(view["players"][0]["hole_cards"]) == 2
        assert "hand_seed" not in view
        choice = dict(turn_id=view["turn_id"], action_id="a2")
        b.request("action", choice, error="stale_turn")
        a.request("action", dict(choice, action={}), error="invalid_request")
        receipt = a.request("action", choice, key="call")
        assert receipt == a.request("action", choice, key="call")
        a.request("action", choice, error="stale_turn")
        second = b.wait(lambda s: "turn_id" in s)
        b.request("action", dict(turn_id=second["turn_id"],
                                 action=dict(kind="raise_to", target_total=40)))
        view = a.wait(lambda s: "turn_id" in s)
        a.request("action", dict(turn_id=view["turn_id"], action_id="a1"))
        a.wait(lambda s: s["finished"])
        a.request("start")
        a.wait(lambda s: "turn_id" in s)
        b.wait(lambda s: "turn_id" in s)  # A expires with chips to call.
        b.close()
        a.wait(lambda s: s["finished"] and s["players"][1]["id"] == 0)
        assert len(path.read_text().splitlines()) == 2
        subprocess.run([sim, "--replay", str(path)], check=True, timeout=5)
        with process(cli, "Charlie", str(front)) as user:
            assert json.loads(user.stdout.readline())["ok"]
            assert json.loads(user.stdout.readline())["data"]["seat"] == 1
            user.stdin.write("quit\n")
            user.stdin.flush()
            assert user.wait(timeout=5) == 0


if __name__ == "__main__":
    run(*sys.argv[1:])
