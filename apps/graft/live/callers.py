# Calls the shop on PORT all the time until `stop` exists, and says what came back.
import collections, os, socket, sys, threading
import itertools; turn = itertools.count()
port = int(sys.argv[1]) if len(sys.argv) > 1 else 8088
seen = collections.Counter(); lock = threading.Lock()
def call():
    while not os.path.exists("stop"):
        try:
            c = socket.create_connection(("127.0.0.1", port), 5); c.sendall((b"GET /a" if next(turn) % 4 else b"GET /b") + b" HTTP/1.1\r\n\r\n"); got = b""
            while (b := c.recv(4096)): got += b
            what = got.split(b"\r\n\r\n", 1)[1].decode().strip() if b"\r\n\r\n" in got else "nothing"
        except Exception as e: what = "failed: " + type(e).__name__
        with lock: seen[what] += 1
ts = [threading.Thread(target=call) for _ in range(8 if len(sys.argv) < 2 else 2)]
[t.start() for t in ts]; [t.join() for t in ts]
for k, n in sorted(seen.items()): print(n, k)
