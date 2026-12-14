# WinSpeech add-on for NVDA

An NVDA synthesizer driver for the reimplemented WinSpeech 3.0N engine.

```
nvda/
  build_addon.bat            builds both DLLs and winspeech-<version>.nvda-addon
  dll/wspdll.c               flat C (cdecl) interface of the engine, built as winspeech.dll
  addon/manifest.ini
  addon/doc/en/readme.html   user documentation shown by the add-on store/manager
  addon/synthDrivers/winspeech/__init__.py     the driver
  addon/synthDrivers/winspeech/lib/x86|x64/    winspeech.dll, created by the build
  test/                      Linux test harness with stand-in NVDA modules
```

## Building

Install both MinGW-w64 toolchains. With MSYS2, open the MSYS2 shell and run
`pacman -S mingw-w64-i686-gcc mingw-w64-x86_64-gcc`. Then, from a normal
command prompt:

```bat
cd nvda
build_addon.bat
```

If your toolchains are not in `C:\msys64\mingw32\bin` and `C:\msys64\mingw64\bin`,
set `MINGW32` / `MINGW64` first. The DLLs are linked statically, so they don't
need any MinGW runtime DLLs. Packaging uses the `tar.exe` that comes with
Windows 10 and later.

## Compatibility

* 32-bit NVDA 2023.1 – 2025.3 (Python 3.7/3.11) loads `lib\x86\winspeech.dll`.
* 64-bit NVDA 2026.1 and later (Python 3.13) loads `lib\x64\winspeech.dll`.

The driver picks the DLL by pointer size. It is written for Python 3.7 syntax
and uses only long-standing NVDA APIs (`nvwave.WavePlayer`,
`synthDriverHandler` notifications, `autoSettingsUtils` settings).

## Behaviour

* **Audio** goes through `nvwave.WavePlayer` (16-bit mono, 22050 Hz) to the
  output device NVDA is configured for.
* **The samples are the original engine's.** The DLL calls the engine's
  `Text2Buf` equivalent and only resamples, scales the volume and converts to
  16 bits. The tests check this against the engine's 8-bit output.
* **Pitch** works as in the original engine. WinSpeech never changed the
  samples for pitch; it played them at a different rate, about 9.6–12.3 kHz.
  The DLL resamples from that rate to 22050 Hz, so higher pitch is also
  slightly faster, as in WinSpeech. Pitch commands, such as capital-letter
  pitch, work mid-sequence.
* **Rate** is the engine's tempo (0–255). The engine drops or repeats pitch
  periods in seven steps and scales the pauses between words.
* **Utterances**: the strings of one `speak()` call are joined, so NVDA's
  separate "Start" and "button" become one utterance. The DLL then speaks the
  text sentence by sentence, splitting at `.` `!` `?` `;` and line breaks. A
  `.` after a dictionary abbreviation such as "Dr." does not end a sentence.
  * **Why it splits:** the original engine drops everything after about 2,400
    normalised characters or 600 sound units in one call. It also only gives
    question intonation to the last 7 units of a call.
  * **Over-long sentences** are split further, at a comma or a space.
  * **Sound:** the audio of each piece is exactly what the original produces
    for it.
* **Indexing / say all**: an index becomes a marker in front of the word that
  follows it.
  * **Placement:** the engine reports the sample where the previous word's
    pause starts, and the DLL splits the audio there. Markers never change the
    audio, and the tests check this.
  * **Notification:** the driver attaches `synthIndexReached` (`onDone`) to
    the audio just before the marker, so it fires when playback reaches that
    point.
  * **End of text:** indexes at the end of the text fire after the last
    sample. `synthDoneSpeaking` follows `player.idle()`.
* **Cancel** aborts the engine (`wsd_abort`), drops queued speech and stops
  the player. **Pause** pauses the player.
* **Commands**: Index, CharacterMode, Break, Pitch, Rate and Volume.
  CharacterMode makes the engine spell letters by their names. Break inserts
  silence.
* **Latency**: trailing silence at the end of each `speak()` call is dropped,
  so `synthDoneSpeaking` comes as soon as the speech ends.
* **Text**: Unicode is reduced to ASCII. The engine reads bytes 0x80–0xff as
  pauses. Curly quotes and dashes become ASCII, accented letters lose their
  accents, and a few symbols such as `°` and `½` become words.
* **Threading**: speech runs on a worker thread. The settings live in the
  driver and are passed with each call, so they can change while speaking.

## Settings

| NVDA setting | Engine | Default |
|---|---|---|
| Rate | tempo 0–255 (`50` ↔ 128, the engine default) | 50 |
| Pitch | pitch 0–255 → playback rate | 50 |
| Volume | output gain | 100 |
| Use user dictionary | load or unload the built-in GENERAL.WSD | on |
| Spell words without vowels | when off, engine flag 0x100, which also skips the user dictionary, as in the original | on |
| Spell words in capitals | engine flag 0x200, as in WinSpeech | off |
| Read numbers as digits | engine flag 0x1 | off |
| Engine names punctuation | when off, engine flag 0x2. NVDA's own symbol processing normally handles punctuation | off |

All settings appear in the Voice settings panel and in the synth settings
ring. The original engine has only the one voice, so there is no voice or
inflection setting.

## Testing without Windows

`test/run.sh` builds the engine as a shared library and runs the driver
against minimal stand-ins for NVDA's modules. It checks:

* the DLL's audio equals the original engine's output, only resampled, at
  several pitches and volumes;
* markers don't change the audio and arrive in order;
* a long paragraph and a 2,000-character sentence are spoken completely;
* a say-all sequence, and "Start" + "button", are one utterance;
* an index after every word arrives in order, each at its own position;
* cancel works;
* the commands and every setting have the expected effect and round-trip;
* a 40-paragraph say all delivers every index;
* 300 random speak/cancel/setting changes.

`../tools/refharness/pe32test.c` also runs the add-on DLL built as a genuine
32-bit Windows PE (clang + lld, see `../tools/README.md`). It compares the
audio and marker positions with the native build. That check found a
`long`-overflow bug that only shows where `long` is 32 bits, which includes
64-bit Windows, and it is fixed. None of this tests the real NVDA GUI or audio
stack.
