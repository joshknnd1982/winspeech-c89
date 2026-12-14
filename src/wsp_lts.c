/*
 * wsp_lts.c - letter-to-sound rules of the WinSpeech 3.0N engine.
 *
 * Converts an (uppercased) English word into the engine's phoneme codes when
 * the word is not found in a pronunciation dictionary, then assigns lexical
 * stress.  The rule set is a faithful transcription of WSPLIB20.DLL's rule
 * function: rules are tried in order for the current letter; the first one
 * whose match string and context conditions hold emits its phonemes and
 * advances the read position.
 *
 * Phoneme codes (low 6 bits): 1..16 vowels, 17..21 liquids/glides/nasals,
 * 22..40 obstruents/other consonants, 63 pause.  Bit 7 marks stress.
 */
#include <string.h>
#include "wsp_internal.h"

/* --- letter classes ---------------------------------------------------- */

static int is_vowel(int c)          /* A E I O U Y, either case */
{
    switch (c) {
    case 'A': case 'E': case 'I': case 'O': case 'U': case 'Y':
    case 'a': case 'e': case 'i': case 'o': case 'u': case 'y':
        return 1;
    }
    return 0;
}

static int is_cons(int c)           /* upper-case consonant letter */
{
    return c >= 'A' && c <= 'Z' && !is_vowel(c);
}

static int is_voiced(int c)
{
    switch (c) {
    case 'B': case 'D': case 'V': case 'G': case 'J': case 'L':
    case 'M': case 'N': case 'R': case 'W': case 'Z':
        return 1;
    }
    return 0;
}

static int is_eiy(int c)
{
    return c == 'E' || c == 'I' || c == 'Y';
}

static int is_tsrdlznj(int c)
{
    switch (c) {
    case 'T': case 'S': case 'R': case 'D': case 'L': case 'Z': case 'N': case 'J':
        return 1;
    }
    return 0;
}

/* Does the text at p start with one of the inflectional suffixes? */
static int is_suffix(const unsigned char *p)
{
    const char *s = (const char *)p;
    return strncmp(s, "ER", 2) == 0 || strncmp(s, "E", 1) == 0 ||
           strncmp(s, "ES", 2) == 0 || strncmp(s, "ED", 2) == 0 ||
           strncmp(s, "ELY", 3) == 0 || strncmp(s, "ING", 3) == 0;
}

/*
 * Context predicate.  `code` = (selector << 8) | letter.  `i` may be -1 or
 * point past the end of the word; out-of-range reads are resolved exactly as
 * in the original, which reads the byte preceding the word buffer (always 0
 * in the original's Text2Buf frame) and the zero padding after the word.
 */
#define W(k) (w[(k)])
static int lts_ctx(const unsigned char *w, long i, unsigned int code)
{
    int sel = (int)((code >> 8) & 0xff);
    int ch = (int)(code & 0xff);
    long k, n;

    switch (sel) {
    case 0x00: return i >= 0 && SX(W(i)) == ch;
    case 0x01: return i >= 0 && is_vowel(W(i));
    case 0x02: return i >= 0 && is_cons(W(i));
    case 0x03: if (i == -1) return 1;
               return i >= 0 && is_cons(W(i));
    case 0x04: return i >= 0 && is_eiy(W(i));
    case 0x05: return is_suffix(w + i);
    case 0x06: if (i < 0) return 0;
               if (is_tsrdlznj(W(i))) return 1;
               return W(i) == 'H' && i > 0 &&
                      (W(i - 1) == 'C' || W(i - 1) == 'S' || W(i - 1) == 'T');
    case 0x07: return i >= 0 && is_voiced(W(i));
    case 0x08: return W(i) == 'C' && is_vowel(W(i + 1));
    case 0x09: return W(i) == 'C' && is_eiy(W(i + 1));
    case 0x0a: return W(i) == 'D' && is_suffix(w + i + 1);
    case 0x0b: return W(i) == 'E' && W(i + 1) == 'R';
    case 0x0c: return W(i) == 'I' && is_cons(W(i + 1));
    case 0x0d: return W(i) == 'N' && W(i + 1) == 'G';
    case 0x0e: return W(i) == 'S' && W(i + 1) == 'U';
    case 0x0f: return W(i) == 'S' && is_vowel(W(i + 1));
    case 0x10: return W(i) == 'T' && is_suffix(w + i + 1);
    case 0x11: return W(i) == 'W' && W(i + 1) == 'A';
    case 0x12:                       /* vowel run followed by N */
        if (!is_vowel(W(i))) return 0;
        n = 0;
        do n++; while (is_vowel(W(i + n)));
        return W(i + n) == 'N';
    case 0x13: return i > 0 && is_cons(W(i)) && is_vowel(W(i - 1));
    case 0x14:                       /* vowel here, or vowel before consonants */
        if (i < 0) return 0;
        if (is_vowel(W(i))) return 1;
        k = i;
        while (k != 0 && is_cons(W(k))) k--;
        return k >= 0 && is_vowel(W(k));
    case 0x15: return i > 0 && W(i) == 'E' && is_cons(W(i - 1));
    case 0x16: return is_cons(W(i)) && W(i + 1) == 'L';
    case 0x17: return is_cons(W(i)) && is_vowel(W(i + 1));
    case 0x18: return is_cons(W(i)) && is_eiy(W(i + 1));
    case 0x19: return is_cons(W(i)) && is_suffix(w + i + 1);
    case 0x1a: return is_cons(W(i)) && W(i + 1) == 0;
    case 0x1b: return is_cons(W(i)) && is_cons(W(i + 1));
    case 0x1c: return i > 0 && W(i) == 'E' && is_voiced(W(i - 1));
    case 0x1d: return i > 0 && is_cons(W(i)) && is_eiy(W(i - 1));
    case 0x1e: return i == 0 && W(0) == 'G';
    case 0x1f: return i == 0 && W(0) == 'S';
    case 0x20:                       /* only consonants from start to i */
        if (i == -1) return 1;
        k = i;
        if (i >= 0)
            while (k >= 0 && is_cons(W(k))) k--;
        return k == -1;
    case 0x21: return W(i) == 'S' && W(i + 1) == 'T' && W(i + 2) == 0;
    case 0x23:
        if (i < 1) return 0;
        ch = W(i);
        if (ch == 'S' || ch == 'C' || ch == 'G' || ch == 'Z' || ch == 'X' || ch == 'J') {
            k = i - 1;
        } else if (ch == 'H' && i > 1 && (W(i - 1) == 'C' || W(i - 1) == 'S')) {
            k = i - 2;
        } else {
            return 0;
        }
        while (k != 0 && is_cons(W(k))) k--;
        return k >= 0 && is_vowel(W(k));
    case 0x24:
        if (i < 1 || W(i) != 'R') return 0;
        k = i - 1;
        while (k != 0 && is_cons(W(k))) k--;
        return k >= 0 && is_vowel(W(k));
    case 0x25:
        if (i < 1 || !is_cons(W(i))) return 0;
        k = i - 1;
        while (k != 0 && is_cons(W(k))) k--;
        return k >= 0 && is_vowel(W(k));
    case 0x26:
        if (i < 1 || !is_vowel(W(i))) return 0;
        k = i - 1;
        while (k != 0 && is_vowel(W(k))) k--;
        return k == 0 && W(0) == 'B';
    case 0x27:                       /* first syllable vowel */
        if (i < 0 || !is_vowel(W(i))) return 0;
        if (i == 0) return 1;
        k = i - 1;
        while (k >= 0 && is_vowel(W(k))) k--;
        if (k < 0) return 0;
        while (k >= 0 && is_cons(W(k))) k--;
        return k < 0;
    case 0x28:
        if (i < 0 || !is_cons(W(i))) return 0;
        k = i - 1;
        while (k >= 0 && is_cons(W(k))) k--;
        return k < 0;
    case 0x29: return is_cons(W(i)) && is_eiy(W(i + 1)) && is_vowel(W(i + 2));
    case 0x2a: return is_cons(W(i)) && W(i + 1) == 'E' && W(i + 2) == 'N';
    case 0x2b: return is_cons(W(i)) && W(i + 1) == 'I' && is_vowel(W(i + 2));
    case 0x2d:
        if (!is_cons(W(i)) || !is_eiy(W(i + 1))) return 0;
        n = 2;
        while (is_cons(W(i + n))) n++;
        return is_vowel(W(i + n));
    case 0x2e:
        if (i < 2 || W(i) != 'E' || !is_cons(W(i - 1))) return 0;
        k = i - 2;
        while (k >= 0 && is_cons(W(k))) k--;
        return k >= 0 && is_vowel(W(k));
    case 0x2f:
        if (i < 2 || W(i) != 'E' || !is_voiced(W(i - 1))) return 0;
        k = i - 2;
        while (k >= 0 && is_cons(W(k))) k--;
        return is_vowel(W(k));       /* may read w[-1], as the original does */
    case 0x30:
        if (i < 2 || !is_vowel(W(i))) return 0;
        k = i - 1;
        while (k >= 0 && is_vowel(W(k))) k--;
        if (k < 0) return 0;
        while (k >= 0 && is_cons(W(k))) k--;
        return k >= 0 && is_vowel(W(k));
    case 0x31:
        if (i < 3 || !is_vowel(W(i)) || !is_vowel(W(i - 1))) return 0;
        k = i - 2;
        while (k >= 0 && is_vowel(W(k))) k--;
        if (k < 0) return 0;
        while (k >= 0 && is_cons(W(k))) k--;
        return k >= 0;
    case 0x32: return is_cons(W(i)) && is_eiy(W(i + 1)) && W(i + 2) == 0;
    case 0x33: return W(i) == 'E' && W(i + 1) == 'N';
    case 0x34: return W(i) == 'D' && W(i + 1) == 0;
    case 0x35: return W(i) == 'S' && W(i + 1) == 0;
    case 0x36: return i > 0 && W(i) == 'U' && W(i - 1) == 'S';
    case 0x37: return i > 0 && W(i) == 'N' && is_vowel(W(i - 1));
    case 0x38: return i == 0 && is_cons(W(0));
    case 0x39:
        if (i < 1 || !is_cons(W(i))) return 0;
        k = i - 1;
        while (k != 0 && is_cons(W(k))) k--;
        return k >= 0 && W(k) == '\'';
    case 0x3a: return i > 0 && W(i) == 'F' && W(i - 1) == 'I';
    default:   /* 0x22, 0x2c and > 0x3a: the original returns the selector */
        return 1;
    }
}
#undef W

static const unsigned char stress_pair[16][16] = {
    { 0, 0, 1, 0, 1, 0, 0, 1, 0, 0, 0, 1, 1, 1, 1, 1},
    { 0, 0, 0, 0, 0, 0, 2, 0, 0, 0, 2, 2, 2, 2, 2, 2},
    { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3, 3, 3, 0, 3, 3},
    { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 4, 0, 4, 4, 4},
    { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 5, 5, 5, 5, 5},
    { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 6, 6, 0, 6, 6, 6},
    { 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 7, 0, 7, 7, 7},
    { 1, 0, 0, 0, 0, 0, 0, 0, 9, 0, 0, 8, 0, 0, 8, 8},
    { 0, 0, 0, 0, 0, 0, 0, 9, 0, 0, 0, 9, 0, 9, 9, 9},
    { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,10, 0, 0,10,10},
    { 0, 2, 3, 0, 0, 6, 0, 0, 0, 0, 0, 0, 0, 0,11,11},
    { 1, 2, 3, 4, 5, 6, 7, 8, 9,10, 0, 0, 0, 0,12,12},
    { 1, 2, 3, 0, 5, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    { 1, 2, 0, 4, 5, 6, 7, 0, 9, 0, 0, 0, 0, 0, 0, 0},
    { 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12, 0, 0, 0, 0},
    { 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12, 0, 0, 0, 0}
};

/*
 * Assign primary stress to a phoneme string produced by the rules
 * (sets bit 7 of one vowel).
 */
static void lts_stress(unsigned char *p)
{
    unsigned char v[256], mark[256];
    int nv = 0, i, j, st;
    long k;

    for (k = 0; p[k]; k++)
        if (SX(p[k]) <= 0x10) v[nv++] = p[k];
    v[nv] = 0;

    if (nv < 1) return;
    if (nv == 1) {
        int cluster = 0;
        if (p[1] != 0) {
            for (k = 1; p[k]; k++) {
                if (SX(p[k]) > 0x10 && SX(p[k - 1]) > 0x10) { cluster = 1; break; }
            }
        }
        for (k = 0; p[k]; k++) {
            int c = SX(p[k]);
            if (c < 0x10 || (c == 0x10 && cluster)) { p[k] |= 0x80; return; }
        }
        return;
    }

    /* look for  vowel ... (SH|ZH) AX N  ("-tion", "-sion") */
    st = 0;
    for (k = 0; p[k]; k++) {
        int a = SX(p[k]);
        if (st == 0 && a <= 0x10) st = 1;
        else if (st == 1 && (a == 0x21 || a == 0x29)) st = 2;
        else if (st == 2 && a == 0x10) st = 3;
        else if (st == 3 && a == 0x14) { st = 4; break; }
        else if (st > 1) st = 1;
    }
    if (st == 4) {
        /* k indexes the N; stress the vowel before SH/ZH */
        k -= 3;
        while (SX(p[k]) > 0x10) k--;
        p[k] |= 0x80;
        return;
    }

    for (i = 0; i < nv; i++) mark[i] = 1;
    for (i = 0; i < nv; i++) {
        for (j = i + 1; j < nv; j++) {
            int t = stress_pair[v[i] - 1][v[j] - 1];
            if (t) {
                if (t == v[i]) mark[j] = 0;
                else mark[i] = 0;
            }
        }
    }
    for (i = 0, k = 0; p[k] && i < nv; k++) {
        if (SX(p[k]) <= 0x10) {
            if (mark[i++]) { p[k] |= 0x80; return; }
        }
    }
}

/*
 * Clean the word in place (fold to upper case, drop characters that are
 * neither letters nor apostrophes), then apply the rules.  `out` receives a
 * NUL-terminated phoneme string.
 */
#define MATCH(s)   (strncmp((const char *)w + pos, s, sizeof(s) - 1) == 0)
#define CTX(i, c)  lts_ctx(w, (long)(i), (c))
#define EMIT1(a)             (out[o++] = (a))
#define EMIT2(a, b)          (EMIT1(a), EMIT1(b))
#define EMIT3(a, b, c)       (EMIT2(a, b), EMIT1(c))
#define EMIT4(a, b, c, d)    (EMIT3(a, b, c), EMIT1(d))
#define EMIT5(a, b, c, d, e) (EMIT4(a, b, c, d), EMIT1(e))

void wsp_lts(unsigned char *w, unsigned char *out)
{
    long len = (long)strlen((const char *)w);
    long i, j, pos = 0, o = 0;

    for (i = 0; i < len; i++) {
        int c = w[i], t = wsp_ctype(c);
        if (t & 2) {                                  /* islower */
            w[i] = (unsigned char)((c - 0x20) & 0xff);
        } else if (!(t & 1) && c != '\'') {           /* !isupper */
            /* remove it; like the original, the next character is skipped */
            for (j = i; j < len; j++) w[j] = w[j + 1];
            len--;
        }
    }

    while (w[pos]) {
        switch (w[pos]) {
        case 'A':
            if (MATCH("A") && w[pos + 1] == 0) { EMIT1(16); pos++; continue; }
            if (MATCH("ARE") && pos == 0 && w[pos + 3] == 0) { EMIT2(9, 18); pos += 3; continue; }
            if (MATCH("AR") && pos == 0 && CTX(pos + 2, 0x004f)) { EMIT2(16, 18); pos += 2; continue; }
            if (MATCH("AR") && CTX(pos + 2, 0x0100)) { EMIT2(2, 18); pos += 2; continue; }
            if (MATCH("AS") && CTX(pos - 1, 0x3800) && CTX(pos + 2, 0x0100)) { EMIT2(6, 32); pos += 2; continue; }
            if (MATCH("A") && CTX(pos + 1, 0x1100)) { EMIT1(16); pos++; continue; }
            if (MATCH("AW")) { EMIT1(4); pos += 2; continue; }
            if (MATCH("ANY") && CTX(pos - 1, 0x2000)) { EMIT3(2, 20, 13); pos += 3; continue; }
            if (MATCH("A") && CTX(pos + 1, 0x2900)) { EMIT1(6); pos++; continue; }
            if (MATCH("ALLY") && CTX(pos - 1, 0x1400)) { EMIT3(16, 17, 13); pos += 4; continue; }
            if (MATCH("AL") && pos == 0 && CTX(pos + 2, 0x0100)) { EMIT2(16, 17); pos += 2; continue; }
            if (MATCH("AGAIN")) { EMIT4(16, 27, 2, 20); pos += 5; continue; }
            if (MATCH("AG") && CTX(pos - 1, 0x1400) && CTX(pos + 2, 0x0045)) { EMIT2(12, 29); pos += 2; continue; }
            if (MATCH("A") && CTX(pos + 1, 0x2d00)) { EMIT1(1); pos++; continue; }
            if (MATCH("A") && CTX(pos - 1, 0x2000) && CTX(pos + 1, 0x3200)) { EMIT1(6); pos++; continue; }
            if (MATCH("A") && CTX(pos + 1, 0x1900)) { EMIT1(6); pos++; continue; }
            if (MATCH("ARR") && pos == 0) { EMIT2(16, 18); pos += 3; continue; }
            if (MATCH("ARR")) { EMIT2(1, 18); pos += 3; continue; }
            if (MATCH("AR") && CTX(pos - 1, 0x2000) && w[pos + 2] == 0) { EMIT2(9, 18); pos += 2; continue; }
            if (MATCH("AR") && w[pos + 2] == 0) { EMIT1(14); pos += 2; continue; }
            if (MATCH("AR")) { EMIT2(9, 18); pos += 2; continue; }
            if (MATCH("AIR")) { EMIT2(2, 18); pos += 3; continue; }
            if (MATCH("AI")) { EMIT1(6); pos += 2; continue; }
            if (MATCH("AY")) { EMIT1(6); pos += 2; continue; }
            if (MATCH("AU")) { EMIT1(4); pos += 2; continue; }
            if (MATCH("AL") && CTX(pos - 1, 0x1400) && w[pos + 2] == 0) { EMIT2(16, 17); pos += 2; continue; }
            if (MATCH("ALS") && CTX(pos - 1, 0x1400) && w[pos + 3] == 0) { EMIT3(16, 17, 40); pos += 3; continue; }
            if (MATCH("ALK")) { EMIT2(4, 30); pos += 3; continue; }
            if (MATCH("AL") && CTX(pos + 2, 0x0200)) { EMIT2(4, 17); pos += 2; continue; }
            if (MATCH("ABLE") && CTX(pos - 1, 0x2000)) { EMIT4(6, 22, 16, 17); pos += 4; continue; }
            if (MATCH("ABLE")) { EMIT4(16, 22, 16, 17); pos += 4; continue; }
            if (MATCH("ANG") && CTX(pos + 3, 0x0400)) { EMIT3(6, 20, 29); pos += 3; continue; }
            EMIT1(1); pos++; continue;

        case 'B':
            if (MATCH("BE") && pos == 0 && CTX(pos + 2, 0x1700)) { EMIT2(22, 12); pos += 2; continue; }
            if (MATCH("BEING")) { EMIT4(22, 13, 12, 21); pos += 5; continue; }
            if (MATCH("BOTH") && pos == 0 && w[pos + 4] == 0) { EMIT3(22, 11, 35); pos += 4; continue; }
            if (MATCH("BUS") && pos == 0 && CTX(pos + 3, 0x0100)) { EMIT3(22, 12, 40); pos += 3; continue; }
            if (MATCH("BUIL")) { EMIT3(22, 12, 17); pos += 4; continue; }
            if (!MATCH("BB")) { EMIT1(22); pos++; continue; }
            EMIT1(22); pos += 2; continue;

        case 'C':
            if (MATCH("CH") && pos == 0 && CTX(pos + 2, 0x0200)) { EMIT1(30); pos += 2; continue; }
            if (MATCH("CH") && CTX(pos - 1, 0x1500)) { EMIT1(30); pos += 2; continue; }
            if (MATCH("CH")) { EMIT1(23); pos += 2; continue; }
            if (MATCH("CI") && CTX(pos - 1, 0x1f00) && CTX(pos + 2, 0x0100)) { EMIT2(32, 10); pos += 2; continue; }
            if (MATCH("CI") && CTX(pos + 2, 0x0041)) { EMIT1(33); pos += 2; continue; }
            if (MATCH("CI") && CTX(pos + 2, 0x004f)) { EMIT1(33); pos += 2; continue; }
            if (MATCH("CI") && CTX(pos + 2, 0x3300)) { EMIT1(33); pos += 2; continue; }
            if (MATCH("C") && CTX(pos + 1, 0x0400)) { EMIT1(32); pos++; continue; }
            if (MATCH("CK")) { EMIT1(30); pos += 2; continue; }
            if (MATCH("COM") && CTX(pos + 3, 0x0500)) { EMIT3(30, 15, 19); pos += 3; continue; }
            if (MATCH("CC") && CTX(pos + 2, 0x0200)) { EMIT1(30); pos += 2; continue; }
            if (MATCH("CC") && CTX(pos + 2, 0x0041)) { EMIT1(30); pos += 2; continue; }
            if (MATCH("CC") && CTX(pos + 2, 0x004f)) { EMIT1(30); pos += 2; continue; }
            if (MATCH("CC") && CTX(pos + 2, 0x0055)) { EMIT1(30); pos += 2; continue; }
            if (MATCH("CC") && CTX(pos + 2, 0x0059)) { EMIT1(30); pos += 2; continue; }
            EMIT1(30); pos++; continue;

        case 'D':
            if (MATCH("DED") && CTX(pos - 1, 0x1400) && w[pos + 3] == 0) { EMIT3(24, 12, 24); pos += 3; continue; }
            if (MATCH("D") && CTX(pos - 1, 0x1c00) && w[pos + 1] == 0) { EMIT1(24); pos++; continue; }
            if (MATCH("D") && CTX(pos - 1, 0x2e00) && w[pos + 1] == 0) { EMIT1(34); pos++; continue; }
            if (MATCH("DE") && pos == 0 && CTX(pos + 2, 0x1700)) { EMIT2(24, 12); pos += 2; continue; }
            if (MATCH("DO") && pos == 0 && w[pos + 2] == 0) { EMIT2(24, 7); pos += 2; continue; }
            if (MATCH("DOES") && pos == 0) { EMIT3(24, 15, 40); pos += 4; continue; }
            if (MATCH("DOING") && pos == 0) { EMIT4(24, 7, 12, 21); pos += 5; continue; }
            if (MATCH("DOW") && pos == 0) { EMIT2(24, 5); pos += 3; continue; }
            if (MATCH("DU") && CTX(pos + 2, 0x0041)) { EMIT2(29, 7); pos += 2; continue; }
            if (!MATCH("DD")) { EMIT1(24); pos++; continue; }
            EMIT1(24); pos += 2; continue;

        case 'E':
            if (MATCH("E") && CTX(pos - 1, 0x3900) && w[pos + 1] == 0) { pos++; continue; }
            if (MATCH("E") && CTX(pos - 1, 0x1400) && w[pos + 1] == 0) { pos++; continue; }
            if (MATCH("E") && CTX(pos - 1, 0x2000) && w[pos + 1] == 0) { EMIT1(13); pos++; continue; }
            if (MATCH("ED") && CTX(pos - 1, 0x0100) && w[pos + 2] == 0) { EMIT1(24); pos += 2; continue; }
            if (MATCH("E") && CTX(pos - 1, 0x1400) && CTX(pos + 1, 0x3400)) { pos++; continue; }
            if (MATCH("EV") && CTX(pos + 2, 0x0b00)) { EMIT2(2, 36); pos += 2; continue; }
            if (MATCH("ER") && CTX(pos + 2, 0x0500)) { EMIT1(14); pos += 2; continue; }
            if (MATCH("E") && CTX(pos + 1, 0x1900)) { EMIT1(13); pos++; continue; }
            if (MATCH("ERI") && CTX(pos + 3, 0x0100)) { EMIT3(13, 18, 13); pos += 3; continue; }
            if (MATCH("ERI")) { EMIT3(2, 18, 12); pos += 3; continue; }
            if (MATCH("ER") && CTX(pos - 1, 0x1400) && CTX(pos + 2, 0x0100)) { EMIT1(14); pos += 2; continue; }
            if (MATCH("ER") && CTX(pos + 2, 0x0100)) { EMIT2(2, 18); pos += 2; continue; }
            if (MATCH("ER")) { EMIT1(14); pos += 2; continue; }
            if (MATCH("EVEN") && pos == 0) { EMIT4(13, 36, 2, 20); pos += 4; continue; }
            if (MATCH("E") && CTX(pos - 1, 0x1400) && CTX(pos + 1, 0x0057)) { pos++; continue; }
            if (MATCH("EW") && CTX(pos - 1, 0x0600)) { EMIT1(7); pos += 2; continue; }
            if (MATCH("EW")) { EMIT2(39, 7); pos += 2; continue; }
            if (MATCH("E") && CTX(pos + 1, 0x004f)) { EMIT1(13); pos++; continue; }
            if (MATCH("ES") && CTX(pos - 1, 0x2300) && w[pos + 2] == 0) { EMIT2(12, 40); pos += 2; continue; }
            if (MATCH("E") && CTX(pos - 1, 0x1400) && CTX(pos + 1, 0x3500)) { pos++; continue; }
            if (MATCH("ELY") && CTX(pos - 1, 0x1400) && w[pos + 3] == 0) { EMIT2(17, 13); pos += 3; continue; }
            if (MATCH("EMENT") && CTX(pos - 1, 0x1400)) { EMIT4(19, 2, 20, 34); pos += 5; continue; }
            if (MATCH("EFUL")) { EMIT3(26, 8, 17); pos += 4; continue; }
            if (MATCH("EE")) { EMIT1(13); pos += 2; continue; }
            if (MATCH("EARN")) { EMIT2(14, 20); pos += 4; continue; }
            if (MATCH("EAR") && pos == 0 && CTX(pos + 3, 0x0200)) { EMIT1(14); pos += 3; continue; }
            if (MATCH("EAD")) { EMIT2(2, 24); pos += 3; continue; }
            if (MATCH("EA") && CTX(pos - 1, 0x1400) && w[pos + 2] == 0) { EMIT2(13, 16); pos += 2; continue; }
            if (MATCH("EA") && CTX(pos + 2, 0x0e00)) { EMIT1(2); pos += 2; continue; }
            if (MATCH("EA")) { EMIT1(13); pos += 2; continue; }
            if (MATCH("EIGH")) { EMIT1(6); pos += 4; continue; }
            if (MATCH("EI")) { EMIT1(13); pos += 2; continue; }
            if (MATCH("EYE") && pos == 0) { EMIT1(10); pos += 3; continue; }
            if (MATCH("EY")) { EMIT1(13); pos += 2; continue; }
            if (MATCH("EU")) { EMIT2(39, 7); pos += 2; continue; }
            EMIT1(2); pos++; continue;

        case 'F':
            if (MATCH("FUL")) { EMIT3(26, 8, 17); pos += 3; continue; }
            if (!MATCH("FF")) { EMIT1(26); pos++; continue; }
            EMIT1(26); pos += 2; continue;

        case 'G':
            if (MATCH("GIV")) { EMIT3(27, 12, 36); pos += 3; continue; }
            if (MATCH("G") && pos == 0 && CTX(pos + 1, 0x0c00)) { EMIT1(27); pos++; continue; }
            if (MATCH("GE") && CTX(pos + 2, 0x0054)) { EMIT2(27, 2); pos += 2; continue; }
            if (MATCH("GGES") && CTX(pos - 1, 0x3600)) { EMIT4(27, 29, 2, 32); pos += 4; continue; }
            if (MATCH("GG")) { EMIT1(27); pos += 2; continue; }
            if (MATCH("G") && CTX(pos - 1, 0x2600)) { EMIT1(27); pos++; continue; }
            if (MATCH("G") && CTX(pos + 1, 0x0400)) { EMIT1(29); pos++; continue; }
            if (MATCH("GREAT")) { EMIT4(27, 18, 6, 34); pos += 5; continue; }
            if (MATCH("GH") && CTX(pos - 1, 0x0100)) { pos += 2; continue; }
            EMIT1(27); pos++; continue;

        case 'H':
            if (MATCH("HAV") && pos == 0) { EMIT3(28, 1, 36); pos += 3; continue; }
            if (MATCH("HERE") && pos == 0) { EMIT3(28, 13, 18); pos += 4; continue; }
            if (MATCH("HOUR") && pos == 0) { EMIT2(5, 14); pos += 4; continue; }
            if (MATCH("HOW")) { EMIT2(28, 5); pos += 3; continue; }
            if (MATCH("HYPER")) { EMIT4(28, 10, 31, 14); pos += 5; continue; }
            if (!MATCH("H")) { pos++; continue; }
            if (!CTX(pos + 1, 0x0100)) { pos++; continue; }
            EMIT1(28); pos++; continue;

        case 'I':
            if (MATCH("IN") && pos == 0) { EMIT2(12, 20); pos += 2; continue; }
            if (MATCH("I") && pos == 0 && w[pos + 1] == 0) { EMIT1(10); pos++; continue; }
            if (MATCH("IN") && CTX(pos + 2, 0x0044)) { EMIT2(10, 20); pos += 2; continue; }
            if (MATCH("IER")) { EMIT2(13, 14); pos += 3; continue; }
            if (MATCH("IED") && CTX(pos - 1, 0x2400) && w[pos + 3] == 0) { EMIT2(13, 24); pos += 3; continue; }
            if (MATCH("IED") && w[pos + 3] == 0) { EMIT2(10, 24); pos += 3; continue; }
            if (MATCH("IEN")) { EMIT3(13, 2, 20); pos += 3; continue; }
            if (MATCH("IE") && CTX(pos + 2, 0x0054)) { EMIT2(10, 2); pos += 2; continue; }
            if (MATCH("I") && CTX(pos - 1, 0x2000) && CTX(pos + 1, 0x0500)) { EMIT1(10); pos++; continue; }
            if (MATCH("I") && CTX(pos + 1, 0x0500)) { EMIT1(13); pos++; continue; }
            if (MATCH("IE")) { EMIT1(13); pos += 2; continue; }
            if (MATCH("I") && CTX(pos + 1, 0x2d00)) { EMIT1(12); pos++; continue; }
            if (MATCH("IR") && CTX(pos + 2, 0x0100)) { EMIT2(10, 18); pos += 2; continue; }
            if (MATCH("IZ") && CTX(pos + 2, 0x0500)) { EMIT2(10, 40); pos += 2; continue; }
            if (MATCH("IS") && CTX(pos + 2, 0x0500)) { EMIT2(10, 40); pos += 2; continue; }
            if (MATCH("I") && CTX(pos + 1, 0x0a00)) { EMIT1(10); pos++; continue; }
            if (MATCH("I") && CTX(pos - 1, 0x1d00) && CTX(pos + 1, 0x1800)) { EMIT1(12); pos++; continue; }
            if (MATCH("I") && CTX(pos + 1, 0x1000)) { EMIT1(10); pos++; continue; }
            if (MATCH("I") && CTX(pos - 1, 0x2500) && CTX(pos + 1, 0x1800)) { EMIT1(12); pos++; continue; }
            if (MATCH("I") && CTX(pos + 1, 0x1800)) { EMIT1(10); pos++; continue; }
            if (MATCH("IR")) { EMIT1(14); pos += 2; continue; }
            if (MATCH("IGH")) { EMIT1(10); pos += 3; continue; }
            if (MATCH("ILD")) { EMIT3(10, 17, 24); pos += 3; continue; }
            if (MATCH("IGN") && w[pos + 3] == 0) { EMIT2(10, 20); pos += 3; continue; }
            if (MATCH("IGN") && CTX(pos + 3, 0x0200)) { EMIT2(10, 20); pos += 3; continue; }
            if (MATCH("IGN") && CTX(pos + 3, 0x0500)) { EMIT2(10, 20); pos += 3; continue; }
            if (MATCH("IQUE")) { EMIT2(13, 30); pos += 4; continue; }
            EMIT1(12); pos++; continue;

        case 'J':
            EMIT1(29); pos++; continue;

        case 'K':
            if (MATCH("K") && pos == 0 && CTX(pos + 1, 0x004e)) { pos++; continue; }
            EMIT1(30); pos++; continue;

        case 'L':
            if (MATCH("LO") && CTX(pos + 2, 0x0800)) { EMIT2(17, 11); pos += 2; continue; }
            if (MATCH("L") && CTX(pos - 1, 0x004c)) { pos++; continue; }
            if (MATCH("L") && CTX(pos - 1, 0x2500) && CTX(pos + 1, 0x0500)) { EMIT2(16, 17); pos++; continue; }
            if (!MATCH("LEAD")) { EMIT1(17); pos++; continue; }
            EMIT3(17, 13, 24); pos += 4; continue;

        case 'M':
            if (MATCH("MC") && pos == 0) { EMIT3(19, 15, 30); pos += 2; continue; }
            if (MATCH("MICRO")) { EMIT5(19, 10, 30, 18, 11); pos += 5; continue; }
            if (MATCH("MOV")) { EMIT3(19, 7, 36); pos += 3; continue; }
            if (!MATCH("MM")) { EMIT1(19); pos++; continue; }
            EMIT1(19); pos += 2; continue;

        case 'N':
            if (MATCH("NG") && CTX(pos - 1, 0x0045) && CTX(pos + 2, 0x0400)) { EMIT2(20, 29); pos += 2; continue; }
            if (MATCH("NG") && CTX(pos + 2, 0x0052)) { EMIT2(21, 27); pos += 2; continue; }
            if (MATCH("NG") && CTX(pos + 2, 0x0100)) { EMIT2(21, 27); pos += 2; continue; }
            if (MATCH("NGL") && CTX(pos + 3, 0x0500)) { EMIT4(21, 27, 16, 17); pos += 3; continue; }
            if (MATCH("NG")) { EMIT1(21); pos += 2; continue; }
            if (MATCH("NK")) { EMIT2(21, 30); pos += 2; continue; }
            if (MATCH("NOW") && pos == 0 && w[pos + 3] == 0) { EMIT2(20, 5); pos += 3; continue; }
            if (!MATCH("NN")) { EMIT1(20); pos++; continue; }
            EMIT1(20); pos += 2; continue;

        case 'O':
            if (MATCH("OF") && w[pos + 2] == 0) { EMIT2(16, 36); pos += 2; continue; }
            if (MATCH("OROUGH")) { EMIT2(14, 11); pos += 6; continue; }
            if (MATCH("OR") && CTX(pos - 1, 0x1400) && w[pos + 2] == 0) { EMIT1(14); pos += 2; continue; }
            if (MATCH("ORS") && CTX(pos - 1, 0x1400) && w[pos + 3] == 0) { EMIT2(14, 40); pos += 3; continue; }
            if (MATCH("OR'S") && CTX(pos - 1, 0x1400) && w[pos + 4] == 0) { EMIT2(14, 40); pos += 4; continue; }
            if (MATCH("OR")) { EMIT2(4, 18); pos += 2; continue; }
            if (MATCH("ONE") && pos == 0) { EMIT3(37, 15, 20); pos += 3; continue; }
            if (MATCH("OW")) { EMIT1(11); pos += 2; continue; }
            if (MATCH("OVER") && pos == 0) { EMIT3(11, 36, 14); pos += 4; continue; }
            if (MATCH("OV")) { EMIT2(15, 36); pos += 2; continue; }
            if (MATCH("O") && CTX(pos + 1, 0x1900)) { EMIT1(11); pos++; continue; }
            if (MATCH("O") && CTX(pos + 1, 0x2a00)) { EMIT1(11); pos++; continue; }
            if (MATCH("O") && CTX(pos + 1, 0x2b00)) { EMIT1(11); pos++; continue; }
            if (MATCH("OL") && CTX(pos + 2, 0x0044)) { EMIT2(11, 17); pos += 2; continue; }
            if (MATCH("OUGHT")) { EMIT2(4, 34); pos += 5; continue; }
            if (MATCH("OUGH")) { EMIT2(15, 26); pos += 4; continue; }
            if (MATCH("OU") && pos == 0) { EMIT1(5); pos += 2; continue; }
            if (MATCH("OU") && CTX(pos - 1, 0x0048) && CTX(pos + 2, 0x0f00)) { EMIT1(5); pos += 2; continue; }
            if (MATCH("OUS")) { EMIT2(16, 32); pos += 3; continue; }
            if (MATCH("OUR")) { EMIT2(4, 18); pos += 3; continue; }
            if (MATCH("OULD")) { EMIT2(8, 24); pos += 4; continue; }
            if (MATCH("OU") && CTX(pos - 1, 0x0200) && CTX(pos + 2, 0x1600)) { EMIT1(15); pos += 2; continue; }
            if (MATCH("OUP")) { EMIT2(7, 31); pos += 3; continue; }
            if (MATCH("OU")) { EMIT1(5); pos += 2; continue; }
            if (MATCH("OY")) { EMIT1(3); pos += 2; continue; }
            if (MATCH("OING")) { EMIT3(11, 12, 21); pos += 4; continue; }
            if (MATCH("OI")) { EMIT1(3); pos += 2; continue; }
            if (MATCH("OOR")) { EMIT2(4, 18); pos += 3; continue; }
            if (MATCH("OOK")) { EMIT2(8, 30); pos += 3; continue; }
            if (MATCH("OOD")) { EMIT2(8, 24); pos += 3; continue; }
            if (MATCH("OO")) { EMIT1(7); pos += 2; continue; }
            if (MATCH("O") && CTX(pos + 1, 0x0045)) { EMIT1(11); pos++; continue; }
            if (MATCH("O") && w[pos + 1] == 0) { EMIT1(11); pos++; continue; }
            if (MATCH("OA")) { EMIT1(11); pos += 2; continue; }
            if (MATCH("ONLY") && pos == 0) { EMIT4(11, 20, 17, 13); pos += 4; continue; }
            if (MATCH("ONCE") && pos == 0) { EMIT4(37, 15, 20, 32); pos += 4; continue; }
            if (MATCH("ON'T")) { EMIT3(11, 20, 34); pos += 4; continue; }
            if (MATCH("O") && CTX(pos - 1, 0x0043) && CTX(pos + 1, 0x004e)) { EMIT1(9); pos++; continue; }
            if (MATCH("O") && CTX(pos + 1, 0x0d00)) { EMIT1(4); pos++; continue; }
            if (MATCH("O") && CTX(pos - 1, 0x2800) && CTX(pos + 1, 0x004e)) { EMIT1(15); pos++; continue; }
            if (MATCH("ON") && CTX(pos - 1, 0x0049)) { EMIT2(16, 20); pos += 2; continue; }
            if (MATCH("ON") && CTX(pos - 1, 0x1400) && w[pos + 2] == 0) { EMIT2(16, 20); pos += 2; continue; }
            if (MATCH("ON") && CTX(pos - 1, 0x1300)) { EMIT2(16, 20); pos += 2; continue; }
            if (MATCH("O") && CTX(pos + 1, 0x2100)) { EMIT1(11); pos++; continue; }
            if (MATCH("OFF")) { EMIT2(4, 26); pos += 3; continue; }
            if (MATCH("OF") && CTX(pos + 2, 0x0200)) { EMIT2(4, 26); pos += 2; continue; }
            if (MATCH("OTHER")) { EMIT3(15, 25, 14); pos += 5; continue; }
            if (MATCH("OSS") && w[pos + 3] == 0) { EMIT2(4, 32); pos += 3; continue; }
            if (MATCH("OM") && CTX(pos - 1, 0x2500)) { EMIT2(15, 19); pos += 2; continue; }
            EMIT1(9); pos++; continue;

        case 'P':
            if (MATCH("PSYCH")) { EMIT3(32, 10, 30); pos += 5; continue; }
            if (MATCH("PH")) { EMIT1(26); pos += 2; continue; }
            if (MATCH("PEOP")) { EMIT3(31, 13, 31); pos += 4; continue; }
            if (MATCH("POW")) { EMIT2(31, 5); pos += 3; continue; }
            if (MATCH("PUT") && w[pos + 3] == 0) { EMIT3(31, 8, 34); pos += 3; continue; }
            if (MATCH("PPH")) { EMIT1(26); pos += 3; continue; }
            if (!MATCH("PP")) { EMIT1(31); pos++; continue; }
            EMIT1(31); pos += 2; continue;

        case 'Q':
            if (MATCH("QUAR")) { EMIT4(30, 37, 4, 18); pos += 4; continue; }
            if (!MATCH("QU")) { EMIT1(30); pos++; continue; }
            EMIT2(30, 37); pos += 2; continue;

        case 'R':
            if (MATCH("RE") && pos == 0 && CTX(pos + 2, 0x1700)) { EMIT2(18, 13); pos += 2; continue; }
            if (!MATCH("RR")) { EMIT1(18); pos++; continue; }
            EMIT1(18); pos += 2; continue;

        case 'S':
            if (MATCH("SH")) { EMIT1(33); pos += 2; continue; }
            if (MATCH("SION") && CTX(pos - 1, 0x0100)) { EMIT3(41, 16, 20); pos += 4; continue; }
            if (MATCH("SOME")) { EMIT3(32, 15, 19); pos += 4; continue; }
            if (MATCH("SUR") && CTX(pos - 1, 0x0100) && CTX(pos + 3, 0x0100)) { EMIT2(41, 14); pos += 3; continue; }
            if (MATCH("SUR") && CTX(pos + 3, 0x0100)) { EMIT2(33, 14); pos += 3; continue; }
            if (MATCH("SU") && CTX(pos - 1, 0x0100) && CTX(pos + 2, 0x0100)) { EMIT2(41, 7); pos += 2; continue; }
            if (MATCH("SSU") && CTX(pos - 1, 0x0100) && CTX(pos + 3, 0x0100)) { EMIT2(33, 7); pos += 3; continue; }
            if (MATCH("SED") && CTX(pos - 1, 0x0100) && w[pos + 3] == 0) { EMIT2(40, 24); pos += 3; continue; }
            if (MATCH("S") && CTX(pos - 1, 0x0100) && CTX(pos + 1, 0x0100)) { EMIT1(40); pos++; continue; }
            if (MATCH("SAID")) { EMIT3(32, 2, 24); pos += 4; continue; }
            if (MATCH("SION") && CTX(pos - 1, 0x0200)) { EMIT3(33, 16, 20); pos += 4; continue; }
            if (MATCH("S") && CTX(pos + 1, 0x0053)) { pos++; continue; }
            if (MATCH("S") && CTX(pos - 1, 0x0700) && w[pos + 1] == 0) { EMIT1(40); pos++; continue; }
            if (MATCH("S") && CTX(pos - 1, 0x2f00) && w[pos + 1] == 0) { EMIT1(40); pos++; continue; }
            if (MATCH("S") && CTX(pos - 1, 0x3100) && w[pos + 1] == 0) { EMIT1(40); pos++; continue; }
            if (MATCH("S") && CTX(pos - 1, 0x3000) && w[pos + 1] == 0) { EMIT1(32); pos++; continue; }
            if (MATCH("S") && CTX(pos - 1, 0x0055) && w[pos + 1] == 0) { EMIT1(32); pos++; continue; }
            if (MATCH("S") && CTX(pos - 1, 0x2700) && w[pos + 1] == 0) { EMIT1(40); pos++; continue; }
            if (MATCH("SCH") && pos == 0) { EMIT2(32, 30); pos += 3; continue; }
            if (MATCH("S") && CTX(pos + 1, 0x0900)) { pos++; continue; }
            if (MATCH("SM") && CTX(pos - 1, 0x0100)) { EMIT2(40, 19); pos += 2; continue; }
            if (MATCH("SN") && CTX(pos - 1, 0x0100) && CTX(pos + 2, 0x0027)) { EMIT3(40, 16, 20); pos += 2; continue; }
            EMIT1(32); pos++; continue;

        case 'T':
            if (MATCH("THE") && pos == 0 && w[pos + 3] == 0) { EMIT2(25, 16); pos += 3; continue; }
            if (MATCH("TO") && w[pos + 2] == 0) { EMIT2(34, 7); pos += 2; continue; }
            if (MATCH("THAT") && w[pos + 4] == 0) { EMIT3(25, 1, 34); pos += 4; continue; }
            if (MATCH("THIS") && pos == 0 && w[pos + 4] == 0) { EMIT3(25, 12, 32); pos += 4; continue; }
            if (MATCH("THEY") && pos == 0) { EMIT2(25, 6); pos += 4; continue; }
            if (MATCH("THERE") && pos == 0) { EMIT3(25, 2, 18); pos += 5; continue; }
            if (MATCH("THER")) { EMIT2(25, 14); pos += 4; continue; }
            if (MATCH("THEIR")) { EMIT3(25, 2, 18); pos += 5; continue; }
            if (MATCH("THAN") && pos == 0 && w[pos + 4] == 0) { EMIT3(25, 1, 20); pos += 4; continue; }
            if (MATCH("THEM") && pos == 0 && w[pos + 4] == 0) { EMIT3(25, 2, 19); pos += 4; continue; }
            if (MATCH("THESE") && pos == 0 && w[pos + 5] == 0) { EMIT3(25, 13, 40); pos += 5; continue; }
            if (MATCH("THEN") && pos == 0) { EMIT3(25, 2, 20); pos += 4; continue; }
            if (MATCH("THROUGH")) { EMIT3(35, 18, 7); pos += 7; continue; }
            if (MATCH("THOSE")) { EMIT3(25, 11, 40); pos += 5; continue; }
            if (MATCH("THOUGH") && w[pos + 6] == 0) { EMIT2(25, 11); pos += 6; continue; }
            if (MATCH("THUS") && pos == 0) { EMIT3(25, 15, 32); pos += 4; continue; }
            if (MATCH("TH")) { EMIT1(35); pos += 2; continue; }
            if (MATCH("TTED") && CTX(pos - 1, 0x1400) && w[pos + 4] == 0) { EMIT3(34, 12, 24); pos += 4; continue; }
            if (MATCH("TED") && CTX(pos - 1, 0x1400) && w[pos + 3] == 0) { EMIT3(34, 12, 24); pos += 3; continue; }
            if (MATCH("TI") && CTX(pos - 1, 0x0053) && CTX(pos + 2, 0x1200)) { EMIT1(23); pos += 2; continue; }
            if (MATCH("TI") && CTX(pos + 2, 0x004f)) { EMIT1(33); pos += 2; continue; }
            if (MATCH("TI") && CTX(pos + 2, 0x0041)) { EMIT1(33); pos += 2; continue; }
            if (MATCH("TIEN")) { EMIT3(33, 16, 20); pos += 4; continue; }
            if (MATCH("TUR") && CTX(pos + 3, 0x0100)) { EMIT2(23, 14); pos += 3; continue; }
            if (MATCH("TU") && CTX(pos + 2, 0x0041)) { EMIT2(23, 7); pos += 2; continue; }
            if (MATCH("TWO") && pos == 0) { EMIT2(34, 7); pos += 3; continue; }
            if (MATCH("TOWN")) { EMIT3(34, 5, 20); pos += 4; continue; }
            if (!MATCH("TT")) { EMIT1(34); pos++; continue; }
            EMIT1(34); pos += 2; continue;

        case 'U':
            if (MATCH("UN") && pos == 0 && CTX(pos + 2, 0x0049)) { EMIT3(39, 7, 20); pos += 2; continue; }
            if (MATCH("UN") && pos == 0) { EMIT2(15, 20); pos += 2; continue; }
            if (MATCH("UPON") && pos == 0) { EMIT4(16, 31, 4, 20); pos += 4; continue; }
            if (MATCH("UR") && CTX(pos - 1, 0x0600) && CTX(pos + 2, 0x0100)) { EMIT2(8, 18); pos += 2; continue; }
            if (MATCH("UR") && CTX(pos + 2, 0x0100)) { EMIT3(39, 8, 18); pos += 2; continue; }
            if (MATCH("UR")) { EMIT1(14); pos += 2; continue; }
            if (MATCH("U") && CTX(pos + 1, 0x1a00)) { EMIT1(15); pos++; continue; }
            if (MATCH("U") && CTX(pos + 1, 0x1b00)) { EMIT1(15); pos++; continue; }
            if (MATCH("UY")) { EMIT1(10); pos += 2; continue; }
            if (MATCH("U") && CTX(pos - 1, 0x1e00) && CTX(pos + 1, 0x0100)) { pos++; continue; }
            if (MATCH("U") && CTX(pos - 1, 0x0047) && CTX(pos + 1, 0x0500)) { pos++; continue; }
            if (MATCH("U") && CTX(pos - 1, 0x0047) && CTX(pos + 1, 0x0100)) { EMIT1(37); pos++; continue; }
            if (MATCH("U") && CTX(pos - 1, 0x3700)) { EMIT2(39, 7); pos++; continue; }
            if (MATCH("U") && CTX(pos - 1, 0x0600)) { EMIT1(7); pos++; continue; }
            EMIT2(39, 7); pos++; continue;

        case 'V':
            if (!MATCH("VIEW")) { EMIT1(36); pos++; continue; }
            EMIT3(36, 39, 7); pos += 4; continue;

        case 'W':
            if (MATCH("WERE") && pos == 0) { EMIT2(37, 14); pos += 4; continue; }
            if (MATCH("WA") && CTX(pos + 2, 0x0053)) { EMIT2(37, 9); pos += 2; continue; }
            if (MATCH("WA") && CTX(pos + 2, 0x0054)) { EMIT2(37, 9); pos += 2; continue; }
            if (MATCH("WHERE")) { EMIT3(38, 2, 18); pos += 5; continue; }
            if (MATCH("WHAT")) { EMIT3(38, 9, 34); pos += 4; continue; }
            if (MATCH("WHOL")) { EMIT3(28, 11, 17); pos += 4; continue; }
            if (MATCH("WHO")) { EMIT2(28, 7); pos += 3; continue; }
            if (MATCH("WH")) { EMIT1(38); pos += 2; continue; }
            if (MATCH("WARE")) { EMIT3(37, 2, 18); pos += 4; continue; }
            if (MATCH("WAR")) { EMIT3(37, 4, 18); pos += 3; continue; }
            if (MATCH("WOR") && CTX(pos + 3, 0x0200)) { EMIT2(37, 14); pos += 3; continue; }
            if (MATCH("WR")) { EMIT1(18); pos += 2; continue; }
            EMIT1(37); pos++; continue;

        case 'X':
            EMIT2(30, 32); pos++; continue;

        case 'Y':
            if (MATCH("YOUNG")) { EMIT3(39, 15, 21); pos += 5; continue; }
            if (MATCH("YOU") && pos == 0) { EMIT2(39, 7); pos += 3; continue; }
            if (MATCH("YES") && pos == 0) { EMIT3(39, 2, 32); pos += 3; continue; }
            if (MATCH("Y") && pos == 0) { EMIT1(39); pos++; continue; }
            if (MATCH("Y") && CTX(pos - 1, 0x3a00) && w[pos + 1] == 0) { EMIT1(10); pos++; continue; }
            if (MATCH("Y") && CTX(pos - 1, 0x2500) && w[pos + 1] == 0) { EMIT1(13); pos++; continue; }
            if (MATCH("Y") && CTX(pos - 1, 0x2500) && CTX(pos + 1, 0x0049)) { EMIT1(13); pos++; continue; }
            if (MATCH("Y") && CTX(pos - 1, 0x2000) && w[pos + 1] == 0) { EMIT1(10); pos++; continue; }
            if (MATCH("Y") && CTX(pos - 1, 0x2000) && CTX(pos + 1, 0x0100)) { EMIT1(10); pos++; continue; }
            if (MATCH("Y") && CTX(pos - 1, 0x2000) && CTX(pos + 1, 0x2d00)) { EMIT1(12); pos++; continue; }
            if (MATCH("Y") && CTX(pos - 1, 0x2000) && CTX(pos + 1, 0x1700)) { EMIT1(10); pos++; continue; }
            EMIT1(12); pos++; continue;

        case 'Z':
            if (!MATCH("ZZ")) { EMIT1(40); pos++; continue; }
            EMIT1(40); pos += 2; continue;
        default:
            pos++;
            continue;
        }
    }
    out[o] = 0;
    lts_stress(out);
}
