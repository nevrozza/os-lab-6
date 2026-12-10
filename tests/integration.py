#!/usr/bin/env python3
"""Check the required commands, asynchronous IPC and worker failure."""
import os
import signal
import sys
import time

from session import Session, assert_gone


def exercise(executable):
    s = Session(executable)
    try:
        root = s.create(9, -1)
        s.create(7, 9)
        right = s.create(12, 9)
        s.create(10, 12)
        leaf = s.create(20)
        s.create(1)
        s.command("create 9", r"Error: Already exists")
        s.command("create 8 99", r"Error: Parent not found")
        s.command("remove 999", r"Error: Not found")
        s.command("exec 999 1 4", r"Error:999: Not found")
        s.command("exec 10 0", r"Error:10: Invalid arguments")
        s.command("exec 10 100000001", r"Error:10: Invalid arguments")

        # Stop one real worker. Another branch must still compute
        # while the stopped worker's request remains pending.
        os.kill(leaf, signal.SIGSTOP)
        try:
            s.send("exec 20 2 10 20")
            s.send("exec 1 3 1 -2 6")
            s.expect(r"Ok:1: 5", timeout=4)
            assert "Ok:20: 30" not in s.backlog
        finally:
            os.kill(leaf, signal.SIGCONT)
        s.expect(r"Ok:20: 30")

        # A request larger than one IPC packet.
        n = 10000
        s.command("exec 10 " + str(n) + " " + "2 " * n, r"Ok:10: 20000")

        # Removing the root with two children must preserve the other nodes.
        s.command("remove 9", r"Ok")
        assert_gone(root)
        for id_ in (7, 12, 10, 20, 1):
            s.command(f"exec {id_} 1 123", rf"Ok:{id_}: 123")
        s.command("remove 1", r"Ok")

        s.command("heartbit 200", r"Ok")
        time.sleep(0.7)
        os.kill(right, signal.SIGKILL)
        for id_ in (12, 20):
            s.expect(rf"Heartbit: node {id_} is unavailable now", timeout=5)
        s.command("ping 20", r"Ok: 0")
        s.command("exec 20 1 2", r"Error:20: Node is unavailable")
        s.command("exec 7 2 4 5", r"Ok:7: 9")
        s.command("create 30", r"Error: Parent is unavailable")
        s.command("remove 12", r"Error: Node is unavailable")
        s.send("exit")
        assert s.p.wait(timeout=15) == 0
        for pid in s.pids:
            assert_gone(pid)
        assert not s.backlog, s.backlog
    finally:
        s.close()


if __name__ == "__main__":
    exercise(sys.argv[1])
    print("integration: OK")
