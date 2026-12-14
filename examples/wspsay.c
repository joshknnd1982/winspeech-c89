/*
 * wspsay - speak text into a WAV file with the WinSpeech engine.
 *
 *   wspsay [-o out.wav] [-t tempo] [-p pitch] [-f flags] [-r] [-n] [text...]
 *
 * Reads the text from the arguments, or from standard input (one utterance
 * per line, like WinSpeech feeds the engine) when none are given.
 *   -t tempo   speaking speed 0..255 (default 128)
 *   -p pitch   voice pitch 0..255 (default 128; sets the WAV sample rate)
 *   -f flags   engine flags (see wsp.h), e.g. 0x202
 *   -r         write raw 8-bit PCM instead of WAV
 *   -n         do not load the default user dictionary (GENERAL.WSD)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "wsp.h"

static unsigned char *all;
static long nall, cap;

static int append(const unsigned char *p, long n)
{
    if (nall + n > cap) {
        long nc = (nall + n) * 2 + 65536;
        unsigned char *q = (unsigned char *)realloc(all, (size_t)nc);
        if (!q) return 0;
        all = q; cap = nc;
    }
    memcpy(all + nall, p, (size_t)n);
    nall += n;
    return 1;
}

static int speak(wsp_engine *e, const char *text, unsigned int flags)
{
    unsigned char *pcm;
    long n = wsp_text_to_pcm(e, text, flags, &pcm, 0);
    int ok;
    if (n < 0) return 0;
    ok = append(pcm, n);
    wsp_free(pcm);
    return ok;
}

int main(int argc, char **argv)
{
    const char *outname = "out.wav";
    unsigned int flags = 0;
    int tempo = 128, pitch = 128, raw = 0, nodict = 0, i, ntext = 0;
    wsp_engine *e;
    FILE *f;

    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-o") && i + 1 < argc) outname = argv[++i];
        else if (!strcmp(argv[i], "-t") && i + 1 < argc) tempo = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-p") && i + 1 < argc) pitch = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-f") && i + 1 < argc) flags = (unsigned int)strtoul(argv[++i], 0, 0);
        else if (!strcmp(argv[i], "-r")) raw = 1;
        else if (!strcmp(argv[i], "-n")) nodict = 1;
        else if (argv[i][0] == '-' && argv[i][1]) {
            fprintf(stderr, "usage: wspsay [-o out.wav] [-t tempo] [-p pitch] [-f flags] [-r] [-n] [text...]\n");
            return 2;
        } else break;
    }
    e = nodict ? wsp_create_bare() : wsp_create();
    if (!e) { fprintf(stderr, "wspsay: cannot create engine\n"); return 1; }
    wsp_set_tempo(e, tempo);
    wsp_set_pitch(e, pitch);

    if (i < argc) {
        /* all arguments form one utterance */
        size_t len = 1;
        char *t;
        int k;
        for (k = i; k < argc; k++) len += strlen(argv[k]) + 1;
        t = (char *)malloc(len);
        if (!t) return 1;
        t[0] = 0;
        for (k = i; k < argc; k++) { strcat(t, argv[k]); if (k + 1 < argc) strcat(t, " "); }
        if (!speak(e, t, flags)) return 1;
        free(t);
        ntext = 1;
    } else {
        static char line[8192];
        while (fgets(line, sizeof line, stdin)) {
            size_t l = strlen(line);
            while (l && (line[l - 1] == '\n' || line[l - 1] == '\r')) line[--l] = 0;
            if (!speak(e, line, flags)) return 1;
            ntext++;
        }
    }

    f = !strcmp(outname, "-") ? stdout : fopen(outname, "wb");
    if (!f) { perror(outname); return 1; }
    if (raw) {
        fwrite(all, 1, (size_t)nall, f);
    } else {
        unsigned char *wav;
        long n = wsp_make_wav(all, nall, wsp_get_sample_rate(e), &wav);
        if (n < 0) return 1;
        fwrite(wav, 1, (size_t)n, f);
        wsp_free(wav);
    }
    if (f != stdout) fclose(f);
    fprintf(stderr, "wspsay: %d utterance(s), %ld samples at %ld Hz\n", ntext, nall, wsp_get_sample_rate(e));
    free(all);
    wsp_destroy(e);
    return 0;
}
