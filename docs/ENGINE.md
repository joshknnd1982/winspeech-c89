# WinSpeech 3.0N engine internals

This describes WSPLIB20.DLL 2.01, as reconstructed for this library. Addresses are
virtual addresses in the original DLL (image base 0x10000000).

## Pipeline (`Text2Buf`, 0x10001530 → `wsp_text_to_pcm`)

1. **Normalisation** (0x1000a630, `wsp_normalize`). The text is copied into a
   2,400-character work buffer.
   * Letters and apostrophes pass through.
   * Digit runs, with embedded `,`/`.` followed by a digit, become words
     (0x1000b000, 0x10003880). Up to 9 digits are read as a number, with
     "million(s)/thousand(s)/hundred(s)".
   * A run followed by a non-delimiter, a run of more than 3 digits without a comma,
     or flag 0x1 is read digit by digit.
   * `st/nd/rd/th` make an ordinal. A preceding `$` makes money:
     "dollar(s) and N cent(s)".
   * Punctuation becomes words ("percent", "slash", "__ quote __") or pause
     markers (`__`). Flag 0x2 silences most of them.
   * A `.` is kept only when the surrounding token is a dictionary entry
     (abbreviation, 0x1000b1a0).
   * The last non-blank character gives the sentence type: `,`=1, `.`=2, `?`=3,
     `!`=4, `;`=5.
2. **Tokenising**: `strtok` on spaces. Each token is copied into a 64-byte word
   buffer. This stops once 600 units have been produced.
3. **Pronunciation** (0x10002ba0, `word_to_phonemes`):
   * leading `_` → pause phonemes (`?` = 0x3f);
   * user dictionary (unless flag 0x100);
   * spelling of words without vowels, or of all-caps words with flag 0x200,
     using letter-name phonemes;
   * main dictionary, then the stem of `-s`, `-es`/`-'s`, `-ies`, `-ed`, `-ied`,
     `-ly`, `-ily`, `-ing`/`-e+ing` with fixed suffix phonemes;
   * otherwise the letter-to-sound rules (0x10006060, `wsp_lts`). The rules are
     ordered per initial letter. Each rule is a literal match plus context
     predicates (0x10005070, 59 selectors). A stress pass (0x1000ae40) then sets
     bit 7 on one vowel, using a vowel-pair dominance table and a "-tion" rule.
4. **Units** (0x10001e90, `phonemes_to_units`). Phonemes are grouped into
   clusters of an optional onset consonant or sonorant, a vowel, and an optional
   sonorant coda. Each cluster becomes one or two 16-bit demisyllable codes,
   which are looked up by binary search in UNIPHTBL (523 entries). Units after
   the first in a stressed cluster get bit 15. Each word ends with 0xffff.
5. **Waveform** (0x1000b9a0, `synth_unit`):
   * Units 0..0x1a9 are copied verbatim.
   * Other units are time-scaled by tempo. One pitch period in every n+1 is
     dropped (faster), or one in every n is duplicated (slower). Period
     boundaries are the minimum sample within ±B of A samples (A=102, B=10 for
     USENM11A).
   * Unstressed units use the next-faster mode.
   * Stressed units are also "squeezed" by deleting one sample in every 12+
     (0x10003800), which raises pitch.
   * Questions squeeze the last 7 units.
   * Word boundaries insert silence (0x80): (31 − tempo/8)·600/31 samples,
     doubled at tempo ≤ 64 and again at ≤ 16, plus a fifth of the samples
     beyond 4,000 in the word.

Tempo modes (`SetTempo`, value/32): 0x8001, 0x8002, 0x8003, 0, 0, 3, 2, 1.
Pitch only sets the playback rate:
`((rateHi − rateLo)·pitch/255 + rateLo)/100·100`, where rateHi = (sr/1000)·1125
and rateLo = 2·sr − rateHi, with fix-ups 8600→8500, 8700→8800, 11400→11300.
Before the first synthesis the 11,025 Hz values are used.

## Phoneme codes

| code | | code | | code | | code | |
|---|---|---|---|---|---|---|---|
| 01 | ae (cat) | 0b | ow (boat) | 15 | ng | 1f | p |
| 02 | eh (bed) | 0c | ih (thin) | 16 | b | 20 | s |
| 03 | oy (boy) | 0d | iy (bee) | 17 | ch | 21 | sh |
| 04 | ao (caught) | 0e | er (bird) | 18 | d | 22 | t |
| 05 | aw (cow) | 0f | ah (judge) | 19 | dh (the) | 23 | th (thin) |
| 06 | ey (A) | 10 | ax (schwa) | 1a | f | 24 | v |
| 07 | uw (pool) | 11 | l | 1b | g | 25 | w |
| 08 | uh (book) | 12 | r | 1c | hh | 26 | wh (what) |
| 09 | aa (cot) | 13 | m | 1d | jh | 27 | y |
| 0a | ay (bite) | 14 | n | 1e | k | 28 | z |
| | | | | | | 29 | zh |

0x3f is a pause and bit 7 marks stress. Classes: ≤0x10 vowel, 0x11–0x15
sonorant, ≥0x16 obstruent.

Unit code layout: bits 0–4 hold the vowel, bits 5–9 the obstruent (code − 0x15),
bits 10–14 the sonorant (code − 0x10). Bit 15 marks the second, vowel-to-coda
half. 0x8021 is the pause unit.

## File formats

* **Dictionary entries** (DICTTBL resource and `.WSD` after an 8-byte header
  starting `0F 17`):
  * the word, each byte stored as `c − 0x40`;
  * a `0x80` byte;
  * the phoneme bytes;
  * a terminating `0x00`.

  Entries are sorted case-insensitively. The main dictionary holds 17,617
  words and GENERAL.WSD holds 95.
* **Voice font `.WSF`**: an 0x8b0-byte header containing:
  * at 0x000: 524 dword unit offsets;
  * at 0x830: magic 0x072538ff;
  * at 0x838: data size;
  * at 0x83c: voice id;
  * at 0x85c: sample rate;
  * at 0x860: period centre A (low word) and half-width B (high word).

  After the header comes the unit data, compressed with LZSS (4 KiB ring
  initialised to spaces, 18-byte matches, flag byte per 8 items).
