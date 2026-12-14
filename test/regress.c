/*
 * regress.c - regression test against output of the original WSPLIB20.DLL.
 *
 * test/golden.txt holds, for ~1000 inputs and various settings, the CRC-32
 * and length of what the original engine produced.  Each input is run
 * through this library and compared.  Exit status 0 when all match.
 *
 * usage: regress [golden.txt]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "wsp.h"

static unsigned long crc_table[256];

static void crc_init(void)
{
    unsigned long c;
    int n, k;
    for (n = 0; n < 256; n++) {
        c = (unsigned long)n;
        for (k = 0; k < 8; k++) c = (c & 1) ? 0xedb88320UL ^ (c >> 1) : c >> 1;
        crc_table[n] = c;
    }
}

static unsigned long crc32(const unsigned char *p, long n)
{
    unsigned long c = 0xffffffffUL;
    while (n-- > 0) c = crc_table[(c ^ *p++) & 0xff] ^ (c >> 8);
    return (c ^ 0xffffffffUL) & 0xffffffffUL;
}

static int unhex(const char *h, unsigned char *out)
{
    int n = 0;
    unsigned int v;
    while (h[0] && h[1] && sscanf(h, "%2x", &v) == 1) { out[n++] = (unsigned char)v; h += 2; }
    out[n] = 0;
    return n;
}

int main(int argc, char **argv)
{
    static char line[65536];
    static unsigned char in[32768];
    const char *path = argc > 1 ? argv[1] : "test/golden.txt";
    FILE *f = fopen(path, "r");
    wsp_engine *e;
    long total = 0, fail = 0;

    if (!f) { perror(path); return 2; }
    crc_init();
    e = wsp_create();
    if (!e) { fprintf(stderr, "wsp_create failed\n"); return 2; }

    while (fgets(line, sizeof line, f)) {
        char mode[4], hex[sizeof line];
        unsigned int flags;
        int tempo;
        unsigned long crc, got;
        long len, n;
        unsigned char *pcm = 0;

        if (line[0] == '#') continue;
        hex[0] = 0;
        if (sscanf(line, "%3s %x %d %lx %ld %s", mode, &flags, &tempo, &crc, &len, hex) < 5) continue;
        unhex(hex, in);
        wsp_set_tempo(e, tempo < 0 ? 128 : tempo);
        if (mode[0] == 't') {
            n = wsp_text_to_pcm(e, (const char *)in, flags, &pcm, 0);
            got = crc32(pcm, n);
            wsp_free(pcm);
        } else if (mode[0] == 'w') {
            unsigned char ph[512];
            n = wsp_word_to_phonemes(e, (char *)in, ph);
            got = crc32(ph, n);
        } else {
            n = wsp_phonemes_to_pcm(e, in, &pcm);
            got = crc32(pcm, n);
            wsp_free(pcm);
        }
        total++;
        if (n != len || got != crc) {
            fail++;
            if (fail <= 10)
                fprintf(stderr, "MISMATCH %s flags=%x tempo=%d: expected %ld/%08lx got %ld/%08lx\n",
                        mode, flags, tempo, len, crc, n, got);
        }
    }
    fclose(f);
    wsp_destroy(e);
    printf("%ld cases, %ld failures\n", total, fail);
    return fail ? 1 : 0;
}
