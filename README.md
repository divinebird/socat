# socat for Windows with an integrated virtual COM endpoint

**Source origins and attribution**

This is a modified fork of **socat 1.8.1.3**, originally developed by
**Gerhard Rieger and contributors**. Upstream copyright is retained by those
authors; see [CHANGES](CHANGES) and the original source-file notices.

- Original project: [dest-unreach.org/socat](http://www.dest-unreach.org/socat/).
- Original Git repository: [repo.or.cz/socat.git](https://repo.or.cz/socat.git).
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

Experimental socat **1.8.1.3**, built with the **MSYS POSIX compiler**. The `VCOM` address manages a software USB CDC-ACM device through an existing signed **usbip-win2 0.9.8.1** installation. Windows' inbox `usbser.sys` exposes the COM port. USB emulation and forwarding run inside `socat.exe`; no relay application, custom service, or second COM port is used.

## Source branch

This branch starts at [`tag-1.8.1.3`](https://github.com/divinebird/socat/tree/tag-1.8.1.3),
commit `12c08bf66d709fba17035ce95d85bd218428d9ba`. All 189 files shared with the
official 1.8.1.3 release archive are byte-for-byte identical at that tag. The Git
checkout omits generated `configure` and rendered manual pages; the build script
regenerates `configure` from `configure.ac`. Modified C sources stay at the
repository root, alongside the retained upstream files.

## Install

Run `artifacts/socat-1.8.1.3-vcom-win64-setup.exe`. It installs socat and all required
DLLs for the current user, with a **Socat Command Prompt** Start menu shortcut and
an uninstaller. The shortcut makes `socat.exe` available in that terminal session.

The installer includes the unchanged official **USBip 0.9.8.1 x64** setup. If its
controller driver is absent, setup requests administrator permission and installs
the USBip client components and Visual C++ runtime. A restart may be required.
An existing USBip controller driver is kept; only version 0.9.8.1 has been tested.
No download is needed at installation time. Uninstalling socat leaves USBip in
place, so other applications can continue using it.

The setup wrapper and socat executable are unsigned. The bundled upstream USBip
installer and signed driver packages are unchanged.

## Run from the project directory

Keep `socat.exe` and its bundled DLLs together in `dist/`. In PowerShell:

Run the examples below from the project root.

```powershell
.\dist\socat.exe -d -d VCOM:MyPort1 TCP4:192.168.1.50:5000
```

`MyPort1` is a stable USB **serial identity**, containing 1–15 ASCII letters/digits. It is not a requested COM number. Windows assigns the COM number, which socat prints to stderr as `COM_PORT=COM7`, for example. Open that COM port from the Windows serial application. Reusing an identity normally preserves its Windows COM assignment. An identity already present or claimed by another socat in the same Windows session is rejected.

For a single incoming TCP connection:

```powershell
.\dist\socat.exe -d -d VCOM:MyPort1 TCP4-LISTEN:5000,bind=127.0.0.1,reuseaddr
```

Normal endpoint close detaches its virtual device. Existing signed drivers and Windows boot/security settings are not changed. Administrative access may be required by controller permissions on another installation.

## Build

The scripts use an isolated MSYS2 toolchain under `work/toolchains/msys64` by default, leaving a system installation such as `C:\msys64` unchanged. The Git checkout needs Autoconf, which the bootstrap script installs.

```powershell
# Needed only to create a fresh local toolchain:
.\scripts\bootstrap-msys2.ps1

.\scripts\build.ps1
python -m unittest discover -s tests -p 'test_*.py' -v
.\scripts\package.ps1

# Build the installer using Inno Setup 6 and the official USBip setup in Downloads:
.\scripts\build-installer.ps1
```

Pass `-MsysRoot C:\path\to\msys64` to build/package to use another compatible MSYS root. MinGW GCC does not provide the POSIX environment needed for this socat build.

`build-installer.ps1` also accepts `-UsbipInstaller` and `-Iscc`. It checks the
USBip setup against the official release SHA-256
`38cad6d4432b52d5bb9409d9ad03b72fdffc4ada4cd3a48fbeca1a2752a8518a`
before embedding it. The installer performs the same check before running it.

The source archive's SHA-256 is `25bc6476292b2e614220989c77b0b6fca87bb2525d9747b31a6639b1fb602418`. The MSYS2 OpenSSL 4 compatibility patch is already applied in the checked-in source. Build logs and the locally downloaded source/toolchain archives are under `work/`.

## First-build limits

- Tested controller ABI: usbip-win2 **0.9.8.1**; other driver versions have not been verified.
- Automatic COM allocation; specifying a COM number and releasing old Windows USB device-history entries are not implemented.
- CDC line coding is stored, but byte transmission is not baud-paced. DTR/RTS/BREAK are acknowledged; UART input signaling and hardware flow control are not emulated.
- Forking after VCOM starts, or replacing that process with `EXEC:...,nofork`, is rejected because the USB worker belongs to the current process. Avoid fork-based configurations in this initial build; opening VCOM in an already-created child is a separate lifecycle.
- Normal shutdown was tested. Forced process termination, driver IOCTL timeout with late completion, and concurrent manipulation by another USBip manager remain development limitations. The driver's public unplug API is port-only; the code checks the current import before using it, but that check and unplug are not atomic against another controller client.
- VID/PID `1209:0001` is a development identity. A dedicated product ID and production hardening are needed before public distribution.

See `THIRD_PARTY_NOTICES.md` and the retained upstream source/license files.
