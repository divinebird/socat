"""Run the actual socat address against a USB/IP client and a TCP peer."""
import queue
import re
import socket
import struct
import subprocess
import threading
import unittest

from test_socat import EXE, ENV
from test_usbip import exact, submit


class IntegratedVcom(unittest.TestCase):
    def test_virtual_usb_stream_crosses_socat_tcp_in_both_directions(self):
        log_lines = []
        notices = queue.Queue()
        with socket.socket() as listener:
            listener.bind(("127.0.0.1", 0))
            listener.listen(1)
            listener.settimeout(8)
            proc = subprocess.Popen(
                [str(EXE), "-d", "-d", "-t", "2", "VCOM-USBIP:SocatInteg1",
                 f"TCP4:127.0.0.1:{listener.getsockname()[1]}"],
                stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                stderr=subprocess.PIPE, env=ENV)

            def read_notices():
                for line in iter(proc.stderr.readline, b""):
                    log_lines.append(line)
                    notices.put(line)

            reader = threading.Thread(target=read_notices, daemon=True)
            reader.start()
            peer = None
            usb = None
            try:
                usb_port = None
                for _ in range(20):
                    line = notices.get(timeout=5)
                    match = re.search(rb"USB/IP_PORT=(\d+)", line)
                    if match:
                        usb_port = int(match[1])
                        break
                self.assertIsNotNone(usb_port, b"".join(log_lines))
                peer = listener.accept()[0]
                peer.settimeout(5)
                usb = socket.create_connection(("127.0.0.1", usb_port), timeout=5)
                usb.sendall(struct.pack("!HHI32s", 0x111, 0x8003, 0, b"1-1"))
                self.assertEqual(exact(usb, 8), struct.pack("!HHI", 0x111, 3, 0))
                exact(usb, 312)

                outgoing = bytes(range(256)) * 129 + b"\x00COM to TCP\x00"
                usb.sendall(submit(1, 0, 2, len(outgoing)) + outgoing)
                header = struct.unpack_from("!5IiI", exact(usb, 48))
                self.assertEqual((header[0], header[1], header[5], header[6]),
                                 (3, 1, 0, len(outgoing)))
                self.assertEqual(exact(peer, len(outgoing)), outgoing)

                incoming = bytes(reversed(range(256))) * 137 + b"\x00TCP to COM\x00"
                peer.sendall(incoming)
                received = bytearray()
                seq = 2
                while len(received) < len(incoming):
                    usb.sendall(submit(seq, 1, 2, min(8192, len(incoming) - len(received))))
                    header = struct.unpack_from("!5IiI", exact(usb, 48))
                    self.assertEqual((header[0], header[1], header[5]), (3, seq, 0))
                    self.assertIn(header[6], range(1, 8193))
                    received.extend(exact(usb, header[6]))
                    seq += 1
                self.assertEqual(received, incoming)
                # TCP FIN ends only TCP->COM. Keep the USB/IP session alive and
                # prove COM->TCP still transfers with a USB IN request pending.
                usb.sendall(submit(1000, 1, 2, 64))
                peer.shutdown(socket.SHUT_WR)
                for _ in range(30):
                    line = notices.get(timeout=5)
                    if b"socket 2" in line and b"is at EOF" in line:
                        break
                else:
                    self.fail("socat did not observe the TCP half-close")
                setup = struct.pack("<BBHHH", 0x80, 0, 0, 0, 2)
                usb.sendall(submit(1001, 1, 0, 2, setup))
                header = struct.unpack_from("!5IiI", exact(usb, 48))
                self.assertEqual((header[0], header[1], header[5:]), (3, 1001, (0, 2)))
                self.assertEqual(exact(usb, 2), bytes(2))
                after_fin = b"still writable from COM\0"
                usb.sendall(submit(1002, 0, 2, len(after_fin)) + after_fin)
                header = struct.unpack_from("!5IiI", exact(usb, 48))
                self.assertEqual((header[1], header[5], header[6]),
                                 (1002, 0, len(after_fin)))
                self.assertEqual(exact(peer, len(after_fin)), after_fin)
                usb.sendall(struct.pack("!6I24x", 2, 1003, 0x10001, 0, 0, 1000))
                header = struct.unpack_from("!5IiI", exact(usb, 48))
                self.assertEqual((header[0], header[1], header[5]), (4, 1003, -104))
                peer.shutdown(socket.SHUT_RDWR)
                peer.close()
                peer = None
                self.assertEqual(proc.wait(timeout=6), 0, b"".join(log_lines))
            finally:
                if peer:
                    peer.close()
                if usb:
                    usb.close()
                if proc.poll() is None:
                    try:
                        proc.wait(timeout=3)
                    except subprocess.TimeoutExpired:
                        proc.kill()
                        proc.wait()
                reader.join(2)
                proc.stdout.close()
                proc.stderr.close()


if __name__ == "__main__":
    unittest.main()
