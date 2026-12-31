# WinSpeech 3.0N in portable C89 (wsp)

A reimplementation of the PC WholeWare WinSpeech 3.0N engine (1997) as a dependency-free C89 library, with an NVDA synthesizer add-on. It produces the same audio as the original `WSPLIB20.DLL`, byte for byte.

- Voice and dictionaries built in
- Text or phoneme input
- NVDA add-on for 32-bit and 64-bit NVDA

## Download

Compiled packages are under [Releases](https://github.com/joshknnd1982/winspeech-c89/releases). To install the NVDA add-on, open the `.nvda-addon` file while NVDA is running.

## Build

```sh
make
make check
```

The add-on is built on Windows with `nvda\build_addon.bat` and both MinGW-w64 toolchains.

## Documentation

- [Full technical README](https://github.com/joshknnd1982/winspeech-c89/blob/main/README.md)
- [NVDA add-on notes](https://github.com/joshknnd1982/winspeech-c89/blob/main/nvda/README.md)

## Rights

The embedded data is (c) 1995-1997 PC WholeWare, whose shareware licence allows evaluation use only. Check your rights before redistributing. The code is under the [MIT License](https://github.com/joshknnd1982/winspeech-c89/blob/main/LICENSE), which does not cover this data; [NOTICE](https://github.com/joshknnd1982/winspeech-c89/blob/main/NOTICE) says more.
