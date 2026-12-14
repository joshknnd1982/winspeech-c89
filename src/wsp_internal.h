/* wsp_internal.h - private declarations shared by the WinSpeech engine modules. */
#ifndef WSP_INTERNAL_H
#define WSP_INTERNAL_H

/* Sign-extend a byte value (0..255) the way the original's MOVSX does. */
#define SX(c) (((int)((c) & 0xff) ^ 0x80) - 0x80)

/* Value of the original's C-runtime _ctype entry for a (signed) char. */
int wsp_ctype(int c);

/* Letter-to-sound rules + stress assignment (wsp_lts.c).
 * `w` is modified in place (upper-cased, cleaned). */
void wsp_lts(unsigned char *w, unsigned char *out);

#endif
