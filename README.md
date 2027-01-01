# wsp — WinSpeech 3.0N engine in portable C89

A reimplementation of **WSPLIB20.DLL**, the text-to-speech engine of PC WholeWare's
WinSpeech 3.0N (1997), as a dependency-free ANSI C (C89) library. For any input
on which the original engine runs without crashing, it produces the same 8-bit PCM
**byte for byte**. The engine's data (voice font, main dictionary, unit table and
default user dictionary) is compiled into the library, so no files are needed at
runtime.

```c
#include "wsp.h"

wsp_engine *e = wsp_create();                 /* voice + dictionaries built in */
unsigned char *pcm;
long n = wsp_text_to_pcm(e, "Hello, world!", 0, &pcm, NULL);
/* pcm: n bytes of 8-bit unsigned mono PCM; play at wsp_get_sample_rate(e) Hz */
wsp_free(pcm);
wsp_destroy(e);
```

## Building

```sh
make            # libwsp.a, the wspsay example, the regression test
make check      # compare against output recorded from the original DLL
./wspsay -o hello.wav "On May 3rd it cost \$12.50."
```

To build without make (e.g. in a Visual C++ project), compile all of
`src/*.c` with `include` and `src` on the include path; there are no platform
dependencies. The code is checked with gcc and clang, `-std=c89 -pedantic
-Wall -Wextra -Werror`, with signed and unsigned `char`, and under
AddressSanitizer and UBSan.

The embedded data (~720 KB) is split over `src/wsp_data.c` and `src/wsp_d01.c`
… `src/wsp_d12.c`. No array is larger than 16 KB (below C89's 32,767-byte
object limit) and no file holds more than 64 KB of data, which keeps old
compilers such as Visual C++ 6 within their internal heap limits. The pieces
are joined in memory when an engine is created. To change the piece sizes,
edit `CHUNK`/`PER_FILE` in `tools/gendata.py` and regenerate.

## API summary (`include/wsp.h`)

| Function | Original export | Purpose |
|---|---|---|
| `wsp_create()` / `wsp_create_bare()` | `OpenSpeech`, `LoadDictionary` | Engine with the embedded voice, with/without GENERAL.WSD |
| `wsp_text_to_pcm(e, text, flags, &pcm, &type)` | `Text2Buf` | Text → PCM; also reports the sentence type |
| `wsp_text_to_pcm_marked(...)` | — | The same samples, plus the positions of word markers (for indexing) |
| `wsp_phonemes_to_pcm(e, ph, &pcm)` | `Phonic2Wave` | Phoneme string → PCM |
| `wsp_word_to_phonemes(e, word, out)` | `wordToPhonicDebug` | Pronunciation of one word |
| `wsp_set_tempo` / `wsp_get_tempo` | `SetTempo` / `GetTempo` | Speed 0–255 (changes the samples) |
| `wsp_set_pitch` / `wsp_get_pitch` / `wsp_get_sample_rate` | `SetPitch` / `GetPitch` | Pitch 0–255 (selects the playback rate only, as in the original) |
| `wsp_load_voice` | `OpenSpeech` | Load another `.WSF` voice font from memory |
| `wsp_load_user_dictionary` | `LoadDictionary` | Load/unload a `.WSD` user dictionary from memory |
| `wsp_user_dictionary_find`, `wsp_in_dictionary` | `nSearch`, `bInDictionary` | Dictionary queries |
| `wsp_make_wav` | — | Wrap PCM in a RIFF/WAVE header |

Flags have the original's bit values: `WSP_FLAG_DIGITS` (0x1), `WSP_FLAG_QUIET_PUNCT`
(0x2), `WSP_FLAG_NO_USER_DICT` (0x100), `WSP_FLAG_SPELL_CAPS` (0x200). WinSpeech
itself only ever passes 0x2 and 0x200.

The original's playback-only exports (`Speak`, `Say`, `PauseSpeech`, `ResumeSpeech`,
`PurgeAll`, `SetVolume`, `SetCBMsgParam`, `SetSyncParam`, `CBWProc`) drive
`waveOut` and a window-message callback. They have no portable equivalent and
do not affect the samples, so they are not reimplemented. Play the PCM with any
audio API at `wsp_get_sample_rate()`.

An engine object holds all of its state, so separate engines can run on
different threads.

## NVDA add-on

`nvda/` contains an NVDA synthesizer add-on for 32-bit and 64-bit NVDA, with
indexing and say all, built with MinGW-w64 by `nvda\build_addon.bat`. See
[nvda/README.md](nvda/README.md).

## How it works

See [docs/ENGINE.md](docs/ENGINE.md). In short: text normalisation (numbers,
money, ordinals, punctuation names) → dictionary lookup with suffix stripping
or ~330 letter-to-sound rules → lexical stress → syllable clusters →
demisyllable units (523 recorded 11,025 Hz 8-bit units) → concatenation with
tempo control by dropping or duplicating pitch periods, plus "question"
intonation by sample squeezing.

## Verification

The tests ran the **original DLL itself** on Linux.
`tools/refharness/` loads the 32-bit PE, runs it in IA-32 compatibility mode and
emulates its Win32 imports. The same inputs then went through this library, and
the outputs were compared.

| Test set | Records | Mismatches |
|---|---:|---:|
| Pronunciation of every main/user dictionary word | 17,712 | 0 |
| Inflected forms (‑s, ‑es, ‑ed, ‑ing, ‑ly, ‑ies …) | 98,914 | 0 |
| Random letter strings (letter-to-sound rules) | 30,000 | 0 |
| Raw-byte words, word API | 10,000 | 0 (3,209 crash the original) |
| Prose sentences → PCM | 32,347 | 0 (1 crashes the original) |
| Number/money/punctuation fuzz → PCM | 20,000 | 0 (38 crash the original) |
| Raw-byte / acronym text, flags 0, 0x100, 0x200, 0x202 | 4 × 6,000 | 0 |
| All flag combinations, 2 corpora | 14 × 3,000 | 0 |
| Every tempo band boundary (18 values), 2 corpora | 36 × 800 | 0 |
| Phoneme strings → PCM, 6 tempos | 6 × 15,000 | 0 |
| Decompressed voice data, pitch→rate table (all 256) | — | identical |

`test/golden.txt` stores CRC-32s of the original's output for 977 of these cases
(several flags and tempos), so `make check` works without the DLL.

## Fidelity notes

The original's quirks are kept on purpose, because they change the audio:
"greater **then**", "less then", "two **hundreds**", "two **thousands**", "zero
dollar". Other kept behaviours: the stem mutation in failed `-ied`/`-ily`
lookups, letter-cleanup that skips the character after a removed one, the
`$` → "dollar sign" rule, and the power-of-two dictionary search.

On some inputs the original crashes, or overwrites its own stack in a way that
depends on what is in memory. For those inputs there is no single "original
output" to match, so this library does something safe instead:

* Spelling a word that contains a character other than a letter or apostrophe,
  e.g. a lone `.` after an ordinal in `289ST.`. The original reads an invalid
  pointer. The library skips the character. The three table slots that point
  at constant bytes are reproduced exactly.
* Normalised text longer than ~2,400 characters, around 1,000+ characters of input.
  The original overruns its stack frame and smashes the return address. The
  library truncates at the same 2,400-character point.
* A single word with 21 or more stressed syllables, e.g. a spelled-out
  consonant string of 21+ letters. The original overwrites a return address.
* A word whose pronunciation exceeds 123 phonemes. The original overflows into its
  unit array, so its output depends on heap contents.
* The byte before the word buffer, read by one context rule, is the high byte of
  the sentence type in the original's `Text2Buf` frame, so it is always 0. The
  library uses 0.

## Sona Linux and NixOS

WinSpeech speaks on [Sona Linux](https://www.sonalinux.com) and NixOS (64-bit PCs) through Speech Dispatcher, so Linda, Orca and Fenrir can use it.

1. From the release named "Sona Linux and NixOS" on the [releases page](https://github.com/joshknnd1982/winspeech-c89/releases), download `winspeech-speechd-1.0.1-x86_64-linux.nix-closure.xz` and `winspeech-speechd-1.0.1-x86_64-linux.store-path.txt`.
2. In a terminal, in the folder with both files:

   ```sh
   xz -dc winspeech-speechd-1.0.1-x86_64-linux.nix-closure.xz | sudo nix-store --import
   nix profile add $(cat winspeech-speechd-1.0.1-x86_64-linux.store-path.txt)
   winspeech-voice-setup
   ```

   Instead of the last command you can use the new menu entry, "Set up the WinSpeech voice".

3. Choose the voice in Sona Manager, Speech, or try it: `spd-say -o winspeech hello`

`winspeech-voice-setup --remove` takes the voice out again.

Fenrir, the screen reader of the text consoles, runs as root and has a Speech Dispatcher of its own. `winspeech-voice-setup --console` adds the voice there too; it asks for your password. On NixOS, [nixos-module.nix](nixos-module.nix) adds the voice for everybody on the computer.

Rate, pitch, volume, voice and language are set in the screen reader. The engine's own settings have a command, and a change is heard in the next words spoken:

```sh
winspeech-settings                 # lists them, and what they are now
winspeech-settings EndPause 100   # changes one
winspeech-settings --help          # says the rest
```

To build it yourself instead, in this folder: `nix-build -E 'with import <nixpkgs> { config.allowUnfree = true; }; callPackage ./package.nix { }'`

## Data and licensing

`tools/gendata.py` regenerates `src/wsp_data.[ch]` and `src/wsp_dNN.c` from `WSPLIB20.DLL`,
`USENM11A.WSF` and `GENERAL.WSD`. The voice font is stored in its original
LZSS-compressed form and decompressed by `wsp_load_voice()`.

The embedded data is © 1995–1997 PC WholeWare. The shareware licence that came
with it (README.TXT) allows use for evaluation only. Check that you have the
rights you need before redistributing anything built from this library.

## License

The code is free software under the [MIT License](LICENSE). The voice data built into it comes from the original program and is not covered by that license; [NOTICE](NOTICE) says more.
