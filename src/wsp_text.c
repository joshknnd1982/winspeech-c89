/*
 * wsp_text.c - text normalisation of the WinSpeech 3.0N engine.
 *
 * Turns raw text into a stream of space-separated words: numbers, money,
 * ordinals and punctuation marks are expanded to words, pauses become runs of
 * underscores.  Also reports the sentence type from the final punctuation.
 */
#include <string.h>
#include "wsp_engine.h"

/* MS C runtime character classes (C locale), indexed by the unsigned byte but
 * holding the value the original reads for the *signed* char: for bytes
 * 0x80..0xff the DLL indexes before its _ctype table and picks up these
 * words from neighbouring data.  Only the 0x103 (alpha) bits are used. */
static const unsigned short ctype_tab[256] = {
    0x20,0x20,0x20,0x20,0x20,0x20,0x20,0x20,0x20,0x28,0x28,0x28,0x28,0x28,0x20,0x20,
    0x20,0x20,0x20,0x20,0x20,0x20,0x20,0x20,0x20,0x20,0x20,0x20,0x20,0x20,0x20,0x20,
    0x48,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,
    0x84,0x84,0x84,0x84,0x84,0x84,0x84,0x84,0x84,0x84,0x10,0x10,0x10,0x10,0x10,0x10,
    0x10,0x81,0x81,0x81,0x81,0x81,0x81,0x01,0x01,0x01,0x01,0x01,0x01,0x01,0x01,0x01,
    0x01,0x01,0x01,0x01,0x01,0x01,0x01,0x01,0x01,0x01,0x01,0x10,0x10,0x10,0x10,0x10,
    0x10,0x82,0x82,0x82,0x82,0x82,0x82,0x02,0x02,0x02,0x02,0x02,0x02,0x02,0x02,0x02,
    0x02,0x02,0x02,0x02,0x02,0x02,0x02,0x02,0x02,0x02,0x02,0x10,0x10,0x10,0x10,0x20,
    0x205f,0x6164,0x6873,0x5f20,0x205f,0x0000,0x0000,0x6420,0x746f,0x0020,0x0000,0x5f20,
    0x205f,0x6170,0x6572,0x746e,0x6568,0x6973,0x2073,0x5f5f,0x0020,0x6220,0x7261,0x0020,
    0x0000,0x6720,0x6572,0x7461,0x7265,0x7420,0x6568,0x206e,0x0000,0x6c20,0x7365,0x2073,
    0x6874,0x6e65,0x0020,0x6520,0x7571,0x6c61,0x0020,0x7020,0x7265,0x6563,0x746e,0x0020,
    0x0000,0x5f20,0x205f,0x7571,0x746f,0x2065,0x5f5f,0x0020,0x0000,0x7520,0x646e,0x7265,
    0x6373,0x726f,0x2065,0x0000,0x0000,0x6220,0x6361,0x206b,0x6c73,0x7361,0x2068,0x0000,
    0x0000,0x6120,0x646e,0x0020,0x0000,0x7320,0x616c,0x6873,0x0020,0x7320,0x6174,0x2072,
    0x0000,0x6120,0x2074,0x0000,0x0000,0x7020,0x756c,0x2073,0x0000,0x5f20,0x205f,0x6f70,
    0x6e75,0x2064,0x5f5f,0x0020,0x0000,0x5f20,0x205f,0x6f63,0x6f6c,0x206e,0x5f5f,0x0020,
    0x0000,0x6420,0x6c6f,0x616c,0x2072,0x6973,0x6e67,0x0020,0x0000,0x4452,0x0000,0x444e,
    0x0000,0x5453,0x0000,0x0962,0x1001,0x0962,0x1001,0x0000
};

int wsp_ctype(int c)
{
    return ctype_tab[c & 0xff];
}

int wsp_isalpha(int c)
{
    return (ctype_tab[c & 0xff] & 0x103) != 0;
}

static int is_digit(int c)
{
    return c >= '0' && c <= '9';
}

/* C-locale _strnicmp: returns 0 when equal. */
static int strnicmp_c(const unsigned char *a, const char *b, int n)
{
    int x, y;
    while (n-- > 0) {
        x = *a++; y = (unsigned char)*b++;
        if (x >= 'A' && x <= 'Z') x += 0x20;
        if (y >= 'A' && y <= 'Z') y += 0x20;
        if (x != y) return x < y ? -1 : 1;
        if (x == 0) return 0;
    }
    return 0;
}

/* Truncating division (the original uses IDIV); portable for negatives. */
static long tdiv(long a, long b)
{
    long q = (a < 0 ? -a : a) / (b < 0 ? -b : b);
    return ((a < 0) != (b < 0)) ? -q : q;
}
static long tmod(long a, long b)
{
    return a - tdiv(a, b) * b;
}

static const char *const ones[10] = {
    "", "one ", "two ", "three ", "four ", "five ", "six ", "seven ", "eight ", "nine "
};
static const char *const teens[10] = {
    "ten ", "eleven ", "twelve ", "thirteen ", "fourteen ", "fifteen ", "sixteen ",
    "seventeen ", "eighteen ", "nineteen "
};
static const char *const ord_small[20] = {
    "", "first ", "second ", "third ", "fourth ", "fifth ", "sixth ", "seventh ",
    "eighth ", "ninth ", "tenth ", "eleventh ", "twelfth ", "thirteenth ", "fourteenth ",
    "fifteenth ", "sixteenth ", "seventeenth ", "eighteenth ", "nineteenth "
};
static const char *const tens[10] = {
    "", "", "twenty ", "thirty ", "forty ", "fifty ", "sixty ", "seventy ", "eighty ", "ninety "
};
static const char *const ord_tens[10] = {
    "", "", "twentieth ", "thirtieth ", "fortieth ", "fiftieth ", "sixtieth ", "seventieth ",
    "eightieth ", "ninetieth "
};

/* Words for 0..999 (empty for 0); `ordinal` selects "first" style. */
static void words999(long n, char *out, int ordinal)
{
    long h = tdiv(n, 100), r, t, u;
    out[0] = 0;
    if (h >= 1 && h <= 9) strcat(out, ones[h]);
    if (n >= 100) {
        if (ordinal && tmod(n, 100) == 0) strcat(out, "hundredth ");
        else if (n >= 200) strcat(out, "hundreds ");
        else strcat(out, "hundred ");
    }
    r = tmod(n, 100);
    if (r < 20) {
        if (r >= 1) {
            if (ordinal) strcat(out, ord_small[r]);
            else strcat(out, r < 10 ? ones[r] : teens[r - 10]);
        }
        return;
    }
    t = tdiv(r, 10);
    u = tmod(r, 10);
    if (t >= 2 && t <= 9) strcat(out, (ordinal && u == 0) ? ord_tens[t] : tens[t]);
    if (u >= 1 && u <= 9) strcat(out, ordinal ? ord_small[u] : ones[u]);
}

/* Read the digits of a digit string (up to 9), -1 if longer. */
static long digits_value(const char *s)
{
    char buf[256];
    long n = 0, v = 0, i, k, d;
    while (is_digit((unsigned char)s[n]) && n < 255) { buf[n] = s[n]; n++; }
    buf[n] = 0;
    if (n > 9) return -1;
    for (i = 0; i < n; i++) {
        d = buf[n - 1 - i] - '0';
        for (k = 0; k < i; k++) d *= 10;
        v += d;
    }
    return v;
}

/* Spell a number string digit by digit. */
static void spell_digits(const char *s, char *out)
{
    static const char *const dig[10] = {
        "zero ", "one ", "two ", "three ", "four ", "five ", "six ", "seven ", "eight ", "nine "
    };
    out[0] = 0;
    for (; *s; s++) {
        if (*s == '.') strcat(out, "point ");
        else if (is_digit((unsigned char)*s)) strcat(out, dig[*s - '0']);
    }
}

/* Number (digits with optional ',' and '.') to words.
 * flags: 1 = read digit by digit, 2 = money, 4 = ordinal. */
static void number_words(const char *num, char *out, unsigned int flags)
{
    char part[2][201 + 64];
    char tmp[2048];
    int bad = 0, comma = 0, big = 0;
    int ordinal = (flags & 4) != 0;
    long n, i, len = 0, pi = 0;

    part[0][0] = 0;
    part[1][0] = 0;
    if ((flags & 1) && !(flags & 2)) {
        bad = 1;
    } else {
        for (i = 0; i < 200; i++) {
            int c = (unsigned char)num[i];
            if (c == 0) break;
            if (SX(c) <= '9' && SX(c) >= '0') {
                part[pi][len++] = (char)c;
            } else if (c == '.') {
                if (pi != 0) { bad = 1; break; }
                part[0][len] = 0;
                pi = 1; len = 0;
            } else if (c == ',') {
                comma = 1;
            }
        }
        part[pi][len] = 0;
    }
    if (!bad && !ordinal) {
        if (!comma && strlen(part[0]) > 3 && !(flags & 2)) bad = 1;
        if (strlen(part[0]) > 9) bad = 1;
    }
    if (bad) {
        spell_digits(num, out);
        return;
    }

    out[0] = 0;
    n = digits_value(part[0]);
    if (n >= 1000000) {
        words999(tdiv(n, 1000000), out, 0);
        if (ordinal && tmod(n, 1000000) == 0) strcat(out, "millionth ");
        else if (n >= 2000000) strcat(out, "millions ");
        else strcat(out, "million ");
        n = tmod(n, 1000000);
        big = 1;
    }
    if (n >= 1000) {
        words999(tdiv(n, 1000), out + strlen(out), 0);
        if (ordinal && tmod(n, 1000) == 0) strcat(out, "thousandth ");
        else if (n >= 2000) strcat(out, "thousands ");
        else strcat(out, "thousand ");
        n = tmod(n, 1000);
        big = 1;
    }
    words999(n, out + strlen(out), ordinal);
    if (n == 0 && !big) strcat(out, "zero ");

    if (flags & 2) {
        long m;
        if (strlen(part[1]) > 2) {
            strcat(out, "point ");
            spell_digits(part[1], tmp);
            strcat(out, tmp);
            strcat(out, " dollars ");
            return;
        }
        strcat(out, (!big && n <= 1) ? "dollar " : "dollars ");
        if (part[1][0] == 0) return;
        strcat(out, "and ");
        if (part[1][1] == 0) { part[1][1] = '0'; part[1][2] = 0; }
        m = digits_value(part[1]);
        words999(m, tmp, 0);
        strcat(out, tmp);
        if (m == 0) strcat(out, "zero ");
        strcat(out, m > 1 ? " cents " : " cent ");
    } else if (part[1][0]) {
        strcat(out, "point ");
        spell_digits(part[1], tmp);
        strcat(out, tmp);
    }
}

/* Collect a number starting at t[*pos - 1].  Returns 0, 1 (followed by a
 * non-delimiter: read digit by digit) or 4 (ordinal suffix st/nd/rd/th). */
static int parse_number(const unsigned char *t, long *pos, char *nb)
{
    int ret = 0, nodot = 1;
    long len = 1;
    int c;

    nb[0] = (char)t[*pos - 1];
    c = t[(*pos)++];
    while (c && len < 200) {
        if (SX(c) >= '0' && SX(c) <= '9') {
            nb[len++] = (char)c;
        } else if ((c == '.' || c == ',') && SX(t[*pos]) >= '0' && SX(t[*pos]) <= '9') {
            nb[len++] = (char)c;
            if (c == '.') nodot = 0;
        } else {
            ret = (c == ':' || c == ',' || c == ';' || c == '.' || c == '?' || c == '!' ||
                   c == ' ' || c == '\t' || c == '\n' || c == '\r') ? 0 : 1;
            break;
        }
        c = t[(*pos)++];
    }
    nb[len] = 0;
    (*pos)--;
    if (nodot) {
        if (strnicmp_c(t + *pos, "ST", 2) && strnicmp_c(t + *pos, "ND", 2) &&
            strnicmp_c(t + *pos, "RD", 2) && strnicmp_c(t + *pos, "TH", 2))
            nodot = 0;
        if (nodot) {
            c = t[*pos + 2];
            if (wsp_isalpha(c) || (SX(c) >= '0' && SX(c) <= '9')) nodot = 0;
        }
        if (nodot) { *pos += 2; ret = 4; }
    }
    return ret;
}

static void put(unsigned char *o, long *k, const char *s)
{
    size_t n = strlen(s);
    memcpy(o + *k, s, n + 1);
    *k += (long)n;
}

long wsp_normalize(const wsp_engine *e, const unsigned char *t, unsigned char *o,
                   unsigned int fl, int *sentence, long *map, int *complete)
{
    long n, k = 0, pos = 1;
    int ret = 0, joined = 0, money = 0, quiet = (fl & 2) != 0;
    int c;
    char nb[256], words[4096];

    n = (long)strlen((const char *)t) - 1;
    while (n >= 0) {
        c = t[n];
        if (c == ' ') { n--; continue; }
        switch (c) {
        case '!': ret = 4; break;
        case ',': ret = 1; break;
        case '.': ret = 2; break;
        case ';': ret = 5; break;
        case '?': ret = 3; break;
        }
        break;
    }

    c = t[0];
    while (c && k < 0x960) {
        if (map) map[pos - 1] = k;   /* output position of input char pos-1 */
        if (SX(c) >= '0' && SX(c) <= '9') {
            unsigned int r = (unsigned int)parse_number(t, &pos, nb);
            if (joined) r |= 1;
            if (money) { money = 0; r |= 2; } else r &= ~2u;
            if (fl & 1) r |= 1;
            number_words(nb, words, r);
            o[k++] = ' ';
            put(o, &k, words);
            goto space;
        }
        if (money) { put(o, &k, " dollar sign "); money = 0; }
        if ((SX(c) >= 'a' && SX(c) <= 'z') || (SX(c) >= 'A' && SX(c) <= 'Z')) {
            o[k++] = (unsigned char)c;
            goto next;
        }
        switch (c) {
        case '\t':
            o[k++] = ' '; o[k++] = '_'; o[k++] = '_'; o[k++] = '_';
            joined = 0;
            goto space;
        case '\n': case '\r': case '!': case ',': case ';': case '?':
            goto space;
        case ' ':
            joined = 0;
            goto space;
        case '"':  if (quiet) goto unknown; put(o, &k, " __ quote __ "); goto next;
        case '#':  if (quiet) goto unknown; put(o, &k, " __ pound __ "); goto next;
        case '$':  money = 1; goto next;
        case '%':  put(o, &k, " percent "); goto next;
        case '&':  if (quiet) goto unknown; put(o, &k, " and "); goto next;
        case '\'': o[k++] = (unsigned char)c; goto next;
        case '(': case ')': case '[': case ']': case '{': case '}':
            if (quiet) goto unknown;
            put(o, &k, " __ parenthesis __ ");
            goto next;
        case '*':  if (quiet) goto unknown; put(o, &k, " star "); goto next;
        case '+':  if (quiet) goto unknown; put(o, &k, " plus "); goto next;
        case '-':
            if (wsp_isalpha(t[pos])) {
                o[k++] = ' ';
            } else {
                if (quiet) goto unknown;
                put(o, &k, " __ dash __ ");
            }
            joined = 1;
            goto next;
        case '.':
            if (wsp_in_dictionary(e, (const char *)t, pos - 1)) {
                o[k++] = (unsigned char)c;
                goto next;
            }
            if (!wsp_isalpha(t[pos])) goto space;
            if (quiet) goto unknown;
            put(o, &k, " dot ");
            goto next;
        case '/':  if (quiet) goto unknown; put(o, &k, " slash "); goto next;
        case ':':
            if (SX(t[pos]) >= '0' && SX(t[pos]) <= '9') goto space;
            if (quiet) goto next;
            put(o, &k, " __ colon __ ");
            goto next;
        case '<':  if (quiet) goto unknown; put(o, &k, " less then "); goto next;
        case '=':  if (quiet) goto unknown; put(o, &k, " equal "); goto next;
        case '>':  if (quiet) goto unknown; put(o, &k, " greater then "); goto next;
        case '@':  put(o, &k, " at "); goto next;
        case '\\': if (quiet) goto unknown; put(o, &k, " back slash "); goto next;
        case '_':  if (quiet) goto unknown; put(o, &k, " underscore "); goto next;
        case '|':  if (quiet) goto unknown; put(o, &k, " bar "); goto next;
        default:
            goto unknown;
        }
unknown:
        /* any other character: a short pause, unless one was just emitted */
        if (k > 1 && o[k - 1] == ' ' && o[k - 2] == '_') goto next;
        o[k++] = ' '; o[k++] = '_'; o[k++] = '_';
space:
        o[k++] = ' ';
next:
        c = t[pos++];
    }
    o[k] = 0;
    if (sentence) *sentence = ret;
    if (complete) *complete = (c == 0);
    if (map) {
        /* characters consumed without an iteration of their own (digits of a
         * number, an ordinal suffix) and characters never reached map to the
         * position of the next mapped character, or to the end */
        long len = (long)strlen((const char *)t), i, next = k;
        for (i = len; i >= 0; i--) {
            if (i < len && map[i] >= 0) next = map[i];
            else map[i] = next;
        }
    }
    return k;
}
