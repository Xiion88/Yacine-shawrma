#!/bin/bash
# Caisse Shawarma +213 — Windows 7 SP1 32-bit (native C++ Win32, i686, static)
# Imports kept XP/Win7-safe (win32 thread model, no Vista+ functions).
set -e
cd "$(dirname "$0")"
CXX=${CXX:-i686-w64-mingw32-g++-win32}
command -v "$CXX" >/dev/null 2>&1 || CXX=i686-w64-mingw32-g++
RC=${RC:-i686-w64-mingw32-windres}
CC=${CC:-i686-w64-mingw32-gcc-win32}
command -v "$CC" >/dev/null 2>&1 || CC=i686-w64-mingw32-gcc
mkdir -p dist
# GitHub snapshot: SQLite amalgamation is split in parts (upload size limit).
if [ ! -f src/sqlite/sqlite3.c ]; then cat src/sqlite/parts/sqlite3.c.part* > src/sqlite/sqlite3.c; fi
$RC src/app.rc -O coff -o dist/app.res
# SQLite amalgamation embedded statically (no sqlite3.dll to install).
# _WIN32_WINNT=0x0501 keeps every import XP/Win7-safe.
$CC -O2 -D_WIN32_WINNT=0x0501 -DWINVER=0x0501 \
  -DSQLITE_THREADSAFE=1 -DSQLITE_OMIT_LOAD_EXTENSION -DSQLITE_DQS=0 \
  -DSQLITE_DEFAULT_MEMSTATUS=0 -DSQLITE_TEMP_STORE=2 -DSQLITE_OMIT_DEPRECATED \
  -c src/sqlite/sqlite3.c -o dist/sqlite3.o
$CXX -O2 -std=gnu++14 -fno-threadsafe-statics \
  -D_WIN32_WINNT=0x0601 -DWINVER=0x0601 -D_WIN32_IE=0x0601 \
  -o dist/Caisse-Shawarma-213-Win7.exe src/main.cpp dist/sqlite3.o dist/app.res \
  -mwindows -municode -s -static -static-libgcc -static-libstdc++ \
  -Wl,--major-os-version,6 -Wl,--minor-os-version,1 \
  -Wl,--major-subsystem-version,6 -Wl,--minor-subsystem-version,1 \
  -lgdiplus -lgdi32 -luser32 -lcomctl32 -lcomdlg32 -lshell32 -lole32 -lwinspool -luuid -lntdll
python3 packaging/audit-imports.py dist/Caisse-Shawarma-213-Win7.exe objdump
file dist/Caisse-Shawarma-213-Win7.exe; ls -l dist/Caisse-Shawarma-213-Win7.exe
