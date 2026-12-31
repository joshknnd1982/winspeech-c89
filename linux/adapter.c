/* SPDX-License-Identifier: MIT
 * adapter.c: WinSpeech 3.0N for the shared Speech Dispatcher module (sd_engine.c).
 * This licence covers the files in linux/ only, not the engine. */
#include "../nvda/dll/wspdll.c"
#include <stdio.h>
#include "sd_engine.h"

const char *const sdm_name = "winspeech";
const int sdm_charset = SDM_ASCII;
const int sdm_max_chunk = 1000;          /* the engine drops text past about 2400 characters */
const int sdm_gap_ms = 0;                /* its sentences bring their own pauses */
static WsdHandle *h;

const SdmVoice *sdm_voices(int *n)
{
    static const SdmVoice v[] = { { "WinSpeech", "en-US", "none", 'm' } };
    *n = 1;
    return v;
}
int sdm_rate(void) { return (int)wsd_output_rate(); }
int sdm_open(const char *dir, char *err, int size)
{
    (void)dir;
    h = wsd_open(1);
    if (!h) snprintf(err, (size_t)size, "WinSpeech did not start");
    return h ? 0 : -1;
}
static int scale(int p) { return (p * 255 + 50) / 100; }     /* as in the NVDA add-on */
int sdm_speak(const char *text, const SdmParams *p, const int *offs, const int *ids, int n)
{
    return wsd_speak_marked(h, text, WSP_FLAG_QUIET_PUNCT, scale(p->rate), scale(p->pitch), p->volume,
                            sdm_out, NULL, offs, ids, n);
}
void sdm_abort(void) { if (h) wsd_abort(h); }
