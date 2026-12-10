#!/usr/bin/env python3
"""Exercise the exact upper bound without building a 200 MB Python string."""
import sys
import time
from session import Session, assert_gone


def exercise(executable):
    s = Session(executable)
    try:
        s.create(9)
        s.create(12)
        s.create(10)
        s.command("heartbit 200", r"Ok")
        count = 100_000_000
        start = time.monotonic()
        s.p.stdin.write(f"exec 10 {count} ".encode())
        chunk = b"1 " * 100_000
        for _ in range(count // 100_000):
            view = memoryview(chunk)
            while view:
                written = s.p.stdin.write(view)
                if not written:
                    raise RuntimeError("failed to write input")
                view = view[written:]
        s.p.stdin.write(b"\n")
        s.send("exec 9 2 1 2")
        s.expect(r"Ok:10: 100000000", timeout=60)
        s.expect(r"Ok:9: 3")
        assert not s.backlog, s.backlog
        print(f"100 million numbers: OK ({time.monotonic() - start:.2f} s)", flush=True)
    finally:
        s.close()
    for pid in s.pids:
        assert_gone(pid)


if __name__ == "__main__":
    exercise(sys.argv[1])
