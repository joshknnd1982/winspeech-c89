#!/bin/sh
# Test the NVDA driver on Linux against stand-in NVDA modules (test/fakenvda):
# builds the engine as a shared library and loads it as lib/x64/winspeech.dll.
set -e
cd "$(dirname "$0")"
rm -rf build && mkdir -p build/winspeech/lib/x64
cp ../addon/synthDrivers/winspeech/__init__.py build/winspeech/
gcc -std=c89 -pedantic -Wall -Wextra -O2 -shared -fPIC -I../../include -I../../src \
    -o build/winspeech/lib/x64/winspeech.dll ../dll/wspdll.c ../../src/*.c
python3 test_driver.py
python3 stress.py
