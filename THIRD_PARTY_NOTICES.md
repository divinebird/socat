# Third-party notices and source

This is a local experimental build of socat 1.8.1.3 with an integrated VCOM address. The complete modified socat source is in this repository root, based on `tag-1.8.1.3` of https://github.com/divinebird/socat (commit `12c08bf66d709fba17035ce95d85bd218428d9ba`). Upstream: http://www.dest-unreach.org/socat/. Its GPL text and OpenSSL notice are retained in that directory and the installed application's `licenses/` directory.

The OpenSSL 4 compatibility change follows the MSYS2 socat recipe: https://github.com/msys2/MSYS2-packages/tree/master/socat. The applied patch SHA-256 is `2a987f2df8babee7249377f724b2659b2309e2c0f00b9ac4f5af9df93a58df0a`.

The Windows controller ABI definitions in `vcom-win32.c` are adapted from usbip-win2 v.0.9.8.1. The socat setup embeds the unchanged official `USBip-0.9.8.1-x64.exe` installer and installs it only when the controller driver is absent. No USBip binaries or driver signatures are modified. Source and release: https://github.com/vadimgrn/usbip-win2/tree/v.0.9.8.1 and https://github.com/vadimgrn/usbip-win2/releases/tag/v.0.9.8.1. Its release SHA-256 is `38cad6d4432b52d5bb9409d9ad03b72fdffc4ada4cd3a48fbeca1a2752a8518a`.

## usbip-win2 — BSD 2-Clause License

Copyright (c) 2021-2026, Vadym Hrynchyshyn <vadimgrn@gmail.com>

Redistribution and use in source and binary forms, with or without modification, are permitted provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright notice, this list of conditions and the following disclaimer.
2. Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the following disclaimer in the documentation and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

## MSYS2 runtime and libraries

The binary package uses MSYS2's MSYS POSIX runtime and its OpenSSL, readline, and ncurses libraries. Their installed license texts are copied into `dist/licenses/` where supplied. Package metadata and corresponding source packages are available from https://packages.msys2.org/ and https://repo.msys2.org/msys/sources/. The local installed package manifest is recorded in `work/logs/toolchain-packages.txt` after verification. Review redistribution requirements before publishing this experimental bundle; it is currently a local development artifact.
