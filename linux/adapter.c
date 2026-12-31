/* SPDX-License-Identifier: MIT
 * adapter.c: WinSpeech 3.0N for the shared Speech Dispatcher module (sd_engine.c).
 * This licence covers the files in linux/ only, not the engine. */
#include "../nvda/dll/wspdll.c"
#include <stdio.h>
#include <stdlib.h>
#include "sd_engine.h"

const char *const sdm_name = "winspeech";
const int sdm_charset = SDM_ASCII;
const int sdm_max_chunk = 1000;          /* the engine drops text past about 2400 characters */
const int sdm_gap_ms = 0;                /* its sentences bring their own pauses */
const int sdm_cut_at_marks = 0;
const char *const sdm_names = "";
const int sdm_has_pitch = 1;
const int sdm_has_range = 0;
static WsdHandle *h;

const SdmVoice *sdm_voices(int *n)
{
    static const SdmVoice v[] = { { "WinSpeech", "en-US", "none", 'm' } };
    *n = 1;
    return v;
}
static char dict_file[SDM_FILE], font_file[SDM_FILE];
enum { O_DICT, O_VOWELS, O_CAPS, O_DIGITS, O_PUNCT, O_DICTFILE, O_FONT };
SdmOption sdm_options[] = {
    SDM_YES_NO("UserDictionary", "whether the engine's second dictionary, GENERAL, is used", 1),
    SDM_YES_NO("SpellNoVowels", "whether words without vowels are spelled; no also turns the second dictionary off", 1),
    SDM_YES_NO("SpellCapitals", "whether words in capitals are spelled", 0),
    SDM_YES_NO("ReadDigits", "whether numbers are read digit by digit", 0),
    SDM_YES_NO("NamePunctuation", "whether the engine names punctuation marks by itself", 0),
    SDM_NAMED_FILE("Dictionary", "a WinSpeech dictionary of your own, a .WSD file, in place of GENERAL", dict_file),
    SDM_NAMED_FILE("VoiceFont", "a WinSpeech voice font, a .WSF file, in place of the voice", font_file),
    SDM_END };
#define OPT(o) (sdm_options[o].value)
int sdm_rate(void) { return (int)wsd_output_rate(); }
int sdm_open(const char *dir, char *err, int size)
{
    (void)dir;
    h = wsd_open(1);
    if (!h) snprintf(err, (size_t)size, "WinSpeech did not start");
    return h ? 0 : -1;
}
static int scale(int p) { return (p * 255 + 50) / 100; }     /* as in the NVDA add-on */
void sdm_configure(void)                 /* a new engine: it cannot go back to its own voice */
{
    long n;
    char *b;
    WsdHandle *fresh = wsd_open(OPT(O_DICT));
    if (!fresh) return;
    if (h) wsd_close(h);
    h = fresh;
    if (*dict_file) {
        b = sdm_read_file(dict_file, &n);
        if (!b || wsp_load_user_dictionary(h->e, (unsigned char *)b, (unsigned long)n))
            fprintf(stderr, "sd_winspeech: %s is not a WinSpeech dictionary\n", dict_file);
        free(b);
    }
    if (*font_file) {
        b = sdm_read_file(font_file, &n);
        if (!b || wsp_load_voice(h->e, (unsigned char *)b, (unsigned long)n))
            fprintf(stderr, "sd_winspeech: %s is not a WinSpeech voice font\n", font_file);
        free(b);
    }
}
int sdm_speak(const char *text, const SdmParams *p, const int *offs, const int *ids, int n)
{
    long flags = (OPT(O_PUNCT) ? 0 : WSP_FLAG_QUIET_PUNCT) | (OPT(O_DIGITS) ? WSP_FLAG_DIGITS : 0)
               | (OPT(O_CAPS) ? WSP_FLAG_SPELL_CAPS : 0) | (OPT(O_VOWELS) ? 0 : WSP_FLAG_NO_USER_DICT);
    return wsd_speak_marked(h, text, flags, scale(p->rate), scale(p->pitch), p->volume,
                            sdm_out, NULL, offs, ids, n);
}
void sdm_abort(void) { if (h) wsd_abort(h); }
