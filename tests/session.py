"""Small harness for real subprocess and IPC tests."""
import os
import re
import select
import signal
import subprocess
import time

class Session:
    def __init__(self, executable):
        self.p = subprocess.Popen(
            [executable], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=None, bufsize=0,
        )
        self.buffer = b""
        self.backlog = []
        self.pids = set()

    def send(self, command):
        self.p.stdin.write((command + "\n").encode())
        self.p.stdin.flush()

    def line(self, deadline):
        while b"\n" not in self.buffer:
            remaining = deadline - time.monotonic()
            if remaining <= 0 or not select.select([self.p.stdout], [], [], remaining)[0]:
                raise AssertionError("timeout; unmatched output: " + repr(self.backlog))
            chunk = os.read(self.p.stdout.fileno(), 65536)
            if not chunk:
                raise AssertionError("controller exited: " + str(self.p.poll()))
            self.buffer += chunk
        line, self.buffer = self.buffer.split(b"\n", 1)
        return line.decode()

    def expect(self, pattern, timeout=12):
        deadline = time.monotonic() + timeout
        for index, line in enumerate(self.backlog):
            if re.fullmatch(pattern, line):
                return self.backlog.pop(index)
        while True:
            line = self.line(deadline)
            if re.fullmatch(pattern, line):
                return line
            self.backlog.append(line)

    def command(self, command, pattern):
        self.send(command)
        return self.expect(pattern)

    def create(self, id_, parent=None):
        command = f"create {id_}" + ("" if parent is None else f" {parent}")
        pid = int(self.command(command, r"Ok: [0-9]+").split()[1])
        self.pids.add(pid)
        return pid

    def close(self):
        try:
            if self.p.poll() is None:
                self.p.stdin.close()
                self.p.wait(timeout=15)
            assert self.p.returncode == 0, self.p.returncode
        finally:
            if self.p.poll() is None:
                self.p.kill()
                self.p.wait()
            # On assertion failure, clean up a worker stopped with SIGSTOP too.
            for pid in self.pids:
                try:
                    os.kill(pid, signal.SIGCONT)
                except ProcessLookupError:
                    pass
            self.p.stdout.close()


def assert_gone(pid):
    try:
        os.kill(pid, 0)
    except ProcessLookupError:
        return
    raise AssertionError(f"worker {pid} still exists")


