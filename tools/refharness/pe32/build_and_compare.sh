#!/bin/sh
# Build the NVDA add-on DLL as a genuine 32-bit Windows PE with clang + lld
# (no MinGW needed), run it with the Linux PE loader (../pe32test) and compare
# audio and marker positions with a native build of the same sources.
# usage: build_and_compare.sh corpus.txt
set -e
HERE=$(cd "$(dirname "$0")" && pwd); ROOT=$HERE/../../..; T=$(mktemp -d)
SRC="$ROOT/nvda/dll/wspdll.c $(ls $ROOT/src/*.c)"
for f in $SRC; do
  clang -target i686-w64-windows-gnu -std=c89 -O2 -mstack-probe-size=1000000 \
    -I$ROOT/include -I$ROOT/src -nostdlibinc -isystem $HERE -c -o $T/$(basename $f).o $f
done
clang -target i686-w64-windows-gnu -c -o $T/entry.o $HERE/entry.c
llvm-dlltool -m i386 -d $HERE/msvcrt.def -l $T/libmsvcrt.a
ld.lld -m i386pe --shared -e DllMainCRTStartup@12 -o $T/winspeech32.dll $T/*.o $T/libmsvcrt.a
gcc -O1 -o $T/pe32test $HERE/../pe32test.c $HERE/../harness.c
gcc -O2 -I$ROOT/include -I$ROOT/src -o $T/native $HERE/native.c $SRC
$T/pe32test $T/winspeech32.dll < "$1" > $T/pe.out
$T/native < "$1" > $T/native.out
cmp $T/pe.out $T/native.out && echo "32-bit Windows DLL: $(wc -l < $T/pe.out) records identical to native build"
rm -rf $T
