# socat for Windows with integrated virtual COM ports

This Windows virtual COM implementation uses
**[usbip-win2](https://github.com/vadimgrn/usbip-win2)** by **Vadym Hrynchyshyn**
as its driver backend. The `VCOM` endpoint depends on that project's signed
virtual USB controller; socat supplies the in-process USB serial emulation and
byte forwarding.

**Source origins and attribution**

This is a modified fork of **socat 1.8.1.3**, originally developed by
**Gerhard Rieger and contributors**. Upstream copyright is retained by those
authors; see [CHANGES](CHANGES) and the original source-file notices.

- Original project: [dest-unreach.org/socat](http://www.dest-unreach.org/socat/).
- Original Git repository: [repo.or.cz/socat.git](https://repo.or.cz/socat.git).
- Required virtual USB driver project: [vadimgrn/usbip-win2](https://github.com/vadimgrn/usbip-win2).
- This fork: [divinebird/socat](https://github.com/divinebird/socat), based on
  [`tag-1.8.1.3`](https://github.com/divinebird/socat/tree/tag-1.8.1.3).

Upstream socat is distributed under **GNU GPLv2**, with its documented OpenSSL
linking exception. The original copyright and license notices are preserved in
[README](README), [COPYING](COPYING), and [COPYING.OpenSSL](COPYING.OpenSSL).
The upstream `install-sh` retains its separate MIT license.

The USBip controller ABI definitions and bundled prerequisite come from
[usbip-win2](https://github.com/vadimgrn/usbip-win2) by **Vadym Hrynchyshyn**,
copyright 2021-2026, under the **BSD 2-Clause License**. Its attribution is retained
in the adapted controller definitions and [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

This fork adds a **`VCOM:<identity>` endpoint to socat 1.8.1.3**. It lets a Windows
application open a virtual COM port while socat bridges its bytes to another
endpoint, such as a TCP connection to another machine.

**Socat creates and manages the virtual device itself.** USB device emulation and
byte forwarding run inside `socat.exe`. The implementation reuses the signed
[usbip-win2](https://github.com/vadimgrn/usbip-win2) controller driver and Windows'
inbox `usbser.sys` driver. There is no separate relay application or paired COM
port to configure.

This is an experimental **x64 Windows / MSYS POSIX** branch. The current build
links Windows system libraries. The original socat documentation is retained in
[README](README); this file describes the changes and usage of this fork.

## How it works

```mermaid
flowchart LR
    App["Windows serial application"] <--> COM["COMn / usbser.sys"]
    COM <--> Driver["Signed usbip-win2 controller"]
    subgraph Socat["socat.exe"]
        Emulator["USB CDC-ACM emulator"] <--> Endpoint["Normal socat endpoint"]
    end
    Driver <-->|"USB/IP over loopback"| Emulator
    Endpoint <-->|"For example: raw TCP bytes"| Peer["Other machine"]
```

When socat opens `VCOM:MyPort1`:

1. It starts an in-process USB/IP server on an automatically selected loopback
   port, emulating a USB CDC-ACM serial device.
2. It calls the installed usbip-win2 controller directly to attach that device
   from `127.0.0.1`. Neither `usbip.exe` nor `libusbip.dll` is needed at runtime.
3. Windows loads its standard serial driver and assigns a COM number. Socat logs
   that number as `COM_PORT=COMn`, which the Windows serial application opens.
4. Socat forwards bytes between that virtual device and its other endpoint.
   During normal shutdown it requests device detachment before stopping the
   emulator.

**USB/IP is used locally between the driver and socat.** In a `VCOM` to `TCP4`
bridge, the other machine exchanges ordinary serial bytes over TCP; it does not
need a USB/IP server or driver.

## What this branch adds

- [`xio-vcom.c`](xio-vcom.c): the `VCOM` address and endpoint lifecycle inside socat.
- [`vcom-usbip.c`](vcom-usbip.c): the USB/IP server, CDC-ACM descriptors and controls,
  and binary data queues inside the socat process.
- [`vcom-win32.c`](vcom-win32.c): controller calls, duplicate-identity checks and
  Windows COM-port discovery.
- [`tests/`](tests/): protocol, binary transfer, lifecycle and live-driver checks.
- [`scripts/`](scripts/): MSYS2 bootstrap, compilation and runtime packaging.
- [`installer/`](installer/): a Windows setup that includes the official USBip
  prerequisite and installs it when the controller driver is absent.

The MSYS2 OpenSSL 4 compatibility patch is also applied. This repository does
not build a new kernel driver; the USBip driver packages retain their upstream
signatures.

## Install

Use `socat-1.8.1.3-vcom-win64-setup.exe` if you have the built installer. Installer
binaries are build artifacts and are not committed to this source branch; the
build instructions below produce one in `artifacts/`.

Setup installs socat and its five runtime DLLs for the current user, with a
**Socat Command Prompt** Start menu shortcut, a quick-start guide and an
uninstaller. Setup adds the installation directory to the current user's **PATH**,
so `socat.exe` is available from any directory in newly opened PowerShell or
Command Prompt windows. Reopen existing terminals after installation. Uninstall
removes only the PATH entry setup added and preserves pre-existing entries.
No separate MSYS2 installation is needed to run the installed application.

The installer includes the unchanged official **USBip 0.9.8.1 x64** setup. If its
controller driver is absent, setup requests administrator permission and installs
the USBip client components and Visual C++ runtime. A restart may be required.
An existing USBip controller driver is kept; only version 0.9.8.1 has been tested.
No download is needed at installation time. Uninstalling socat leaves USBip in
place so other applications can continue using it.

The target is **x64 Windows 10 version 1903 or later**. ARM64 is excluded because
the bundled driver is x64. The setup wrapper and socat executable are unsigned;
the bundled upstream USBip installer and driver signatures are unchanged.

## Use

After installation, open a new terminal and run `socat.exe` directly. The
**Socat Command Prompt** Start menu shortcut also remains available. The examples
below use the packaged build from a source checkout, so run them in PowerShell
from the repository root with `socat.exe` and its bundled DLLs together in `dist/`.

Listen for one incoming TCP connection from another machine:

```powershell
.\dist\socat.exe -d -d VCOM:MyPort1 TCP4-LISTEN:5000,bind=0.0.0.0,reuseaddr
```

The other machine connects to this Windows PC's IP address on TCP port 5000.
Windows Firewall must permit that incoming connection. Use `bind=127.0.0.1` for
a listener that accepts connections only from this PC.

Or connect to a TCP listener on another machine:

```powershell
.\dist\socat.exe -d -d VCOM:MyPort1 TCP4:192.168.1.50:5000
```

`MyPort1` is a stable USB **serial identity**, containing 1-15 ASCII letters or
digits. It is not a requested COM number. Windows assigns the COM number, which
socat reports, for example:

```text
VCOM serial=MyPort1 COM_PORT=COM7 USB/IP_PORT=51436
```

Open `COM7` in the Windows serial application; the TCP connection carries its
bytes in both directions. Reusing an identity normally preserves its Windows
COM assignment. A competing instance with the same case-insensitive identity is
rejected. Normal close was verified to remove the active COM mapping; Windows
may retain the device's history for future enumeration.

Controller permissions may require administrative access on another machine.
The application uses the existing signed drivers without changing Windows boot
or security settings.

## Build from source

The scripts use an isolated MSYS2 toolchain under `work/toolchains/msys64` by
default, leaving a system installation such as `C:\msys64` unchanged. The Git
checkout needs Autoconf, which the bootstrap script installs.

Run from the repository root:

```powershell
# Create a local toolchain if needed:
.\scripts\bootstrap-msys2.ps1

.\scripts\build.ps1
python -m unittest discover -s tests -p 'test_*.py' -v
.\scripts\package.ps1

# Requires Inno Setup 6 and the official USBip setup in Downloads:
.\scripts\build-installer.ps1

# Optional installer PATH checks using an isolated registry key:
.\tests\installer-path-smoke.ps1
```

The outputs are the compiled `socat.exe` at the repository root, an application
bundle with runtime DLLs in `dist/`, and the setup executable in `artifacts/`.
Python and Inno Setup are development tools; they are not needed to run socat.

Pass `-MsysRoot C:\path\to\msys64` to build/package/installer scripts to use
another compatible MSYS root. MinGW GCC does not provide the POSIX environment
needed for this build. When running tests with an external toolchain, set
`SOCAT_RUNTIME_DIR` to its `usr\bin` directory.

`build-installer.ps1` also accepts `-UsbipInstaller` and `-Iscc`. It checks the
USBip setup against the official release SHA-256
`38cad6d4432b52d5bb9409d9ad03b72fdffc4ada4cd3a48fbeca1a2752a8518a`
before embedding it. The installer performs the same check before running it.

## Source base

This branch starts at [`tag-1.8.1.3`](https://github.com/divinebird/socat/tree/tag-1.8.1.3),
commit `12c08bf66d709fba17035ce95d85bd218428d9ba`, retaining the fork's upstream
history. All 189 files shared with the official 1.8.1.3 release archive match that
tag byte for byte. The Git checkout omits generated `configure` and rendered
manual pages; the build script regenerates `configure` from `configure.ac`.
Modified C sources stay at the repository root.

The original source archive's SHA-256 is
`25bc6476292b2e614220989c77b0b6fca87bb2525d9747b31a6639b1fb602418`.
Build logs and local toolchain files are under the ignored `work/` directory.

## Current limitations

- Tested controller ABI: usbip-win2 **0.9.8.1**; other versions are unverified.
- Automatic COM allocation. Choosing a COM number and removing old Windows USB
  device-history entries are not implemented.
- CDC line coding is stored, but bytes are not baud-paced. DTR/RTS/BREAK are
  acknowledged; UART input signaling and hardware flow control are not emulated.
- Forking after VCOM starts, or replacing that process with `EXEC:...,nofork`, is
  rejected because the USB worker belongs to the current process. Avoid
  fork-based configurations in this initial build.
- Normal shutdown was tested. Forced termination, driver IOCTL timeout with late
  completion, and concurrent manipulation by another USBip manager need further
  hardening. Driver errors can prevent successful detachment.
- VID/PID `1209:0001` is a development identity. A dedicated product ID and
  production hardening are needed before public distribution.

Socat's GPL text and OpenSSL notice are retained. See
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md), [COPYING](COPYING),
[COPYING.OpenSSL](COPYING.OpenSSL), and the installed `licenses/` directory.
