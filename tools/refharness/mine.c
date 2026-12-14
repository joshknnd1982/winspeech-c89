/* mine: batch driver for the C89 library with the same interface as ref2.
 * usage: mine MODE [flags] [tempo] < records    (see ref2.c) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "wsp.h"
static void outrec(const void *d, unsigned long n)
{
    unsigned char b[4];
    b[0] = (unsigned char)(n & 255); b[1] = (unsigned char)((n >> 8) & 255);
    b[2] = (unsigned char)((n >> 16) & 255); b[3] = (unsigned char)((n >> 24) & 255);
    fwrite(b, 1, 4, stdout); fwrite(d, 1, n, stdout);
}
int main(int argc, char **argv)
{
    unsigned flags = argc > 2 ? (unsigned)strtoul(argv[2], 0, 0) : 0;
    char mode = argv[1][0];
    static char line[1 << 20];
    wsp_engine *e = getenv("NOGEN") ? wsp_create_bare() : wsp_create();
    if (!e) return 1;
    if (argc > 3) wsp_set_tempo(e, atoi(argv[3]));
    while (fgets(line, sizeof line, stdin)) {
        size_t l = strlen(line);
        unsigned char *pcm;
        long n;
        if (l && line[l - 1] == '\n') line[--l] = 0;
        if (mode == 't') {
            n = wsp_text_to_pcm(e, line, flags, &pcm, 0);
            outrec(pcm, n < 0 ? 0 : (unsigned long)n); wsp_free(pcm);
        } else if (mode == 'w') {
            unsigned char ph[512];
            wsp_word_to_phonemes(e, line, ph);
            outrec(ph, strlen((char *)ph));
        } else if (mode == 'p') {
            static unsigned char ph[1 << 19]; size_t i;
            for (i = 0; 2 * i < l; i++) { unsigned v; sscanf(line + 2 * i, "%2x", &v); ph[i] = (unsigned char)v; }
            ph[i] = 0;
            n = wsp_phonemes_to_pcm(e, ph, &pcm);
            outrec(pcm, n < 0 ? 0 : (unsigned long)n); wsp_free(pcm);
        }
        fflush(stdout);
    }
    wsp_destroy(e);
    return 0;
}
