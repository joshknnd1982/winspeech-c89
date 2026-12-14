/* run the add-on's 32-bit Windows winspeech.dll and print a digest per record */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "harness.h"
#define A(p) ((uint32_t)(uintptr_t)(p))
#define P(a) ((void*)(uintptr_t)(a))
static unsigned long crc_t[256];
static unsigned long crc(unsigned long c, const unsigned char *p, long n) { while (n--) c = crc_t[(c ^ *p++) & 255] ^ (c >> 8); return c; }
static unsigned long acrc; static long nsamp; static char marks[8192]; static int mlen;
static uint32_t cb(uint32_t *a)
{   /* (user, samples, count, mark) */
    int n = (int)a[2];
    if (n > 0) { acrc = crc(acrc, P(a[1]), n * 2L); nsamp += n; }
    else mlen += sprintf(marks + mlen, " %d@%ld", (int)a[3], nsamp);
    return 0;
}
int main(int argc, char **argv)
{
    static char line[1 << 16]; uint32_t h, a[11], fn, i, k; uint32_t *offs, *vals; char *txt;
    for (i = 0; i < 256; i++) { unsigned long c = i; for (k = 0; k < 8; k++) c = c & 1 ? 0xedb88320UL ^ (c >> 1) : c >> 1; crc_t[i] = c; }
    if (h_init(argv[1])) return 1;
    h_callback = cb;
    a[0] = 1; h = call32(h_export("wsd_open"), 1, a);
    fn = h_export("wsd_speak_marked");
    txt = h_alloc(1 << 16); offs = h_alloc(4 * 64); vals = h_alloc(4 * 64);
    srand(9);
    while (fgets(line, sizeof line, stdin)) {
        int len, nm;
        line[strcspn(line, "\n")] = 0; len = (int)strlen(line); strcpy(txt, line);
        nm = len ? rand() % 12 : 0;
        for (i = 0; i < (uint32_t)nm; i++) offs[i] = (uint32_t)(rand() % (len + 2));
        for (i = 1; i < (uint32_t)nm; i++) { k = i; while (k > 0 && offs[k - 1] > offs[k]) { uint32_t t = offs[k]; offs[k] = offs[k - 1]; offs[k - 1] = t; k--; } }
        for (i = 0; i < (uint32_t)nm; i++) vals[i] = i;
        a[0] = h; a[1] = A(txt); a[2] = (rand() & 1 ? 2 : 0) | (rand() & 1 ? 0x10000 : 0) | (rand() % 5 == 0 ? 0x200 : 0);
        a[3] = rand() % 256; a[4] = rand() % 256; a[5] = rand() % 101; a[6] = h_callback_addr(); a[7] = 0;
        a[8] = A(offs); a[9] = A(vals); a[10] = (uint32_t)nm;
        acrc = 0xffffffffUL; nsamp = 0; mlen = 0; marks[0] = 0;
        k = call32(fn, 11, a);
        printf("%d %ld %08lx%s\n", (int)k, nsamp, acrc ^ 0xffffffffUL, marks);
    }
    return 0;
}
