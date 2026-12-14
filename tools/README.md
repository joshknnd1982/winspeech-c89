# Tools

* `gendata.py DLL WSF WSD srcdir` regenerates `src/wsp_data.[ch]` and the
  chunked data files `src/wsp_dNN.c`.
* `refharness/` runs the original 32-bit `WSPLIB20.DLL` natively on x86-64
  Linux, with no Wine, and diffs it against the library:
  * The loader maps the PE at its preferred base.
  * It switches to IA-32 compatibility mode through a signal handler.
  * It traps each Win32 import with a `HLT` stub and emulates it.

  Build it with `make WSPDIR=/path/to/winspeech/files`. Then run
  `cmpbig.sh MODE FLAGS TEMPO corpus.txt`, where MODE is `t` (text), `w` (word)
  or `p` (hex phonemes) and TEMPO is `-` for the default. Set `HSURVIVE=1`
  (cmp.py does this) to report crashes inside the original DLL instead of
  aborting.
* `refharness/pe32/build_and_compare.sh corpus.txt` builds the NVDA add-on
  DLL as a real 32-bit Windows PE with clang and lld, without MinGW. It runs
  the DLL through the same loader (`pe32test.c`) and compares audio and marker
  positions with a native build.
* `re/` holds the reverse-engineering helpers used to produce the C code. They
  expect the DLL and an `objdump -d -M intel` listing at the paths set at the
  top of each script:
  * `fn.py`: annotated disassembly with labels and resolved jump tables;
  * `cond.py`: folds MSVC inline `strcat` idioms;
  * `dd.py`: hex dumps by virtual address;
  * `lift6060.py` and `struct6060.py`: mechanically lift the letter-to-sound
    rule function into the rule chains in `src/wsp_lts.c`.
