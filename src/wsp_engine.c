/*
 * wsp_engine.c - dictionaries, pronunciation, unit selection and waveform
 * synthesis of the WinSpeech 3.0N engine, plus the public API.
 */
#include <stdlib.h>
#include <string.h>
#include "wsp_engine.h"
#include "wsp_data.h"

/* ------------------------------------------------------------------------ */
/* Dictionaries                                                              */

static void dict_free(wsp_dict *d)
{
    free(d->wofs); free(d->pofs); free(d->words); free(d->phon);
    d->wofs = d->pofs = 0;
    d->words = d->phon = 0;
    d->count = 0;
}

/* Parse the entry stream shared by the main dictionary resource and .WSD
 * files: letters stored as (c - 0x40), 0x80 separates word and phonemes,
 * 0 ends an entry.  Entry indices start at 1. */
static int dict_parse(wsp_dict *d, const unsigned char *p, unsigned long n, long max)
{
    long idx = 1, cnt = 1, k = 0;
    int in_phon = 0;
    unsigned long i;

    dict_free(d);
    d->wofs = (long *)calloc((size_t)max + 2, sizeof(long));
    d->pofs = (long *)calloc((size_t)max + 2, sizeof(long));
    d->words = (unsigned char *)malloc(n + 1);
    d->phon = (unsigned char *)malloc(n + 1);
    if (!d->wofs || !d->pofs || !d->words || !d->phon) { dict_free(d); return WSP_ERR_NOMEM; }

    for (i = 0; i < n; i++) {
        unsigned char c;
        if (cnt + 1 >= max) break;
        c = p[i];
        if (c == 0x80) {
            d->wofs[idx + 1] = d->wofs[idx] + k;
            in_phon = 1; k = 0;
        } else if (c == 0) {
            d->pofs[idx + 1] = d->pofs[idx] + k;
            in_phon = 0; idx++; k = 0;
            cnt++;
        } else if (!in_phon) {
            d->words[d->wofs[idx] + k++] = (unsigned char)((c + 0x40) & 0xff);
        } else {
            d->phon[d->pofs[idx] + k++] = c;
        }
    }
    d->count = cnt == 1 ? 0 : cnt;
    return WSP_OK;
}

/* C-locale _stricmp */
static int stricmp_c(const unsigned char *a, const unsigned char *b)
{
    int x, y;
    for (;;) {
        x = *a++; y = *b++;
        if (x != y) {
            if (x >= 'A' && x <= 'Z') x += 0x20;
            if (y >= 'A' && y <= 'Z') y += 0x20;
            if (x != y) return x < y ? -1 : 1;
        }
        if (x == 0) return 0;
    }
}

/* Binary search as done by the original (power-of-two probing). */
static long dict_find(const wsp_dict *d, const unsigned char *key, long start)
{
    long i = start, step = start;
    int c;
    unsigned char tmp[512];

    for (;;) {
        if (i >= d->count) {
            c = 1;
        } else {
            long n = d->wofs[i + 1] - d->wofs[i], k;
            if (n < 0) n = 0;
            if (n > 511) n = 511;
            for (k = 0; k < n; k++) tmp[k] = d->words[d->wofs[i] + k];
            tmp[n] = 0;
            c = stricmp_c(tmp, key);
        }
        if (c == 0 || step == 1) break;
        step /= 2;
        if (c < 0) i += step; else i -= step;
    }
    return c == 0 ? i : -1;
}

static long main_find(const wsp_engine *e, const unsigned char *w)
{
    return dict_find(&e->main_dict, w, 0x4000);
}

static long user_find(const wsp_engine *e, const unsigned char *w)
{
    return dict_find(&e->user_dict, w, 0x800);
}

long wsp_user_dictionary_find(const wsp_engine *e, const char *word)
{
    if (!e || !word) return -1;
    return user_find(e, (const unsigned char *)word);
}

/* Is the '.'-containing token around text[pos] a dictionary word
 * (abbreviation)?  Original bInDictionary. */
int wsp_in_dictionary(const wsp_engine *e, const char *text, long pos)
{
    const unsigned char *t = (const unsigned char *)text;
    unsigned char buf[512];
    long s = pos, f = pos, n;

    if (s >= 0) {
        while (wsp_isalpha(t[s]) || t[s] == '.') {
            if (--s < 0) break;
        }
    }
    s++;
    while (wsp_isalpha(t[f]) || t[f] == '.') f++;
    n = (f - s) & 0xffff;
    if (n > 511) n = 511;
    memset(buf, 0, sizeof buf);
    strncpy((char *)buf, (const char *)t + s, (size_t)n);
    buf[(f - s) & 511] = 0;
    if (user_find(e, buf) > 0) return 1;
    return main_find(e, buf) > 0;
}

/* ------------------------------------------------------------------------ */
/* Word to phonemes                                                          */

/* phoneme strings for spelled letters */
static const char *const letter_names[26] = {
    "\x86", "\x16\x8d", "\x20\x8d", "\x18\x8d", "\x8d", "\x82\x1a", "\x1d\x8d",
    "\x86\x17", "\x8a", "\x1d\x86", "\x1e\x86", "\x81\x11", "\x81\x13", "\x81\x14",
    "\x8b", "\x1f\x8d", "\x1e\x27\x87", "\x89\x12", "\x81\x20", "\x22\x8d",
    "\x27\x87", "\x24\x8d", "\x18\x8f\x16\x11\x07", "\x81\x1e\x20", "\x25\x8a",
    "\x28\x8d"
};
static const char prime_name[] = "\x1f\x12\x8a\x13";   /* trailing apostrophe */

/* Phonemes used when spelling character c (after the original's folding of
 * c > 'Z' by -0x20).  The original indexes a pointer table with c; for
 * non-letters most slots hold invalid pointers (the DLL faults, so nothing
 * sensible can be reproduced and the character is skipped), but three
 * slots point at constant bytes, which are reproduced here. */
static const char *letter_name(int c)
{
    if (c >= 'A' && c <= 'Z') return letter_names[c - 'A'];
    if (c == 0x1a) return "\x83\x3d\x58\xdd\x03\x10";
    if (c == 0x1d) return "\xe8\x6b\x01";
    if (c == 0x5b) return prime_name;
    return 0;
}

#define WSP_MAXPHON 480   /* longest dictionary pronunciation accepted */

static long copy_entry(const wsp_dict *d, long i, unsigned char *out)
{
    long n = d->pofs[i + 1] - d->pofs[i], k;
    if (n > WSP_MAXPHON) n = WSP_MAXPHON;
    for (k = 0; k < n; k++) out[k] = d->phon[d->pofs[i] + k];
    out[n > 0 ? n : 0] = 0;
    return n;
}

static int is_sibilant(int c)
{
    switch (c) {
    case 0x28: case 0x20: case 0x17: case 0x19: case 0x1c:
    case 0x1d: case 0x21: case 0x23: case 0x26: case 0x29:
        return 1;
    }
    return 0;
}

static int is_vowel_letter(int c)
{
    switch (c) {
    case 'A': case 'E': case 'I': case 'O': case 'U': case 'Y':
    case 'a': case 'e': case 'i': case 'o': case 'u': case 'y':
        return 1;
    }
    return 0;
}

/* last phoneme of an entry (0 for an empty entry) */
#define LAST(p, n) ((n) > 0 ? (p)[(n) - 1] : 0)

/* Look up word in the main dictionary, trying inflected forms. */
static int main_lookup_inflected(wsp_engine *e, unsigned char *w, unsigned char *out)
{
    const wsp_dict *d = &e->main_dict;
    long len = (long)strlen((const char *)w), n, i;
    unsigned char c1, c2, c3;

    if ((i = main_find(e, w)) > 0) { copy_entry(d, i, out); return 1; }

    if (len > 3 && (w[len - 1] == 'S' || w[len - 1] == 's')) {
        c1 = w[len - 1]; w[len - 1] = 0;
        if ((i = main_find(e, w)) > 0) {
            n = copy_entry(d, i, out);
            if (is_sibilant(LAST(out, n))) out[n++] = 0x0c;
            out[n] = 0x20; out[n + 1] = 0;
            w[len - 1] = c1;
            return 1;
        }
        if (len > 4 && (w[len - 2] == 'E' || w[len - 2] == 'e' || w[len - 2] == '\'')) {
            c2 = w[len - 2]; w[len - 2] = 0;
            if ((i = main_find(e, w)) > 0) {
                n = copy_entry(d, i, out);
                if (is_sibilant(LAST(out, n))) out[n++] = 0x0c;
                out[n] = (c2 == 'e' || c2 == 'E') ? 0x28 : 0x20;
                out[n + 1] = 0;
                w[len - 2] = c2; w[len - 1] = c1;
                return 1;
            }
            if (len > 5 && (w[len - 3] == 'I' || w[len - 3] == 'i')) {
                c3 = w[len - 3]; w[len - 3] = 'y';
                if ((i = main_find(e, w)) > 0) {
                    n = copy_entry(d, i, out);
                    out[n] = 0x28; out[n + 1] = 0;
                    w[len - 3] = c3; w[len - 2] = c2; w[len - 1] = c1;
                    return 1;
                }
                w[len - 3] = c3;
            }
            w[len - 2] = c2;
        }
        w[len - 1] = c1;
        return 0;
    }

    if (len > 3 && (w[len - 1] == 'd' || w[len - 1] == 'D') &&
        (w[len - 2] == 'e' || w[len - 2] == 'E')) {
        c1 = w[len - 1]; w[len - 1] = 0;
        if ((i = main_find(e, w)) > 0) {
            n = copy_entry(d, i, out);
            if (LAST(out, n) == 0x18 || LAST(out, n) == 0x22) out[n++] = 0x0c;
            out[n] = 0x18; out[n + 1] = 0;
            w[len - 1] = c1;
            return 1;
        }
        c2 = w[len - 2]; w[len - 2] = 0;
        if ((i = main_find(e, w)) > 0) {
            n = copy_entry(d, i, out);
            if (LAST(out, n) == 0x18 || LAST(out, n) == 0x22) out[n++] = 0x0c;
            out[n] = 0x18; out[n + 1] = 0;
            w[len - 2] = c2; w[len - 1] = c1;
            return 1;
        }
        if (len > 4 && (w[len - 3] == 'I' || w[len - 3] == 'i')) {
            c3 = w[len - 3]; w[len - 3] = 'y';
            if ((i = main_find(e, w)) > 0) {
                n = copy_entry(d, i, out);
                out[n] = 0x18; out[n + 1] = 0;
                w[len - 3] = c3; w[len - 2] = c2; w[len - 1] = c1;
                return 1;
            }
            /* as in the original, the 'y' is left in place */
        }
        w[len - 2] = c2; w[len - 1] = c1;
        return 0;
    }

    if (len > 3 && (w[len - 1] == 'y' || w[len - 1] == 'Y') &&
        (w[len - 2] == 'l' || w[len - 2] == 'L')) {
        c1 = w[len - 1]; c2 = w[len - 2]; w[len - 2] = 0;
        if ((i = main_find(e, w)) > 0) {
            n = copy_entry(d, i, out);
            if (LAST(out, n) != 0x11) out[n++] = 0x11;
            out[n] = 0x0d; out[n + 1] = 0;
            w[len - 2] = c2; w[len - 1] = c1;
            return 1;
        }
        if (len > 4 && (w[len - 3] == 'I' || w[len - 3] == 'i')) {
            c3 = w[len - 3]; w[len - 3] = 'y';
            if ((i = main_find(e, w)) > 0) {
                n = copy_entry(d, i, out);
                out[n++] = 0x11;
                out[n] = 0x0d; out[n + 1] = 0;
                w[len - 3] = c3; w[len - 2] = c2; w[len - 1] = c1;
                return 1;
            }
            /* 'y' left in place, as in the original */
        }
        w[len - 2] = c2; w[len - 1] = c1;
        return 0;
    }

    if (len > 4 && (w[len - 1] == 'g' || w[len - 1] == 'G') &&
        (w[len - 2] == 'n' || w[len - 2] == 'N') &&
        (w[len - 3] == 'i' || w[len - 3] == 'I')) {
        c1 = w[len - 1]; c2 = w[len - 2]; c3 = w[len - 3];
        w[len - 3] = 0;
        if ((i = main_find(e, w)) <= 0) {
            w[len - 3] = 'e'; w[len - 2] = 0;
            i = main_find(e, w);
        }
        if (i > 0) {
            n = copy_entry(d, i, out);
            out[n] = 0x0c; out[n + 1] = 0x15; out[n + 2] = 0;
        }
        w[len - 3] = c3; w[len - 2] = c2; w[len - 1] = c1;
        return i > 0;
    }
    return 0;
}

/* Pronounce one word (original routine at 0x10002ba0). `w` must be preceded
 * by one addressable byte (read by a context rule) and may be modified. */
static void word_to_phonemes(wsp_engine *e, unsigned char *w, unsigned char *out,
                             unsigned int flags)
{
    long i, k;

    if (w[0] == '_') {
        k = 0;
        do out[k++] = 0x3f; while (w[k] == '_');
        out[k] = 0;
        return;
    }
    if (!(flags & 0x100)) {
        int spell = 1;
        if (e->user_dict.count && (i = user_find(e, w)) > 0) {
            copy_entry(&e->user_dict, i, out);
            return;
        }
        for (k = 0; w[k]; k++)
            if (is_vowel_letter(w[k])) { spell = 0; break; }
        if ((flags & 0x200) && !spell) {
            spell = 1;
            for (k = 0; w[k]; k++)
                if (!(w[k] >= 'A' && w[k] <= 'Z')) { spell = 0; break; }
        }
        if (spell) {
            out[0] = 0;
            for (k = 0; w[k]; k++) {
                int c = SX(w[k]);
                if (c == '\'') {
                    if (w[k + 1] != 0) continue;
                    strcat((char *)out, prime_name);
                } else {
                    const char *nm;
                    if (c > 'Z') c -= 0x20;
                    nm = letter_name(c);
                    if (nm) strcat((char *)out, nm);
                }
                strcat((char *)out, "?");
            }
            return;
        }
    }
    if (e->main_dict.count && main_lookup_inflected(e, w, out)) return;
    wsp_lts(w, out);
}

/* ------------------------------------------------------------------------ */
/* Phonemes to units                                                         */

static int ph_class(int c)       /* 0 vowel, 1 sonorant, 2 other consonant */
{
    c &= 0x3f;
    if (c <= 0x10) return 0;
    return c <= 0x15 ? 1 : 2;
}

/* Index of a unit code in the sorted unit table, 0 if absent. */
static unsigned int unit_index(unsigned int code)
{
    long i = 0x200, step = 0x200;
    code &= 0xffff;
    for (;;) {
        if (i <= 0x20a) {
            unsigned int t = wsp_uniph[i];
            if (code == t) return (unsigned int)i;
            if (step == 1) return 0;
            step /= 2;
            if (code > t) i += step; else i -= step;
        } else {
            if (step == 1) return 0;
            step /= 2;
            i -= step;
        }
    }
}

/* One syllable cluster to one or two unit indices. */
static long cluster_units(const unsigned char *cl, unsigned short *out)
{
    unsigned int code = 0;
    long n = 0, half = 0;
    int c;

    if (cl[0] == 0) return 0;
    while ((c = cl[n] & 0x3f) != 0) {
        int t = ph_class(c);
        if (t == 1) {
            code |= ((unsigned int)(c - 0x10) << 10) & 0xffff;
        } else if (t == 2) {
            code |= ((unsigned int)(c - 0x15) << 5) & 0xffff;
        } else {
            code |= (unsigned int)c;
            if (half == 0) {
                out[0] = (unsigned short)unit_index(code);
                code = 0x8000;
                half++;
                continue;           /* the vowel also starts the second half */
            }
        }
        n++;
    }
    out[half] = (unsigned short)unit_index(code);
    return half + 1;
}

/* Phoneme string to unit list; stressed units get bit 15. */
static long phonemes_to_units(const unsigned char *ph, unsigned short *out)
{
    unsigned char cl[64];
    long se[41];                 /* start[0..19] followed by end[0..19] */
    long nst = 0, pos = 0, len = 0, nu = 0, i, j;
    int prev = 0, c, nx, stressed;

    memset(se, 0, sizeof se);
    cl[0] = 0;
    c = ph[0];
    while (c) {
        if (prev == 0) {
            prev = ph[pos++];
            cl[len++] = (unsigned char)prev;
            if ((prev & 0x3f) == 0x3f) {
                out[nu++] = (unsigned short)unit_index(0x8021);
                goto reset;
            }
            goto next;
        }
        nx = ph[pos + 1];
        if (ph_class(prev) == 1 && prev != 0x15 && ph_class(c) == 0) goto join;
        if (ph_class(prev) == 2 && ph_class(c) == 0) goto join;
        if (ph_class(prev) == 0 && ph_class(c) == 1) {
            if (nx == 0 || ph_class(nx) != 0) goto join;
        }
        goto split;
join:
        if ((c & 0x3f) != 0x3f) {
            cl[len++] = (unsigned char)c;
            prev = c;
            pos++;
            goto next;
        }
split:
        cl[len] = 0;
        stressed = 0;
        for (i = 0; i < len; i++) if (cl[i] & 0x80) stressed = 1;
        if (stressed) se[nst] = nu;
        nu += cluster_units(cl, out + nu);
        if (stressed) {
            se[20 + nst] = nu;
            if (nst < 20) nst++;
        }
reset:
        len = 0; prev = 0; cl[0] = 0;
next:
        c = ph[pos];
    }
    cl[len] = 0;
    stressed = 0;
    for (i = 0; i < len; i++) if (cl[i] & 0x80) stressed = 1;
    if (stressed) se[nst] = nu;
    nu += cluster_units(cl, out + nu);
    if (stressed) {
        se[20 + nst] = nu;
        if (nst < 20) nst++;
    }
    for (i = 0; i < nst; i++)
        for (j = se[i] + 1; j < se[20 + i]; j++) out[j] |= 0x8000;
    return nu;
}

/* ------------------------------------------------------------------------ */
/* Waveform synthesis                                                        */

/* Offset of the lowest sample in [a-b, a+b] after p (first minimum). */
static long period_fwd(const unsigned char *p, long a, long b)
{
    long i = a - b, best = i;
    unsigned char m = p[i];
    for (i++; i <= a + b; i++)
        if (p[i] < m) { m = p[i]; best = i; }
    return best;
}

/* Distance back from p to the lowest sample in [p-(a+b), p-(a-b)]. */
static long period_back(const unsigned char *p, long a, long b)
{
    long d = a + b, best = d;
    unsigned char m = *(p - d);
    for (d--; d >= a - b; d--)
        if (*(p - d) < m) { m = *(p - d); best = d; }
    return best;
}

/* Copy one unit, dropping or duplicating pitch periods to change tempo.
 * mode: bit 15 set -> duplicate one of every n periods, else drop one of
 * every n+1 periods (n = mode & 0x7fff; 0 = plain copy). */
static long synth_unit(const unsigned char *src, long len, unsigned char *dst,
                       int trim, unsigned int mode, long a, long b)
{
    long n = (long)(mode & 0x7fff), si, di, q, k, cnt;
    int hi = (mode & 0x8000) != 0;

    if (n == 0) {
        memcpy(dst, src, (size_t)len);
        return len;
    }
    if (trim) {
        long want = hi ? n : n + 1, e = len;
        si = len;
        for (cnt = 0; cnt < want; ) {
            if (e < a + b) { e = -1; break; }
            cnt++;
            e -= period_back(src + e, a, b);
        }
        if (e >= 0) si = e;
        memcpy(dst, src, (size_t)si);
        di = si;
    } else {
        si = 0; di = 0;
    }
    if (hi) {
        for (;;) {
            q = (b + si + a >= len) ? len - si : period_fwd(src + si, a, b);
            memcpy(dst + di, src + si, (size_t)q);
            di += q; si += q;
            if (si >= len) return di;
            memcpy(dst + di, src + si - q, (size_t)q);
            di += q;
            for (k = 0; k < n - 1; k++) {
                q = (b + si + a >= len) ? len - si : period_fwd(src + si, a, b);
                memcpy(dst + di, src + si, (size_t)q);
                di += q; si += q;
                if (si >= len) return di;
            }
        }
    } else {
        for (;;) {
            if (b + si + a >= len) return di;
            si += period_fwd(src + si, a, b);
            for (k = 0; k < n; k++) {
                q = (b + si + a >= len) ? len - si : period_fwd(src + si, a, b);
                memcpy(dst + di, src + si, (size_t)q);
                si += q; di += q;
                if (si >= len) return di;
            }
        }
    }
}

/* Shorten buf[0..n) in place by deleting one sample after every k, k
 * growing by `step` every third deletion.  Returns the (negative) change. */
static long squeeze(unsigned char *buf, long n, long k, long step)
{
    long shift = 0, s = 0, cnt = 0, j;
    if (k < n) {
        do {
            for (j = 0; j < k; j++) buf[s + j + shift] = buf[s + j];
            shift--;
            s = k + s + 1;
            if (++cnt >= 3) { cnt = 0; k += step; }
        } while (k + s < n);
    }
    for (; s < n; s++) buf[s + shift] = buf[s];
    return shift;
}

/* Next tempo step faster (used for unstressed units). */
static unsigned int faster(unsigned int m)
{
    switch (m & 0xffff) {
    case 0: return 3;
    case 1: return 1;
    case 2: return 1;
    case 3: return 2;
    case 0x8001: return 0x8002;
    case 0x8002: return 0x8003;
    case 0x8003: return 0;
    }
    return m & 0xffff;
}

static long voice_ofs(const wsp_engine *e, unsigned int idx)
{
    const unsigned char *p = e->hdr + 4 * idx;
    return (long)((unsigned long)p[0] | ((unsigned long)p[1] << 8) |
                  ((unsigned long)p[2] << 16) | ((unsigned long)p[3] << 24));
}

static void update_play_rate(wsp_engine *e)
{
    long r = ((e->cur_rate_hi - e->cur_rate_lo) * e->pitch / 255 + e->cur_rate_lo) / 100;
    r *= 100;
    if (r == 8600) r = 8500;
    if (r == 8700) r = 8800;
    if (r == 11400) r = 11300;
    e->play_rate = r;
}

static void after_synthesis(wsp_engine *e)
{
    e->cur_rate_hi = e->rate_hi;
    e->cur_rate_lo = e->rate_lo;
    update_play_rate(e);
}

/* ------------------------------------------------------------------------ */
/* Public API                                                                */

void wsp_free(void *p)
{
    free(p);
}

long wsp_text_to_pcm(wsp_engine *e, const char *text, unsigned int flags,
                     unsigned char **pcm, int *sentence)
{
    return wsp_text_to_pcm_marked(e, text, flags, pcm, sentence, 0, 0, 0, 0);
}

long wsp_text_to_pcm_marked(wsp_engine *e, const char *text, unsigned int flags,
                            unsigned char **pcm, int *sentence,
                            const long *marks, long *mark_pos, int nmarks, int *complete)
{
    unsigned short *units;
    long *tok_start = 0, *tok_unit = 0, *map = 0, *unit_target = 0;
    unsigned char phon[512];
    unsigned char *tok, *next, *buf;
    long nunits = 0, ntok = 0, pause, size, out = 0, acc = 0, i, len;
    int punct, norm_done, all_done = 1, m;

    if (!e || !text || !pcm) return WSP_ERR_ARG;
    *pcm = 0;
    if (!e->vdata || nmarks < 0 || (nmarks > 0 && (!marks || !mark_pos))) return WSP_ERR_ARG;
    len = (long)strlen(text);
    units = (unsigned short *)malloc(2048 * sizeof(unsigned short));
    if (nmarks > 0) {
        map = (long *)malloc(((size_t)len + 1) * sizeof(long));
        tok_start = (long *)malloc(2048 * sizeof(long));
        tok_unit = (long *)malloc(2048 * sizeof(long));
        unit_target = (long *)malloc((size_t)nmarks * sizeof(long));
    }
    if (!units || (nmarks > 0 && (!map || !tok_start || !tok_unit || !unit_target))) {
        free(units); free(map); free(tok_start); free(tok_unit); free(unit_target);
        return WSP_ERR_NOMEM;
    }
    if (map) for (i = 0; i <= len; i++) map[i] = -1;

    wsp_normalize(e, (const unsigned char *)text, e->text, flags & 3, &punct, map, &norm_done);
    if (sentence) *sentence = punct;
    if (!norm_done) all_done = 0;

    /* words -> units (0xffff marks a word boundary) */
    next = e->text;
    do {
        while (*next == ' ') next++;
        if (!*next) break;
        tok = next;
        while (*next && *next != ' ') next++;
        if (*next) *next++ = 0;

        if (tok_start) { tok_start[ntok] = (long)(tok - e->text); tok_unit[ntok] = nunits; }
        /* strncpy(word, tok, 64); word[65] = 0 -- word[64] keeps whatever
         * the previous token left there, exactly like the original */
        for (i = 0; i < 0x40 && tok[i]; i++) e->word[1 + i] = tok[i];
        for (; i < 0x40; i++) e->word[1 + i] = 0;
        e->word[1 + 0x41] = 0;
        word_to_phonemes(e, e->word + 1, phon, flags);
        nunits += phonemes_to_units(phon, units + nunits);
        ntok++;
        units[nunits++] = 0xffff;
    } while (nunits < 600);
    while (*next == ' ') next++;
    if (*next) all_done = 0;            /* words left over: text truncated */

    /* each mark goes where the previous word's pause starts (unit index),
     * or to the end of the audio (-1) */
    for (m = 0; m < nmarks; m++) {
        long km = marks[m] < 0 ? 0 : marks[m] > len ? map[len] : map[marks[m]];
        long j;
        unit_target[m] = -1;
        for (j = 0; j < ntok; j++)
            if (tok_start[j] >= km) { unit_target[m] = j > 0 ? tok_unit[j] - 1 : 0; break; }
    }

    pause = (31 - (e->tempo >> 3)) * e->p_pause / 31;
    if (e->tempo <= 64) pause *= 2;
    if (e->tempo <= 16) pause *= 2;

    size = (e->p_buf + e->p_pause) * (nunits + 1) * 2;
    buf = (unsigned char *)calloc((size_t)size + 1, 1);
    if (!buf) {
        free(units); free(map); free(tok_start); free(tok_unit); free(unit_target);
        return WSP_ERR_NOMEM;
    }

    for (m = 0; m < nmarks; m++) mark_pos[m] = -1;
    for (i = 0; i < nunits; i++) {
        unsigned int u = units[i];
        for (m = 0; m < nmarks; m++)
            if (unit_target[m] == i && mark_pos[m] < 0) mark_pos[m] = out;
        if (u != 0xffff) {
            unsigned int idx = u & 0x7ff;
            long ofs = voice_ofs(e, idx), ulen = voice_ofs(e, idx + 1) - ofs, n;
            int plain = idx <= 0x1a9;
            if (out + 2 * ulen > size) { all_done = 0; break; }
            if (plain)
                n = synth_unit(e->vdata + ofs, ulen, buf + out, 1, 0, e->per_a, e->per_b);
            else
                n = synth_unit(e->vdata + ofs, ulen, buf + out, 0,
                               (u & 0x8000) ? e->tempo_mode : faster(e->tempo_mode),
                               e->per_a, e->per_b);
            acc += n;
            out += n;
            if (punct == WSP_SENTENCE_QUESTION && ntok > 1 && nunits - i < 7)
                out += squeeze(buf + out - n, n, nunits - i + 6, 0);
            else if (!plain && (u & 0x8000))
                out += squeeze(buf + out - n, n, 12, 1);
        } else {
            long extra = acc - e->p_unit, plen;
            if (extra < 0) extra = 0;
            plen = pause + extra / 5;
            if (out + plen > size) { all_done = 0; break; }
            memset(buf + out, 0x80, (size_t)plen);
            out += plen;
            acc = 0;
        }
    }
    for (m = 0; m < nmarks; m++) if (mark_pos[m] < 0 || mark_pos[m] > out) mark_pos[m] = out;
    if (complete) *complete = all_done;
    free(units); free(map); free(tok_start); free(tok_unit); free(unit_target);
    after_synthesis(e);
    *pcm = buf;
    return out;
}

long wsp_phonemes_to_pcm(wsp_engine *e, const unsigned char *phonemes, unsigned char **pcm)
{
    unsigned short *units;
    unsigned char *buf;
    long nunits, size, out = 0, i, n;

    if (!e || !phonemes || !pcm) return WSP_ERR_ARG;
    *pcm = 0;
    if (!e->vdata) return WSP_ERR_ARG;
    units = (unsigned short *)malloc((strlen((const char *)phonemes) * 2 + 16) * sizeof(unsigned short));
    if (!units) return WSP_ERR_NOMEM;
    nunits = phonemes_to_units(phonemes, units);
    /* the original sizes its buffer as below without checking it; allow for
     * the worst case (every period duplicated) so that we never overrun */
    size = (e->p_buf + e->p_pause) * (nunits + 10);
    for (i = 0, n = 0; i < nunits; i++) {
        unsigned int idx = units[i] & 0x7ff;
        n += 2 * (voice_ofs(e, idx + 1) - voice_ofs(e, idx));
    }
    if (n > size) size = n;
    buf = (unsigned char *)calloc((size_t)size + 1, 1);
    if (!buf) { free(units); return WSP_ERR_NOMEM; }
    for (i = 0; i < nunits; i++) {
        unsigned int u = units[i], idx = u & 0x7ff;
        long ofs = voice_ofs(e, idx), len = voice_ofs(e, idx + 1) - ofs;
        if (idx <= 0x1a9)
            n = synth_unit(e->vdata + ofs, len, buf + out, 1, 0, e->per_a, e->per_b);
        else
            n = synth_unit(e->vdata + ofs, len, buf + out, 0,
                           (u & 0x8000) ? e->tempo_mode : faster(e->tempo_mode),
                           e->per_a, e->per_b);
        out += n;
        if (u & 0x8000) out += squeeze(buf + out - n, n, 12, 1);
    }
    free(units);
    after_synthesis(e);
    *pcm = buf;
    return out;
}

int wsp_word_to_phonemes(wsp_engine *e, char *word, unsigned char *out)
{
    if (!e || !word || !out) return WSP_ERR_ARG;
    memset(e->word, 0, sizeof e->word);
    strncpy((char *)e->word + 1, word, 0x40);
    word_to_phonemes(e, e->word + 1, out, 0);
    strcpy(word, (const char *)e->word + 1);
    return (int)strlen((const char *)out);
}

void wsp_set_tempo(wsp_engine *e, int t)
{
    static const unsigned int modes[8] = { 0x8001, 0x8002, 0x8003, 0, 0, 3, 2, 1 };
    if (t < 0) t = 0;
    if (t > 255) t = 255;
    e->tempo = t;
    e->tempo_mode = modes[t >> 5];
}

int wsp_get_tempo(const wsp_engine *e) { return e->tempo; }

void wsp_set_pitch(wsp_engine *e, int p)
{
    if (p < 0) p = 0;
    if (p > 255) p = 255;
    e->pitch = p;
    update_play_rate(e);
}

int wsp_get_pitch(const wsp_engine *e) { return e->pitch; }
long wsp_get_sample_rate(const wsp_engine *e) { return e->play_rate; }
long wsp_get_voice_sample_rate(const wsp_engine *e) { return e->voice_rate; }

/* LZSS (N=4096, F=18, threshold 2), as used by the voice fonts. */
static long lzss_decode(const unsigned char *in, unsigned long n, unsigned char *out, long cap)
{
    unsigned char ring[4096 + 18];
    unsigned long ip = 0;
    unsigned int flags = 0, r = 0xfee;
    long op = 0;
    int c, i, j, k;

    memset(ring, ' ', sizeof ring);
    for (;;) {
        flags >>= 1;
        if (!(flags & 0x100)) {
            if (ip >= n) break;
            flags = in[ip++] | 0xff00u;
        }
        if (flags & 1) {
            if (ip >= n) break;
            c = in[ip++];
            if (op < cap) out[op] = (unsigned char)c;
            op++;
            ring[r++] = (unsigned char)c;
            r &= 0xfff;
        } else {
            if (ip + 1 >= n) break;
            i = in[ip++];
            j = in[ip++];
            i |= (j & 0xf0) << 4;
            j = (j & 0x0f) + 2;
            for (k = 0; k <= j; k++) {
                c = ring[(i + k) & 0xfff];
                if (op < cap) out[op] = (unsigned char)c;
                op++;
                ring[r++] = (unsigned char)c;
                r &= 0xfff;
            }
        }
    }
    return op;
}

static unsigned long rd32(const unsigned char *p)
{
    return (unsigned long)p[0] | ((unsigned long)p[1] << 8) |
           ((unsigned long)p[2] << 16) | ((unsigned long)p[3] << 24);
}

int wsp_load_voice(wsp_engine *e, const unsigned char *data, unsigned long size)
{
    unsigned char *v;
    long sr, vs;

    if (!e || !data || size < WSP_VHDR) return WSP_ERR_ARG;
    if (rd32(data + 0x830) != 0x072538ffUL) return WSP_ERR_FORMAT;
    vs = (long)rd32(data + 0x838);
    v = (unsigned char *)calloc((size_t)vs + 64, 1);
    if (!v) return WSP_ERR_NOMEM;
    lzss_decode(data + WSP_VHDR, size - WSP_VHDR, v, vs + 64);
    free(e->vdata);
    e->vdata = v;
    e->vsize = vs;
    memcpy(e->hdr, data, WSP_VHDR);
    sr = (long)rd32(data + 0x85c);
    e->voice_rate = sr;
    e->rate_hi = (sr / 1000) * 1125;
    e->rate_lo = 2 * sr - e->rate_hi;
    e->p_pause = sr * 600 / 11025;
    e->p_unit = sr * 4000 / 11025;
    e->p_buf = sr * 5200 / 11025;
    e->per_a = (long)(rd32(data + 0x860) & 0xffff);
    e->per_b = (long)(rd32(data + 0x860) >> 16);
    return WSP_OK;
}

int wsp_load_user_dictionary(wsp_engine *e, const unsigned char *data, unsigned long size)
{
    if (!e) return WSP_ERR_ARG;
    dict_free(&e->user_dict);
    if (!data || size == 0) return WSP_OK;
    if (size < 8 || data[0] != 0x0f || data[1] != 0x17) return WSP_ERR_FORMAT;
    return dict_parse(&e->user_dict, data + 8, size - 8, WSP_USER_MAX);
}

int wsp_load_default_user_dictionary(wsp_engine *e)
{
    unsigned char *d = wsp_blob_join(&wsp_dict_general);
    int r;
    if (!d) return WSP_ERR_NOMEM;
    r = wsp_load_user_dictionary(e, d, wsp_dict_general.size);
    free(d);
    return r;
}

wsp_engine *wsp_create_bare(void)
{
    wsp_engine *e = (wsp_engine *)calloc(1, sizeof(wsp_engine));
    unsigned char *dict, *voice;
    int ok;
    if (!e) return 0;
    /* the embedded data is stored in small pieces (see tools/gendata.py) */
    dict = wsp_blob_join(&wsp_dict_main);
    voice = wsp_blob_join(&wsp_voice_usenm11a);
    ok = dict && voice &&
         dict_parse(&e->main_dict, dict, wsp_dict_main.size, WSP_MAIN_MAX) == WSP_OK &&
         wsp_load_voice(e, voice, wsp_voice_usenm11a.size) == WSP_OK;
    free(dict);
    free(voice);
    if (!ok) {
        wsp_destroy(e);
        return 0;
    }
    e->cur_rate_hi = 0x3057;
    e->cur_rate_lo = 0x25cb;
    wsp_set_tempo(e, 128);
    wsp_set_pitch(e, 128);
    return e;
}

wsp_engine *wsp_create(void)
{
    wsp_engine *e = wsp_create_bare();
    if (e && wsp_load_default_user_dictionary(e) != WSP_OK) {
        wsp_destroy(e);
        return 0;
    }
    return e;
}

void wsp_destroy(wsp_engine *e)
{
    if (!e) return;
    dict_free(&e->main_dict);
    dict_free(&e->user_dict);
    free(e->vdata);
    free(e);
}

long wsp_make_wav(const unsigned char *pcm, long n, long rate, unsigned char **wav)
{
    unsigned char *w;
    unsigned long v;
    int i;
    static const unsigned char tmpl[44] = {
        'R','I','F','F',0,0,0,0,'W','A','V','E','f','m','t',' ',16,0,0,0,1,0,1,0,
        0,0,0,0,0,0,0,0,1,0,8,0,'d','a','t','a',0,0,0,0
    };
    if (!wav || n < 0) return WSP_ERR_ARG;
    w = (unsigned char *)malloc((size_t)n + 44);
    if (!w) return WSP_ERR_NOMEM;
    memcpy(w, tmpl, 44);
    for (i = 0, v = (unsigned long)n + 36; i < 4; i++, v >>= 8) w[4 + i] = (unsigned char)(v & 0xff);
    for (i = 0, v = (unsigned long)rate; i < 4; i++, v >>= 8) w[24 + i] = w[28 + i] = (unsigned char)(v & 0xff);
    for (i = 0, v = (unsigned long)n; i < 4; i++, v >>= 8) w[40 + i] = (unsigned char)(v & 0xff);
    if (n) memcpy(w + 44, pcm, (size_t)n);
    *wav = w;
    return n + 44;
}
