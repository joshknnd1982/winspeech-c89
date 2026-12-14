# Reference harness: runs the original 32-bit WSPLIB20.DLL on x86-64 Linux
# (IA-32 compatibility mode, Win32 imports emulated) and the C89 library side
# by side.  Set WSPDIR to the directory with the unpacked WinSpeech files.
WSPDIR ?= ../../orig
all: ref2 mine
ref2: ref2.c harness.c harness.h
	$(CC) -O1 -g -DWSPDIR='"$(WSPDIR)"' -o $@ ref2.c harness.c
mine: mine.c ../../libwsp.a
	$(CC) -O2 -I../../include -o $@ mine.c ../../libwsp.a
../../libwsp.a:
	$(MAKE) -C ../.. libwsp.a
clean:
	rm -f ref2 mine
