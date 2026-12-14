/*
 * wsp.h - portable C89 reimplementation of the WinSpeech 3.0N text-to-speech
 * engine (WSPLIB20.DLL, PC WholeWare 1995-1997).
 *
 * The engine converts English text to 8-bit unsigned mono PCM.  Output is
 * byte-for-byte identical to the original engine's Text2Buf/Phonic2Wave.
 * The default voice font (USENM11A.WSF), the main pronunciation dictionary
 * and the default user dictionary (GENERAL.WSD) are embedded in the library.
 *
 * All functions are reentrant with respect to distinct engine objects; a
 * single engine object must not be used from two threads at once.
 */
#ifndef WSP_H
#define WSP_H

#ifdef __cplusplus
extern "C" {
#endif

#define WSP_VERSION_STRING "wsp 1.0 (WSPLIB 2.01 compatible)"

/* Flags for wsp_text_to_pcm() - same bit values as the original Text2Buf. */
#define WSP_FLAG_DIGITS        0x0001u /* read all numbers digit by digit       */
#define WSP_FLAG_QUIET_PUNCT   0x0002u /* do not name most punctuation marks   */
                                       /* (quote, slash, dash, ...)            */
#define WSP_FLAG_NO_USER_DICT  0x0100u /* skip user dictionary and the spelling */
                                       /* of vowel-less words                   */
#define WSP_FLAG_SPELL_CAPS    0x0200u /* spell words written in all capitals   */

/* Return codes */
#define WSP_OK            0
#define WSP_ERR_NOMEM    -1
#define WSP_ERR_FORMAT   -2   /* not a voice font / dictionary            */
#define WSP_ERR_ARG      -3

/* Sentence types reported through wsp_text_to_pcm()'s `sentence` argument */
#define WSP_SENTENCE_NONE        0
#define WSP_SENTENCE_COMMA       1
#define WSP_SENTENCE_STATEMENT   2
#define WSP_SENTENCE_QUESTION    3
#define WSP_SENTENCE_EXCLAMATION 4
#define WSP_SENTENCE_SEMICOLON   5

typedef struct wsp_engine wsp_engine;

/* Create an engine with the embedded voice USENM11A, the main dictionary and
 * the default user dictionary GENERAL loaded, tempo 128 and pitch 128
 * (the defaults of the original DLL and of WinSpeech).  NULL on failure. */
wsp_engine *wsp_create(void);

/* Create an engine without loading the GENERAL user dictionary. */
wsp_engine *wsp_create_bare(void);

void wsp_destroy(wsp_engine *e);

/* Replace the voice with a voice font (.WSF file contents). */
int wsp_load_voice(wsp_engine *e, const unsigned char *data, unsigned long size);

/* Replace the user dictionary with a .WSD file image; pass NULL/0 to unload
 * it.  wsp_load_default_user_dictionary() reloads the embedded GENERAL.WSD. */
int wsp_load_user_dictionary(wsp_engine *e, const unsigned char *data, unsigned long size);
int wsp_load_default_user_dictionary(wsp_engine *e);

/* Speaking speed 0..255 (default 128).  Affects the generated samples. */
void wsp_set_tempo(wsp_engine *e, int tempo);
int  wsp_get_tempo(const wsp_engine *e);

/* Voice pitch 0..255 (default 128).  As in the original engine, pitch does
 * not change the samples; it selects the playback sample rate. */
void wsp_set_pitch(wsp_engine *e, int pitch);
int  wsp_get_pitch(const wsp_engine *e);
long wsp_get_sample_rate(const wsp_engine *e);     /* playback rate (Hz) */
long wsp_get_voice_sample_rate(const wsp_engine *e); /* recording rate (Hz) */

/* Synthesize text.  On success returns the number of PCM bytes (8-bit
 * unsigned, mono) and stores a buffer allocated with malloc() in *pcm, to be
 * released with wsp_free().  Negative on error.  `sentence` (may be NULL)
 * receives the WSP_SENTENCE_* type derived from the final punctuation. */
long wsp_text_to_pcm(wsp_engine *e, const char *text, unsigned int flags,
                     unsigned char **pcm, int *sentence);

/* Extension (not in the original engine): wsp_text_to_pcm() that also
 * reports positions in the audio, e.g. for screen reader indexing.  The
 * samples are exactly those of wsp_text_to_pcm().
 *   marks[i]     byte offsets into `text`, ascending;
 *   mark_pos[i]  receives the sample offset where the word starting at or
 *                after marks[i] is reached: the start of the pause that ends
 *                the previous word (0 for the first word), or the end of the
 *                audio when no word follows;
 *   complete     (may be NULL) is set to 0 when the text exceeded the
 *                engine's per-call limits (about 2400 normalised characters
 *                or 600 units) and the rest was dropped, as in the original. */
long wsp_text_to_pcm_marked(wsp_engine *e, const char *text, unsigned int flags,
                            unsigned char **pcm, int *sentence,
                            const long *marks, long *mark_pos, int nmarks, int *complete);

/* Synthesize a phoneme string (the engine's internal phoneme codes, as
 * produced by wsp_word_to_phonemes()), like the original Phonic2Wave. */
long wsp_phonemes_to_pcm(wsp_engine *e, const unsigned char *phonemes,
                         unsigned char **pcm);

/* Pronounce one word: writes the NUL-terminated phoneme string to `out`
 * (at least 512 bytes).  Like the original wordToPhonicDebug, `word` is
 * modified (case folding, cleanup).  Only the first 64 characters are used,
 * the engine's word size during synthesis.  Returns the phoneme count. */
int wsp_word_to_phonemes(wsp_engine *e, char *word, unsigned char *out);

/* Dictionary queries (original nSearch / bInDictionary). */
long wsp_user_dictionary_find(const wsp_engine *e, const char *word); /* index or -1 */
int  wsp_in_dictionary(const wsp_engine *e, const char *text, long pos);

void wsp_free(void *p);

/* Convenience: write a RIFF WAVE image of `pcm` to memory (malloc'd). */
long wsp_make_wav(const unsigned char *pcm, long n, long rate, unsigned char **wav);

#ifdef __cplusplus
}
#endif
#endif
