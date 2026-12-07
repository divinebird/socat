"""Exercise the actual VCOM backend through USB/IP and a raw-stream echo peer."""
import os
from pathlib import Path
import socket
import struct
import subprocess
import unittest


ROOT = Path(__file__).resolve().parents[1]
HARNESS = Path(os.environ.get("VCOM_TEST_SERVER", ROOT / "work" / "vcom-protocol-server"))
if os.name == "nt" and not HARNESS.suffix:
    HARNESS = HARNESS.with_suffix(".exe")
ENV = os.environ.copy()
if os.name == "nt":
    ENV["PATH"] = os.environ.get("SOCAT_RUNTIME_DIR", str(ROOT / "work/toolchains/msys64/usr/bin")) + os.pathsep + ENV["PATH"]


def exact(sock, count):
    parts = bytearray()
    while len(parts) < count:
        part = sock.recv(count - len(parts))
        if not part:
            raise EOFError("unexpected USB/IP disconnect")
        parts.extend(part)
    return bytes(parts)


def submit(seq, direction, ep, length, setup=bytes(8)):
    return struct.pack("!10I8s", 1, seq, 0x10001, direction, ep, 0, length,
                       0, 0xffffffff, 0, setup)


class UsbipClient(unittest.TestCase):
    harness_args = ()

    def setUp(self):
        self.assertTrue(HARNESS.is_file(), f"USB/IP echo harness missing: {HARNESS}")
        self.server = subprocess.Popen([str(HARNESS), "VcomTest42", *self.harness_args],
                                       stdin=subprocess.PIPE, stdout=subprocess.PIPE, env=ENV)
        self.addCleanup(self.stop)
        self.port = int(self.server.stdout.readline())
        self.sock = socket.create_connection(("127.0.0.1", self.port), timeout=5)
        self.addCleanup(self.sock.close)

    def stop(self):
        self.server.stdin.close()
        try:
            self.assertEqual(self.server.wait(timeout=5), 0)
        finally:
            if self.server.poll() is None:
                self.server.kill()
                self.server.wait()
            self.server.stdout.close()

    def attach(self):
        request = struct.pack("!HHI32s", 0x111, 0x8003, 0, b"1-1")
        for offset in range(0, len(request), 3):
            self.sock.sendall(request[offset:offset + 3])
        self.assertEqual(exact(self.sock, 8), struct.pack("!HHI", 0x111, 3, 0))
        device = exact(self.sock, 312)
        self.assertEqual(device[256:288].rstrip(b"\0"), b"1-1")
        self.assertEqual(struct.unpack_from("!IIIHH", device, 288),
                         (1, 1, 2, 0x1209, 1))

    def reply(self):
        cmd, seq, dev, direction, ep, status, count = struct.unpack_from(
            "!5IiI", exact(self.sock, 48))
        self.assertEqual((dev, direction, ep), (0, 0, 0))
        return cmd, seq, status, count

    def control(self, seq, kind, request, value, index, length, data=b""):
        setup = struct.pack("<BBHHH", kind, request, value, index, length)
        incoming = kind >> 7
        self.sock.sendall(submit(seq, incoming, 0, length, setup) + data)
        cmd, result_seq, status, count = self.reply()
        self.assertEqual((cmd, result_seq, status), (3, seq, 0))
        if incoming:
            return exact(self.sock, count)
        self.assertEqual(count, len(data))


class HalfClose(UsbipClient):
    harness_args = ("--half-close",)

    def test_raw_write_eof_preserves_reverse_data_and_pending_in(self):
        self.attach()
        self.sock.sendall(submit(1, 1, 2, 64))
        self.assertEqual(self.control(2, 0x80, 0, 0, 0, 2), bytes(2))
        self.server.stdin.write(b"H")
        self.server.stdin.flush()
        self.assertEqual(self.server.stdout.read(1), b"H")
        try:
            self.assertEqual(self.control(3, 0x80, 0, 0, 0, 2), bytes(2))
            self.sock.sendall(submit(4, 0, 2, 2) + b"\0Z")
            self.assertEqual(self.reply(), (3, 4, 0, 2))
        except (EOFError, ConnectionError) as exc:
            self.fail(f"raw-stream write EOF disconnected the USB/IP client: {exc}")
        self.sock.sendall(struct.pack("!6I24x", 2, 5, 0x10001, 0, 0, 1))
        self.assertEqual(self.reply()[:3], (4, 5, -104))
        # A fresh IN stays pending while the explicit stop completes.
        self.sock.sendall(submit(6, 1, 2, 64))
        self.assertEqual(self.control(7, 0x80, 0, 0, 0, 2), bytes(2))
        stdout, _ = self.server.communicate(b"RR", timeout=5)
        self.assertEqual(stdout, b"\0Z")
        self.assertEqual(self.server.returncode, 0)


class Usbip(UsbipClient):
    def test_import_and_enumeration(self):
        self.attach()
        dev = self.control(1, 0x80, 6, 0x100, 0, 18)
        self.assertEqual(dev[:2], b"\x12\x01")
        self.assertEqual(dev[4:8], bytes([0xef, 2, 1, 64]))
        self.assertEqual(dev[8:12], bytes.fromhex("09 12 01 00"))
        cfg = self.control(2, 0x80, 6, 0x200, 0, 255)
        self.assertEqual(len(cfg), int.from_bytes(cfg[2:4], "little"))
        self.assertEqual(cfg[4], 2)
        self.assertIn(bytes([8, 11, 0, 2, 2, 2, 1, 0]), cfg)
        self.assertIn(bytes([7, 5, 0x82, 2, 64, 0, 0]), cfg)
        self.assertIn(bytes([7, 5, 2, 2, 64, 0, 0]), cfg)
        serial = self.control(3, 0x80, 6, 0x300 | dev[16], 0x409, 255)
        self.assertEqual(serial[2:].decode("utf-16le"), "VcomTest42")
        self.assertEqual(self.control(4, 0x80, 6, 0x200, 0, 9), cfg[:9])
        self.control(5, 0, 9, 1, 0, 0)
        self.assertEqual(self.control(6, 0x80, 8, 0, 0, 1), b"\1")
        self.assertEqual(self.control(7, 0x81, 10, 0, 1, 1), b"\0")

    def test_cdc_controls(self):
        self.attach()
        line = bytes.fromhex("00 84 03 00 00 02 07")
        self.control(1, 0x21, 0x20, 0, 0, 7, line)
        self.assertEqual(self.control(2, 0xa1, 0x21, 0, 0, 7), line)
        self.control(3, 0x21, 0x22, 3, 0, 0)
        self.control(4, 0x21, 0x23, 100, 0, 0)

    def test_device_list_and_unsuccessful_import_allow_later_attach(self):
        self.sock.sendall(struct.pack("!HHI", 0x111, 0x8005, 0))
        self.assertEqual(exact(self.sock, 12), struct.pack("!HHII", 0x111, 5, 0, 1))
        record = exact(self.sock, 312)
        self.assertEqual(record[256:288].rstrip(b"\0"), b"1-1")
        self.assertEqual(exact(self.sock, 8), bytes([2, 2, 1, 0, 10, 0, 0, 0]))
        self.assertEqual(self.sock.recv(1), b"")
        self.sock.close()
        with socket.create_connection(("127.0.0.1", self.port), timeout=5) as wrong:
            wrong.sendall(struct.pack("!HHI32s", 0x111, 0x8003, 0, b"wrong"))
            version, code, status = struct.unpack("!HHI", exact(wrong, 8))
            self.assertEqual((version, code), (0x111, 3))
            self.assertNotEqual(status, 0)
        self.sock = socket.create_connection(("127.0.0.1", self.port), timeout=5)
        self.addCleanup(self.sock.close)
        self.attach()

    def test_invalid_serial_rejected(self):
        for serial in ("", "A" * 16, "Port-1", "Por\u00e9"):
            with self.subTest(serial=serial):
                result = subprocess.run([str(HARNESS), serial], input=b"", env=ENV,
                                        capture_output=True, timeout=5)
                self.assertNotEqual(result.returncode, 0)
                self.assertFalse(result.stdout)

    def test_fragmented_bulk_with_pending_read(self):
        self.attach()
        payload = bytes(range(256)) + b"\0after\0"
        self.sock.sendall(submit(1, 1, 2, 1024))
        msg = submit(2, 0, 2, len(payload)) + payload
        for i in range(0, len(msg), 17):
            self.sock.sendall(msg[i:i + 17])
        self.assertEqual(self.reply(), (3, 2, 0, len(payload)))
        cmd, seq, status, size = self.reply()
        self.assertEqual((cmd, seq, status), (3, 1, 0))
        self.assertEqual(exact(self.sock, size), payload)

    def test_unlink_pending_and_completed(self):
        self.attach()
        for seq, ep in [(1, 2), (4, 1)]:
            self.sock.sendall(submit(seq, 1, ep, 64))
            for step, expected in [(1, -104), (2, 0)]:
                self.sock.sendall(struct.pack("!6I24x", 2, seq + step,
                                              0x10001, 0, 0, seq))
                self.assertEqual(self.reply()[:3], (4, seq + step, expected))
        self.control(7, 0x21, 0x22, 0, 0, 0)

    def test_excessive_transfer_length_disconnects(self):
        self.attach()
        self.sock.sendall(submit(1, 0, 2, 65537))
        self.assertEqual(self.sock.recv(1), b"")

    def test_maximum_out_transfer_survives_short_in_reads(self):
        self.attach()
        payload = bytes(range(256)) * 256
        self.sock.sendall(submit(1, 0, 2, 65536) + payload)
        self.assertEqual(self.reply(), (3, 1, 0, 65536))
        received = bytearray()
        seq = 2
        while len(received) < len(payload):
            self.sock.sendall(submit(seq, 1, 2, 10001))
            command, reply_seq, status, count = self.reply()
            self.assertEqual((command, reply_seq, status), (3, seq, 0))
            self.assertIn(count, range(1, 10002))
            received.extend(exact(self.sock, count))
            seq += 1
        self.assertEqual(received, payload)

    def test_descriptor_stall_preserves_connection(self):
        self.attach()
        self.sock.sendall(submit(1, 1, 0, 10, bytes.fromhex("80 06 00 06 00 00 0a 00")))
        self.assertEqual(self.reply(), (3, 1, -32, 0))
        self.assertEqual(self.control(2, 0x80, 0, 0, 0, 2), bytes(2))

    def test_stop_with_incomplete_request(self):
        self.attach()
        self.sock.sendall(submit(1, 0, 2, 65536) + b"x")
        self.server.stdin.close()
        self.assertEqual(self.server.wait(timeout=5), 0)

    def test_pending_limit_keeps_control_responsive(self):
        self.attach()
        for seq in range(1, 130):
            self.sock.sendall(submit(seq, 1, 2, 64))
        cmd, seq, status, count = self.reply()
        self.assertEqual((cmd, seq, count), (3, 129, 0))
        self.assertLess(status, 0)
        self.control(130, 0x21, 0x22, 0, 0, 0)


if __name__ == "__main__":
    unittest.main()
