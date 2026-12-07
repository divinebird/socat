"""Executable smoke checks and VCOM address integration checks."""
import os
from pathlib import Path
import socket
import subprocess
import threading
import unittest

ROOT = Path(__file__).resolve().parents[1]
EXE = Path(os.environ.get("SOCAT_EXE", ROOT / "socat.exe"))
ENV = os.environ.copy()
ENV["PATH"] = os.environ.get("SOCAT_RUNTIME_DIR", str(ROOT / "work/toolchains/msys64/usr/bin")) + os.pathsep + ENV.get("PATH", "")


class SocatBaseline(unittest.TestCase):
    def run_socat(self, *args, data=b"", timeout=15):
        return subprocess.run([str(EXE), *args], input=data, capture_output=True,
                              env=ENV, timeout=timeout)

    def test_upstream_version(self):
        result = self.run_socat("-V")
        self.assertEqual(result.returncode, 0, result.stderr.decode(errors="replace"))
        self.assertIn(b"1.8.1.3", result.stdout)

    def test_standard_io_preserves_binary(self):
        data = bytes(range(256)) * 32
        result = self.run_socat("-u", "STDIN", "STDOUT", data=data)
        self.assertEqual(result.returncode, 0, result.stderr.decode(errors="replace"))
        self.assertEqual(result.stdout, data)

    def test_tcp_preserves_binary_both_directions(self):
        data = bytes(range(256)) * 257
        errors = []
        with socket.socket() as listener:
            listener.bind(("127.0.0.1", 0))
            listener.listen(1)
            listener.settimeout(12)

            def echo():
                try:
                    with listener.accept()[0] as peer:
                        peer.settimeout(10)
                        while block := peer.recv(8192):
                            peer.sendall(block)
                except Exception as exc:
                    errors.append(exc)

            worker = threading.Thread(target=echo, daemon=True)
            worker.start()
            result = self.run_socat("-t", "2", "STDIO",
                                    f"TCP4:127.0.0.1:{listener.getsockname()[1]}", data=data)
            worker.join(12)
        self.assertFalse(errors, errors)
        self.assertFalse(worker.is_alive(), "echo peer did not shut down")
        self.assertEqual(result.returncode, 0, result.stderr.decode(errors="replace"))
        self.assertEqual(result.stdout, data)


class VcomAddress(SocatBaseline):
    def test_vcom_is_registered(self):
        result = self.run_socat("-hh")
        self.assertEqual(result.returncode, 0)
        self.assertTrue(b"vcom:" in result.stdout.lower(), "VCOM address is not registered")
        self.assertTrue(b"vcom-usbip:" in result.stdout.lower(), "VCOM-USBIP address is not registered")

    def test_invalid_identity_is_rejected_before_driver_access(self):
        result = self.run_socat("VCOM:bad!identity", "STDIO")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn(b"ASCII alphanumeric", result.stderr)


if __name__ == "__main__":
    unittest.main()
