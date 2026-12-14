/*
 * wspdll.c - flat C interface of the WinSpeech engine for use as a DLL (or
 * shared library) from other languages, e.g. Python ctypes in the NVDA
 * add-on.
 *
 * All functions use the C calling convention (__cdecl) and only plain C
 * types, so the same Python code works with the 32-bit and the 64-bit DLL.
 *
 * What this layer adds to the engine:
 *  - Long text is spoken in pieces.  The original Text2Buf drops everything
 *    beyond ~2400 normalised characters or 600 units, so text is split at
 *    sentence ends (and, if a sentence is still too long, at commas or
 *    spaces) and each piece is one engine call.
 *  - Pitch.  The original engine renders pitch by changing the *playback*
 *    sample rate (about 9.6 to 12.3 kHz).  Since a screen reader plays
 *    through one fixed-rate stream, the audio is resampled to WSD_OUT_RATE,
 *    which reproduces exactly that effect, including mid-utterance changes.
 *  - Volume scaling and conversion to 16-bit signed samples.
 *  - Position markers (screen reader indexing): reported exactly between
 *    the samples before and after the word they precede.  Markers never
 *    change the audio.
 *  - Abort from another thread.
 */
#include <stdlib.h>
#include <string.h>
#include "wsp.h"

#ifdef _WIN32
#define WSD_API __declspec(dllexport)
#else
#define WSD_API __attribute__((visibility("default")))
#endif

#define WSD_VERSION  0x0100
#define WSD_OUT_RATE 22050L

/* flags for wsd_speak_marked: the low 16 bits are engine flags (WSP_FLAG_*) */
#define WSD_TRIM_END 0x10000L   /* drop trailing silence of the last piece */

/* receives 16-bit signed mono samples at WSD_OUT_RATE (count > 0, mark = -1),
 * or a position marker (count = 0, mark = value of the marker).
 * Return nonzero to stop. */
typedef int (*WsdAudioCallback)(void *user, const short *samples, int count, int mark);

typedef struct {
    wsp_engine *e;
    int user_dict;
    volatile int abort;
} WsdHandle;

WSD_API int wsd_version(void) { return WSD_VERSION; }
WSD_API long wsd_output_rate(void) { return WSD_OUT_RATE; }

WSD_API WsdHandle *wsd_open(int user_dict)
{
    WsdHandle *h = (WsdHandle *)calloc(1, sizeof *h);
    if (!h) return NULL;
    h->e = user_dict ? wsp_create() : wsp_create_bare();
    if (!h->e) { free(h); return NULL; }
    h->user_dict = user_dict != 0;
    return h;
}

WSD_API void wsd_close(WsdHandle *h)
{
    if (!h) return;
    wsp_destroy(h->e);
    free(h);
}

/* load (on != 0) or unload the built-in GENERAL user dictionary */
WSD_API int wsd_set_user_dictionary(WsdHandle *h, int on)
{
    int r;
    if (!h) return WSP_ERR_ARG;
    on = on != 0;
    if (on == h->user_dict) return 0;
    r = on ? wsp_load_default_user_dictionary(h->e) : wsp_load_user_dictionary(h->e, NULL, 0);
    if (r == 0) h->user_dict = on;
    return r;
}

/* playback rate the original engine uses for a pitch (0..255) */
WSD_API long wsd_play_rate(WsdHandle *h, int pitch)
{
    if (!h) return 0;
    wsp_set_pitch(h->e, pitch);
    return wsp_get_sample_rate(h->e);
}

WSD_API void wsd_abort(WsdHandle *h)
{
    if (h) h->abort = 1;
}

/* words in a phoneme dump, for diagnostics */
WSD_API int wsd_word_to_phonemes(WsdHandle *h, char *word, unsigned char *out)
{
    if (!h) return WSP_ERR_ARG;
    return wsp_word_to_phonemes(h->e, word, out);
}

/* ------------------------------------------------------------------------ */

typedef struct {
    WsdHandle *h;
    WsdAudioCallback cb;
    void *user;
    int volume;                 /* 0..100 */
    int stopped;
    long step;                  /* input samples per output sample, 16.16 */
    long acc;                   /* position from `prev`, 16.16 */
    int prev;                   /* last input sample, -128..127 */
    short buf[4096];
    int nbuf;
} Out;

static int flush(Out *o)
{
    if (o->nbuf > 0) {
        if (o->h->abort || o->cb(o->user, o->buf, o->nbuf, -1)) o->stopped = 1;
        o->nbuf = 0;
    }
    return o->stopped;
}

/* resample 8-bit unsigned PCM (linear interpolation) and pass it on.
 * Positions are 16.16 fixed point in a `long`, which may be 32 bits wide
 * (Windows), so the input is taken in blocks of at most 16384 samples. */
static int put_pcm(Out *o, const unsigned char *x, long n)
{
    long i, f, v, d, y0, blk;
    while (n > 0 && !o->stopped) {
        blk = n > 16384L ? 16384L : n;
        /* y(0) = prev, y(k) = x[k-1] */
        while ((o->acc >> 16) + 1 <= blk) {
            i = o->acc >> 16;
            f = o->acc & 0xffffL;
            y0 = i == 0 ? o->prev : (long)x[i - 1] - 128;
            d = ((long)x[i] - 128) - y0;
            v = y0 * 65536L + d * f;                    /* +-8.4e6 */
            v = ((v + 128L * 65536L) >> 8) - 32768L;    /* 16-bit, no signed shift */
            v = v < 0 ? -(-v * o->volume / 100) : v * o->volume / 100;   /* portable rounding */
            o->buf[o->nbuf++] = (short)v;
            if (o->nbuf == (int)(sizeof o->buf / sizeof o->buf[0]) && flush(o)) return 1;
            o->acc += o->step;
        }
        o->acc -= blk * 65536L;
        o->prev = (int)x[blk - 1] - 128;
        x += blk;
        n -= blk;
    }
    return o->stopped;
}

static int put_mark(Out *o, int value)
{
    if (flush(o)) return 1;
    if (o->h->abort || o->cb(o->user, NULL, 0, value)) o->stopped = 1;
    return o->stopped;
}

static int is_space(int c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v';
}

/* length of the first sentence in t[0..n): through the sentence-ending
 * punctuation (. ! ? ;) and any closing quotes/brackets, when followed by
 * white space; a line break also ends a sentence.  A '.' that belongs to a
 * dictionary abbreviation ("Dr.", "a.m.") does not. */
static long sentence_len(WsdHandle *h, const char *t, long n)
{
    long i, j;
    for (i = 0; i < n; i++) {
        int c = (unsigned char)t[i];
        if (c == '\n' || c == '\r') return i + 1;
        if (c == '.' || c == '!' || c == '?' || c == ';') {
            j = i + 1;
            while (j < n && (t[j] == '"' || t[j] == '\'' || t[j] == ')' || t[j] == ']')) j++;
            if (j < n && !is_space((unsigned char)t[j])) continue;
            if (c == '.' && wsp_in_dictionary(h->e, t, i)) continue;
            return j;
        }
    }
    return n;
}

/* where to split an over-long piece t[0..n): after the last , : ; or -
 * before the middle, else at the last space before the middle, else in the
 * middle */
static long split_point(const char *t, long n)
{
    long mid = n / 2, i;
    for (i = mid; i > n / 8; i--)
        if ((t[i - 1] == ',' || t[i - 1] == ':' || t[i - 1] == ';' || t[i - 1] == '-') && is_space((unsigned char)t[i]))
            return i;
    for (i = mid; i > 0; i--)
        if (is_space((unsigned char)t[i])) return i;
    return mid > 0 ? mid : 1;
}

typedef struct {
    const int *offs, *vals;
    int n, next;                /* next marker to report */
} Marks;

/* speak t[a..b) (markers with offsets in [a, b), or >= a when `last`) */
static int speak_piece(Out *o, const char *text, long a, long b, unsigned int flags,
                       int trim, int last, Marks *mk)
{
    char *piece;
    unsigned char *pcm = NULL;
    long *moffs = NULL, *mpos = NULL, n, i;
    int nm = 0, first = mk->next, complete = 1, k;

    if (o->stopped || o->h->abort) return 1;
    while (first + nm < mk->n && (last || mk->offs[first + nm] < b)) nm++;
    piece = (char *)malloc((size_t)(b - a) + 1);
    if (nm > 0) {
        moffs = (long *)malloc((size_t)nm * sizeof(long));
        mpos = (long *)malloc((size_t)nm * sizeof(long));
    }
    if (!piece || (nm > 0 && (!moffs || !mpos))) {
        free(piece); free(moffs); free(mpos);
        return WSP_ERR_NOMEM;
    }
    memcpy(piece, text + a, (size_t)(b - a));
    piece[b - a] = 0;
    for (k = 0; k < nm; k++) {
        long off = mk->offs[first + k] - a;
        moffs[k] = off < 0 ? 0 : off;
    }
    n = wsp_text_to_pcm_marked(o->h->e, piece, flags, &pcm, NULL, moffs, mpos, nm, &complete);
    if (n >= 0 && !complete && b - a > 1) {
        /* too long for one engine call: split and speak the halves */
        long s = a + split_point(piece, b - a);
        wsp_free(pcm);
        free(piece); free(moffs); free(mpos);
        if (speak_piece(o, text, a, s, flags, 0, 0, mk)) return 1;
        return speak_piece(o, text, s, b, flags, trim, last, mk);
    }
    free(piece);
    free(moffs);
    if (n < 0) { free(mpos); return (int)n; }
    if (trim) {
        while (n > 0 && pcm[n - 1] == 0x80) n--;
        for (k = 0; k < nm; k++) if (mpos[k] > n) mpos[k] = n;
    }
    /* audio, split at the markers */
    i = 0;
    for (k = 0; k <= nm && !o->stopped; k++) {
        long upto = k < nm ? mpos[k] : n;
        if (upto < i) upto = i;
        if (upto > i && put_pcm(o, pcm + i, upto - i)) break;
        i = upto;
        if (k < nm) {
            mk->next = first + k + 1;
            if (put_mark(o, mk->vals[first + k])) break;
        }
    }
    mk->next = first + nm;
    if (!o->stopped) flush(o);
    wsp_free(pcm);
    free(mpos);
    return o->stopped;
}

/*
 * Speak text; blocks until done, aborted (wsd_abort from another thread) or
 * stopped by the callback.  Returns 0, or a negative WSP_ERR_* code.
 *   flags   engine flags (WSP_FLAG_*) | WSD_TRIM_END
 *   tempo   speed 0..255     pitch 0..255     volume 0..100
 *   markers mark_vals[i] is reported where the word at or after byte offset
 *           mark_offs[i] of the text begins (offsets ascending); markers at
 *           or past the end are reported after the last sample.
 */
WSD_API int wsd_speak_marked(WsdHandle *h, const char *text, long flags, int tempo, int pitch,
                             int volume, WsdAudioCallback cb, void *user,
                             const int *mark_offs, const int *mark_vals, int nmarks)
{
    Out *o;
    Marks mk;
    long len, a, b;
    int rc = 0;

    if (!h || !text || !cb || nmarks < 0) return WSP_ERR_ARG;
    h->abort = 0;
    o = (Out *)calloc(1, sizeof *o);
    if (!o) return WSP_ERR_NOMEM;
    o->h = h;
    o->cb = cb;
    o->user = user;
    o->volume = volume < 0 ? 0 : volume > 100 ? 100 : volume;
    o->step = wsd_play_rate(h, pitch) * 65536L / WSD_OUT_RATE;
    o->acc = 65536L;
    wsp_set_tempo(h->e, tempo);
    mk.offs = mark_offs;
    mk.vals = mark_vals;
    mk.n = (mark_offs && mark_vals) ? nmarks : 0;
    mk.next = 0;

    len = (long)strlen(text);
    for (a = 0; a < len && rc == 0; a = b) {
        b = a + sentence_len(h, text + a, len - a);
        /* keep trailing white space with this piece */
        while (b < len && is_space((unsigned char)text[b])) b++;
        rc = speak_piece(o, text, a, b, (unsigned int)(flags & 0xffff),
                         (flags & WSD_TRIM_END) && b >= len, b >= len, &mk);
    }
    if (rc > 0) rc = 0;   /* stopped */
    /* markers never reached (empty text, or past the end) */
    if (!o->stopped && !h->abort && rc == 0)
        while (mk.next < mk.n && !o->stopped) put_mark(o, mk.vals[mk.next++]);
    free(o);
    return rc;
}

WSD_API int wsd_speak(WsdHandle *h, const char *text, long flags, int tempo, int pitch,
                      int volume, WsdAudioCallback cb, void *user)
{
    return wsd_speak_marked(h, text, flags, tempo, pitch, volume, cb, user, NULL, NULL, 0);
}
