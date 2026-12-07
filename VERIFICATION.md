# Verification — 7 December 2026

## Build

- Upstream: socat 1.8.1.3, source archive SHA-256 `25bc6476292b2e614220989c77b0b6fca87bb2525d9747b31a6639b1fb602418`.
- Compiler/runtime: MSYS GCC 16.2.0-1, MSYS runtime 3.6.12-1, OpenSSL 4.1.1-2, readline 8.3.006-2. The official MSYS2 OpenSSL compatibility patch is applied.
- `scripts/build.ps1` completed. New backend code also compiled with `-Wall -Wextra -Werror`; the Windows module's non-mutating probe additionally passed MSVC x64 `/W4 /WX`.
- Isolated toolchain under `work/toolchains/msys64`; system `C:\msys64` was not upgraded.

## Automated and integrated checks

- `python -m unittest discover -s tests -p 'test_*.py' -v`: **23 passed**.
- The package was run with only `dist/` plus Windows system directories in its runtime DLL search path. Version, binary stdio, TCP, VCOM registration, simulated USB/IP-to-socat-to-TCP, half-close, fork rejection, and nofork-exec rejection passed.
- An independent code review identified lifecycle and identity problems. The worker half-close, unsafe fork/process replacement, duplicate identity, and first-start COM readiness findings were fixed and checked before delivery. Remaining driver-API limits are described below.
- Upstream `test.sh -Z 20`: **18 passed, 2 failed**. The failures were test 14 `EXECPTY` and test 15 `SYSTEMPTY` (empty echo). Both reproduced against the saved unmodified `work/baseline-socat.exe`, at the default timeout and at `-t 1`; they are pre-existing in this MSYS environment. Logs: `work/logs/upstream-smoke.log`, `upstream-pty-baseline.log`, and `upstream-pty-baseline-t1.log`. The complete 608-test upstream suite was not run.

## Real installed-driver check

- Installed usbip-win2: **0.9.8.1**. The UDE/filter SYS and CAT files verified as **Valid**, signed by Microsoft Windows Hardware Compatibility Publisher. Their files were not changed.
- Native Windows COM API to local TCP peer, packaged executable: **COM11**, identity `SocatProof2`.
- COM→TCP: **4,364 exact binary bytes**; TCP→COM: **4,876 exact binary bytes**.
- Duplicate identity rejected without interrupting the first stream.
- socat exit code **0**, and the active COM mapping disappeared on exit.
- Earlier packaged fresh-port opening exposed a race between registry PortName assignment and usable device publication. The code now waits for `DN_STARTED` and the DOS device mapping; the fresh-identity final run passed.
- Machine code-integrity options: `0x2001`; kernel integrity enforcement **on**, Test Mode **off**, HVCI **off**. Secure Boot registry state **off**. No security settings were changed. This does not verify operation with Secure Boot/HVCI enabled.

Raw evidence is in `work/logs/tests-final.log`, `live-packaged-final.json`, `driver-signatures.json`, `code-integrity.json`, and `toolchain-packages.txt`.

## Windows installer

- Built `socat-1.8.1.3-vcom-win64-setup.exe` using Inno Setup 6. The outer installer and socat executable are unsigned.
- Embeds the unchanged `USBip-0.9.8.1-x64.exe` supplied from Downloads. SHA-256 matches the official release asset: `38cad6d4432b52d5bb9409d9ad03b72fdffc4ada4cd3a48fbeca1a2752a8518a`. Its Authenticode signature verified successfully, signed by Cloudyne Systems (Scheibling Consulting AB).
- The installer targets x64 Windows 10 version 1903 or later. ARM64 is excluded because the bundled kernel driver is x64.
- Per-user install into a path containing spaces, Start menu shortcut targets/arguments, eight installed-binary version/stdio/TCP/VCOM smoke checks, repeated installation, and silent uninstallation passed.
- Installed executable created **COM13** (`SetupProof1`), transferred **4,364 exact bytes COM-to-TCP** and **4,876 exact bytes TCP-to-COM**, rejected a duplicate identity, exited successfully, and removed the active COM mapping.
- Setup correctly detected the existing USBip 0.9.8.1 controller and skipped the bundled prerequisite. The driver file hash was unchanged after install, reinstall, and uninstall. Socat files, shortcuts and uninstall registration were removed; USBip was retained.
- The missing-driver path was reviewed against the upstream installer component names and silent-install options. It extracts the embedded setup, rechecks its SHA-256, requests elevation, waits for completion, checks the installed driver, and propagates restart requirements. **That path has not been run on a clean Windows machine or VM.** The working USBip installation was not removed for testing.

Evidence: `work/logs/installer-build.log`, `installer-install.log`, `installer-reinstall.log`, `installer-smoke.json`, `installer-live-vcom.json`, `installer-uninstall.log`, and `installer-uninstall.json`.

## Installer user PATH handling

- `tests/installer-path-smoke.ps1`: **10 cases passed**, exercising the same Pascal helper as the production installer against an isolated registry subtree. The real user PATH was verified unchanged by these tests.
- Cases cover a missing PATH, an existing empty PATH, raw text and registry type preservation for both `REG_SZ` and `REG_EXPAND_SZ`, reinstall without duplication, quoted/case/trailing-slash/environment-variable equivalents, later user additions, a user-edited owned entry, and changing the install directory.
- The directory-change test reproduced an old-uninstaller bug before the guard was added. The fixed helper keeps the new directory's entry when the old directory's uninstaller runs.
- Setup adds the directory to `HKCU\Environment\Path` and records ownership separately. Uninstall removes only an exact installer-owned entry; it preserves pre-existing equivalent entries and other changes. `ChangesEnvironment=yes` requests Windows environment refresh after install and uninstall.
- Evidence: `work/logs/installer-path-smoke-run.log`, `installer-path-results.json`, and the per-case `installer-path-*-install.log` / `installer-path-*-uninstall.log` files.

## Fork-based source branch

- Branch: `feat/windows-vcom-usbip`, based directly on `tag-1.8.1.3` of `divinebird/socat`, commit `12c08bf66d709fba17035ce95d85bd218428d9ba`.
- Compared the tag with the original official release archive: all **189 shared files match byte for byte**. The archive additionally contains generated `configure`, `doc/socat.1`, and `doc/socat.html`; Git additionally contains `RESEARCH`.
- Migrated only the eight changed upstream files and six new VCOM source/header files, plus tests, scripts, installer definitions and documentation. Generated build files, binaries, installers and toolchains are ignored.
- A fresh root-layout checkout regenerated `configure` with Autoconf and built socat, its utility programs and both test probes successfully using the existing isolated MSYS2 toolchain.
- All **23 focused tests passed** from this checkout. A live test created **COM14** (`BranchProof1`), transferred **4,364 exact bytes COM-to-TCP** and **4,876 exact bytes TCP-to-COM**, rejected a duplicate identity, exited successfully, and removed the active COM mapping.
- The Windows installer compiled successfully from the root-layout checkout, including the verified official USBip payload.
- Evidence: `work/logs/branch-tests.log`, `branch-live-vcom.json`, `branch-installer-build.log`, `autoconf.log`, `configure.log`, and `build-vcom.log`.

## Known feasibility limits

Automatic COM numbering only. No baud pacing or emulated UART modem-input/flow-control signals. Normal shutdown is verified; forced termination and driver attach timeout/late-completion recovery need further work. The signed driver's public unplug API takes a hub-port number, so matching the current import before unplug cannot atomically guard against another controller client changing that slot. Avoid concurrent external USBip device manipulation during this prototype's lifetime. This is a working feasibility build, not a production release.
