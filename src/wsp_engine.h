/* wsp_engine.h - engine state shared by the WinSpeech modules (private). */
#ifndef WSP_ENGINE_H
#define WSP_ENGINE_H

#include "wsp.h"
#include "wsp_internal.h"

#define WSP_MAIN_MAX   0x4524   /* main dictionary capacity (entries)      */
#define WSP_USER_MAX   0xfa0    /* user dictionary capacity (entries)      */
#define WSP_NUNITS     523      /* units in a voice font                   */
#define WSP_VHDR       0x8b0    /* voice font header size                  */

/* Text normalisation work area, sized well above the original's limits. */
#define WSP_TEXTBUF    16384

typedef struct {
    long count;                  /* entries + 1, or 0 when empty            */
    long *wofs, *pofs;           /* word / phoneme offsets (count + 1)      */
    unsigned char *words, *phon; /* concatenated words (ASCII) / phonemes   */
} wsp_dict;

struct wsp_engine {
    wsp_dict main_dict;
    wsp_dict user_dict;

    /* voice */
    unsigned char hdr[WSP_VHDR];
    unsigned char *vdata;
    long vsize;
    long rate_hi, rate_lo;       /* pitch range ends                        */
    long p_unit;                 /* sample count before an extra pause      */
    long p_buf;                  /* per-unit buffer allowance               */
    long p_pause;                /* base inter-word pause                   */
    long per_a, per_b;           /* pitch period search: centre, half-width */
    long voice_rate;

    /* settings */
    int tempo;                   /* 0..255                                  */
    unsigned int tempo_mode;     /* pitch-period drop/duplicate mode        */
    int pitch;                   /* 0..255                                  */
    long cur_rate_hi, cur_rate_lo;
    long play_rate;

    /* per-call scratch */
    unsigned char word[2 + 72];  /* word[0] is the byte before the word    */
    unsigned char text[WSP_TEXTBUF];
};

int  wsp_isalpha(int c);
long wsp_normalize(const wsp_engine *e, const unsigned char *t, unsigned char *o,
                   unsigned int flags, int *sentence, long *map, int *complete);

#endif
