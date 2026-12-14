/* ref2: batch-run the original DLL.
 * usage: ref2 MODE [flags] [tempo] < records   (records separated by '\n')
 * MODE t: Text2Buf slot 0, output [u32 len][pcm]
 *      w: wordToPhonicDebug, output [u32 len][phonemes]
 *      p: Phonic2Wave (record = hex phonemes), output [u32 len][pcm]
 * env NOGEN=1: do not load GENERAL user dictionary */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "harness.h"
#ifndef WSPDIR
#define WSPDIR "orig"   /* directory holding WSPLIB20.DL_, USENM11A.WS_, GENERAL.WS_ */
#endif
#define A(p) ((uint32_t)(uintptr_t)(p))
#define P(a) ((void*)(uintptr_t)(a))
static void outrec(const void *d, uint32_t n) { fwrite(&n, 4, 1, stdout); fwrite(d, 1, n, stdout); }
int main(int argc, char **argv)
{
    uint32_t a[5], voice, n, flags = argc > 2 ? strtoul(argv[2], 0, 0) : 0;
    char mode = argv[1][0];
    static char line[1 << 20];
    char *txt;
    if (h_init(WSPDIR "/WSPLIB20.DL_")) return 1;
    a[0] = 0x1234; a[1] = A(strcpy(h_alloc(256), WSPDIR "/USENM11A.WS_"));
    voice = call32(h_export("OpenSpeech"), 2, a);
    if (!getenv("NOGEN")) {
        a[0] = A(strcpy(h_alloc(256), WSPDIR "/GENERAL.WS_"));
        n = call32(h_export("LoadDictionary"), 1, a);
        if (n) fprintf(stderr, "LoadDictionary -> %u\n", n);
    }
    if (argc > 3) { a[0] = strtoul(argv[3], 0, 0); call32(h_export("SetTempo"), 1, a); }
    txt = h_alloc(1 << 20);
    while (fgets(line, sizeof line, stdin)) {
        size_t l = strlen(line);
        if (l && line[l - 1] == '\n') line[--l] = 0;
        if (mode == 't') {
            strcpy(txt, line);
            a[0] = 0; a[1] = voice; a[2] = A(txt); a[3] = flags; a[4] = 0;
            n = call32(h_export("Text2Buf"), 5, a);
            if (n == 0xDEADDEADu) { uint32_t m = 0xffffffffu; fwrite(&m, 4, 1, stdout); fflush(stdout); continue; }
            if ((int)n < 0) { fprintf(stderr, "err %d\n", (int)n); n = 0; }
            outrec(P(*(uint32_t *)P(0x10026d28)), n);
        } else if (mode == 'w') {
            char *ph = h_alloc(4096);
            strcpy(txt, line);
            a[0] = A(txt); a[1] = A(ph);
            if (call32(h_export("wordToPhonicDebug"), 2, a) == 0xDEADDEADu) { uint32_t m = 0xffffffffu; fwrite(&m, 4, 1, stdout); fflush(stdout); h_free(ph); continue; }
            outrec(ph, strlen(ph));
            h_free(ph);
        } else if (mode == 'p') {
            size_t i;
            for (i = 0; 2 * i < l; i++) { unsigned v; sscanf(line + 2 * i, "%2x", &v); txt[i] = (char)v; }
            txt[i] = 0;
            a[0] = 0; a[1] = voice; a[2] = A(txt);
            n = call32(h_export("Phonic2Wave"), 3, a);
            if (n) fprintf(stderr, "p2w err %d\n", (int)n);
            outrec(P(*(uint32_t *)P(0x10026d28)), *(uint32_t *)P(0x100289b8));
        }
        fflush(stdout);
    }
    return 0;
}
