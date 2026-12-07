#!/usr/bin/env bash
set -euo pipefail
root=$(cygpath -u "$1")
cd "$root"
case "$(gcc -dumpmachine)" in
  *-msys|*-cygwin) ;;
  *) echo 'Use the MSYS/Cygwin POSIX compiler, not MinGW GCC.' >&2; exit 1 ;;
esac
mkdir -p "$root/work/logs"
if [[ ! -f configure || configure.ac -nt configure ]]; then
  autoconf -o configure configure.ac > "$root/work/logs/autoconf.log" 2>&1
  chmod +x configure
fi
if [[ ! -f config.status ]]; then
  ./configure CFLAGS='-O2 -g -std=gnu11' --prefix=/usr --disable-libwrap \
    > "$root/work/logs/configure.log" 2>&1
else
  ./config.status Makefile > "$root/work/logs/config-status-vcom.log" 2>&1
fi
make -j"${SOCAT_JOBS:-6}" socat procan filan > "$root/work/logs/build-vcom.log" 2>&1
gcc -std=gnu11 -Wall -Wextra -Werror -pthread -I. \
  tests/vcom-protocol-server.c vcom-usbip.c -o work/vcom-protocol-server.exe
gcc -std=gnu11 -Wall -Wextra -Werror -I. -DVCOM_PROBE_BLOCK_DRIVER \
  tests/win32-probe.c vcom-win32.c -Wl,--wrap=__imp_DeviceIoControl \
  -lsetupapi -lcfgmgr32 -ladvapi32 -o work/win32-probe.exe
work/win32-probe.exe
./socat -V
