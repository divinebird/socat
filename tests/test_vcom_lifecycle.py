"""Regressions for process lifecycle around an in-process worker."""
import queue
import socket
import subprocess
import threading
import unittest

from test_socat import EXE, ENV


class VcomLifecycle(unittest.TestCase):
    def test_nofork_exec_cannot_replace_the_live_emulator(self):
        result = subprocess.run(
            [str(EXE), "VCOM-USBIP:ExecCheck1", "EXEC:/usr/bin/true,nofork"],
            input=b"", capture_output=True, env=ENV, timeout=5)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn(b"nofork is unavailable while VCOM is active", result.stderr)

    def test_fork_with_an_active_emulator_fails_promptly(self):
        with socket.socket() as reserve:
            reserve.bind(("127.0.0.1", 0))
            port = reserve.getsockname()[1]
        proc = subprocess.Popen(
            [str(EXE), "-d", "-d", "VCOM-USBIP:ForkCheck1",
             f"TCP4-LISTEN:{port},bind=127.0.0.1,fork"],
            stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
            stderr=subprocess.PIPE, env=ENV)
        lines, notices = [], queue.Queue()

        def read_log():
            for line in iter(proc.stderr.readline, b""):
                lines.append(line)
                notices.put(line)

        worker = threading.Thread(target=read_log, daemon=True)
        worker.start()
        peer = None
        try:
            for _ in range(20):
                if b"listening on" in notices.get(timeout=5):
                    break
            else:
                self.fail("listener did not start")
            peer = socket.create_connection(("127.0.0.1", port), timeout=3)
            try:
                status = proc.wait(timeout=3)
            except subprocess.TimeoutExpired:
                self.fail("fork while VCOM is active did not terminate promptly")
            self.assertNotEqual(status, 0)
            worker.join(1)
            self.assertIn(b"fork is unavailable while VCOM is active", b"".join(lines))
        finally:
            if peer:
                peer.close()
            if proc.poll() is None:
                # Kill only this test's known process tree, including a child
                # created by an unfixed version of the fork regression.
                subprocess.run(["taskkill.exe", "/PID", str(proc.pid), "/T", "/F"],
                               capture_output=True, timeout=5)
                proc.wait(timeout=5)
            worker.join(2)
            proc.stdout.close()
            proc.stderr.close()


if __name__ == "__main__":
    unittest.main()
