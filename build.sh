#!/bin/bash
# Builds release/Pulse.ex_ and bumps release/build.txt. Commit both together.
set -e
cd "$(dirname "$0")"
B=$(( $(cat release/build.txt 2>/dev/null || echo 0) + 1 ))
echo "#define BUILD_ID $B" > src/build.h
x86_64-w64-mingw32-windres src/pulse.rc -O coff -o /tmp/pulse_res.o
x86_64-w64-mingw32-gcc -O2 -s -std=gnu11 -Wall -Wno-unused-function -mwindows -municode -static \
  src/main.c src/engine.c src/midi.c src/musicxml.c /tmp/pulse_res.o -o /tmp/Pulse.exe \
  -lgdi32 -luser32 -lwinmm -lwininet -lcomdlg32 -lshell32 -lole32 -lmfuuid -lm
mkdir -p release
cp /tmp/Pulse.exe release/Pulse.ex_
echo $B > release/build.txt
echo "Built Pulse build $B"
