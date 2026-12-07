"""Opt-in real-driver COM<->TCP test; creates only its unique test identity."""
import argparse
import ctypes
from ctypes import wintypes as w
import json
from pathlib import Path
import queue
import re
import socket
import subprocess
import threading
import time
import uuid

from test_socat import EXE, ENV, ROOT


class DCB(ctypes.Structure):
    _fields_ = [("DCBlength", w.DWORD), ("BaudRate", w.DWORD), ("flags", w.DWORD),
                ("wReserved", w.WORD), ("XonLim", w.WORD), ("XoffLim", w.WORD),
                ("ByteSize", w.BYTE), ("Parity", w.BYTE), ("StopBits", w.BYTE),
                ("XonChar", ctypes.c_char), ("XoffChar", ctypes.c_char),
                ("ErrorChar", ctypes.c_char), ("EofChar", ctypes.c_char),
                ("EvtChar", ctypes.c_char), ("wReserved1", w.WORD)]


class Timeouts(ctypes.Structure):
    _fields_ = [(name, w.DWORD) for name in (
        "ReadIntervalTimeout", "ReadTotalTimeoutMultiplier", "ReadTotalTimeoutConstant",
        "WriteTotalTimeoutMultiplier", "WriteTotalTimeoutConstant")]


kernel = ctypes.WinDLL("kernel32", use_last_error=True)
kernel.CreateFileW.argtypes = [w.LPCWSTR, w.DWORD, w.DWORD, ctypes.c_void_p,
                              w.DWORD, w.DWORD, w.HANDLE]
kernel.CreateFileW.restype = w.HANDLE
kernel.CloseHandle.argtypes = [w.HANDLE]
kernel.GetCommState.argtypes = [w.HANDLE, ctypes.POINTER(DCB)]
kernel.SetCommState.argtypes = [w.HANDLE, ctypes.POINTER(DCB)]
kernel.SetCommTimeouts.argtypes = [w.HANDLE, ctypes.POINTER(Timeouts)]
kernel.ReadFile.argtypes = [w.HANDLE, ctypes.c_void_p, w.DWORD,
                           ctypes.POINTER(w.DWORD), ctypes.c_void_p]
kernel.WriteFile.argtypes = kernel.ReadFile.argtypes
kernel.QueryDosDeviceW.argtypes = [w.LPCWSTR, w.LPWSTR, w.DWORD]


def checked(ok, action):
    if not ok:
        raise ctypes.WinError(ctypes.get_last_error(), action)


def socket_exact(peer, count):
    result = bytearray()
    while len(result) < count:
        chunk = peer.recv(count - len(result))
        if not chunk:
            raise RuntimeError("TCP peer closed before all COM bytes arrived")
        result.extend(chunk)
    return bytes(result)


def com_read(handle, count):
    result = bytearray()
    deadline = time.monotonic() + 10
    while len(result) < count and time.monotonic() < deadline:
        buffer = ctypes.create_string_buffer(min(4096, count - len(result)))
        done = w.DWORD()
        checked(kernel.ReadFile(handle, buffer, len(buffer), ctypes.byref(done), None), "ReadFile COM")
        result.extend(buffer.raw[:done.value])
    if len(result) != count:
        raise RuntimeError(f"COM read timed out after {len(result)}/{count} bytes")
    return bytes(result)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--serial", default="SC" + uuid.uuid4().hex[:10])
    parser.add_argument("--log", default=str(ROOT / "work/logs/live-vcom.json"))
    args = parser.parse_args()
    records, notices = [], queue.Queue()
    result = {"serial": args.serial, "executable": str(EXE), "passed": False}
    proc = peer = handle = None
    reader = None
    with socket.socket() as listener:
        listener.bind(("127.0.0.1", 0))
        listener.listen(1)
        listener.settimeout(8)
        try:
            proc = subprocess.Popen(
                [str(EXE), "-d", "-d", "-t", "1", f"VCOM:{args.serial}",
                 f"TCP4:127.0.0.1:{listener.getsockname()[1]}"],
                stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                stderr=subprocess.PIPE, env=ENV)

            def read_notices():
                for data in iter(proc.stderr.readline, b""):
                    line = data.decode(errors="replace").rstrip()
                    records.append(line)
                    print(line, flush=True)
                    notices.put(line)
                notices.put(None)

            reader = threading.Thread(target=read_notices, daemon=True)
            reader.start()
            port = None
            deadline = time.monotonic() + 25
            while time.monotonic() < deadline:
                line = notices.get(timeout=max(0.1, deadline - time.monotonic()))
                if line is None:
                    raise RuntimeError("socat exited before a COM port became ready")
                match = re.search(r"COM_PORT=(COM\d+)", line)
                if match:
                    port = match[1]
                    break
            if not port:
                raise RuntimeError("VCOM readiness timed out")
            result["com_port"] = port
            peer = listener.accept()[0]
            peer.settimeout(10)
            duplicate = subprocess.run(
                [str(EXE), f"VCOM:{args.serial.lower()}", "STDIO"],
                input=b"", capture_output=True, env=ENV, timeout=5)
            result["duplicate_identity_rejected"] = (
                duplicate.returncode != 0 and b"already" in duplicate.stderr.lower())
            if not result["duplicate_identity_rejected"]:
                raise RuntimeError("competing socat did not reject the case-insensitive serial identity")
            target = ctypes.create_unicode_buffer(1024)
            mapped = kernel.QueryDosDeviceW(port, target, len(target))
            result["dos_target_before_open"] = target.value if mapped else None
            if not mapped:
                result["dos_lookup_error"] = ctypes.get_last_error()
            handle = kernel.CreateFileW("\\\\.\\" + port, 0xC0000000, 0, None, 3, 0, None)
            if handle == ctypes.c_void_p(-1).value:
                handle = None
                raise ctypes.WinError(ctypes.get_last_error(), "CreateFile COM")
            dcb = DCB()
            dcb.DCBlength = ctypes.sizeof(DCB)
            checked(kernel.GetCommState(handle, ctypes.byref(dcb)), "GetCommState")
            dcb.BaudRate, dcb.ByteSize, dcb.Parity, dcb.StopBits = 115200, 8, 0, 0
            dcb.flags = 0x1011  # binary; DTR/RTS enabled; no hardware/software flow control
            checked(kernel.SetCommState(handle, ctypes.byref(dcb)), "SetCommState")
            timeouts = Timeouts(0xFFFFFFFF, 0, 500, 0, 2000)
            checked(kernel.SetCommTimeouts(handle, ctypes.byref(timeouts)), "SetCommTimeouts")
            outgoing = bytes(range(256)) * 17 + b"\x00COM to TCP\x00"
            done = w.DWORD()
            data = ctypes.create_string_buffer(outgoing)
            checked(kernel.WriteFile(handle, data, len(outgoing), ctypes.byref(done), None), "WriteFile COM")
            if done.value != len(outgoing) or socket_exact(peer, len(outgoing)) != outgoing:
                raise RuntimeError("COM->TCP binary mismatch")
            incoming = bytes(reversed(range(256))) * 19 + b"\x00TCP to COM\x00"
            peer.sendall(incoming)
            if com_read(handle, len(incoming)) != incoming:
                raise RuntimeError("TCP->COM binary mismatch")
            result["com_to_tcp_bytes"] = len(outgoing)
            result["tcp_to_com_bytes"] = len(incoming)
            kernel.CloseHandle(handle)
            handle = None
            peer.shutdown(socket.SHUT_RDWR)
            peer.close()
            peer = None
            result["exit_code"] = proc.wait(timeout=10)
            if result["exit_code"] != 0:
                raise RuntimeError("socat did not shut down cleanly")
            buffer = ctypes.create_unicode_buffer(1024)
            deadline = time.monotonic() + 10
            while kernel.QueryDosDeviceW(port, buffer, len(buffer)) and time.monotonic() < deadline:
                time.sleep(0.1)
            result["com_removed"] = not bool(kernel.QueryDosDeviceW(port, buffer, len(buffer)))
            if not result["com_removed"]:
                raise RuntimeError("test COM port still exists after socat exit")
            result["passed"] = True
        except Exception as exc:
            result["error"] = str(exc)
        finally:
            if handle:
                kernel.CloseHandle(handle)
            if peer:
                peer.close()
            if proc and proc.poll() is None:
                try:
                    proc.wait(timeout=12)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait()
                    result["forced_process_termination"] = True
            if reader:
                reader.join(2)
            if proc:
                proc.stderr.close()
            result["socat_log"] = records
            Path(args.log).parent.mkdir(parents=True, exist_ok=True)
            Path(args.log).write_text(json.dumps(result, indent=2), encoding="utf-8")
    print(json.dumps(result, indent=2))
    return 0 if result["passed"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
