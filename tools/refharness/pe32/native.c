/* the same, with the native (Linux) build of the DLL sources */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef int (*CB)(void *, const short *, int, int);
void *wsd_open(int); int wsd_speak_marked(void *, const char *, long, int, int, int, CB, void *, const int *, const int *, int);
static unsigned long crc_t[256];
static unsigned long crc(unsigned long c, const unsigned char *p, long n) { while (n--) c = crc_t[(c ^ *p++) & 255] ^ (c >> 8); return c; }
static unsigned long acrc; static long nsamp; static char marks[8192]; static int mlen;
static int cb(void *u, const short *s, int n, int m) { (void)u; if (n > 0) { acrc = crc(acrc, (const unsigned char *)s, n * 2L); nsamp += n; } else mlen += sprintf(marks + mlen, " %d@%ld", m, nsamp); return 0; }
int main(void)
{
    static char line[1 << 16]; unsigned i, k; int offs[64], vals[64]; void *h; long fl; int t, p, v, r;
    for (i = 0; i < 256; i++) { unsigned long c = i; for (k = 0; k < 8; k++) c = c & 1 ? 0xedb88320UL ^ (c >> 1) : c >> 1; crc_t[i] = c; }
    h = wsd_open(1); srand(9);
    while (fgets(line, sizeof line, stdin)) {
        int len, nm;
        line[strcspn(line, "\n")] = 0; len = (int)strlen(line);
        nm = len ? rand() % 12 : 0;
        for (i = 0; i < (unsigned)nm; i++) offs[i] = rand() % (len + 2);
        for (i = 1; i < (unsigned)nm; i++) { k = i; while (k > 0 && offs[k - 1] > offs[k]) { int x = offs[k]; offs[k] = offs[k - 1]; offs[k - 1] = x; k--; } }
        for (i = 0; i < (unsigned)nm; i++) vals[i] = i;
        fl = (rand() & 1 ? 2 : 0) | (rand() & 1 ? 0x10000 : 0) | (rand() % 5 == 0 ? 0x200 : 0);
        t = rand() % 256; p = rand() % 256; v = rand() % 101;
        acrc = 0xffffffffUL; nsamp = 0; mlen = 0; marks[0] = 0;
        r = wsd_speak_marked(h, line, fl, t, p, v, cb, 0, offs, vals, nm);
        printf("%d %ld %08lx%s\n", r, nsamp, acrc ^ 0xffffffffUL, marks);
    }
    return 0;
}
