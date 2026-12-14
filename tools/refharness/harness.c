/* Reference harness: runs the original 32-bit WSPLIB20.DLL on x86-64 Linux by
 * switching to IA-32 compatibility mode. Win32 imports are trapped with HLT and
 * emulated in the SIGSEGV handler. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <signal.h>
#include <setjmp.h>
#include <ucontext.h>
#include <sys/mman.h>
#include <fcntl.h>
#include <unistd.h>
#include <strings.h>
#include <ctype.h>
#include "harness.h"

#define STUB_BASE 0x0F000000u
#define ENTRY_STUB (STUB_BASE + 0x8000)
#define RET_MAGIC (STUB_BASE + 0x8100)
#define STACK_BASE 0x30000000u
#define STACK_SIZE 0x100000u

typedef uint32_t u32;
static uint8_t *img;
static u32 imgbase, imgsize;

typedef u32 (*apifn)(u32 *args);
struct api { const char *dll, *name; int nargs; apifn fn; };

static sigjmp_buf jb;
static volatile int entering;
static u32 g_target, g_esp, g_eax;
static int trace = 0;

#define P(a) ((void*)(uintptr_t)(a))
#define A(p) ((u32)(uintptr_t)(p))

/* ---------- memory ---------- */
static void *alloc32(u32 n, int zero)
{
    size_t tot = ((size_t)n + 16 + 4095) & ~(size_t)4095;
    uint8_t *p = mmap(NULL, tot, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
    if (p == MAP_FAILED) { perror("mmap32"); exit(1); }
    (void)zero;
    *(u32 *)p = n; *(u32 *)(p + 4) = (u32)tot; *(u32 *)(p + 8) = 0x474c4f42;
    return p + 16;
}
static void free32(void *q)
{
    uint8_t *p;
    if (!q) return;
    p = (uint8_t *)q - 16;
    if (*(u32 *)(p + 8) != 0x474c4f42) { fprintf(stderr, "bad free %p\n", q); return; }
    *(u32 *)(p + 8) = 0;
    munmap(p, *(u32 *)(p + 4));
}
static u32 size32(void *q) { return q ? *(u32 *)((uint8_t *)q - 16) : 0; }
static void *realloc32(void *q, u32 n)
{
    void *r = alloc32(n, 1);
    if (q) { u32 o = size32(q); memcpy(r, q, o < n ? o : n); free32(q); }
    return r;
}

/* ---------- API implementations ---------- */
static u32 last_error;
static u32 tls[64]; static int tlsn;
static char *cmdline, *envA; static uint16_t *envW;
static char modname[] = "C:\\WINDOWS\\SYSTEM\\WSPLIB20.DLL";

static u32 a_zero(u32 *a) { (void)a; return 0; }
static u32 a_one(u32 *a) { (void)a; return 1; }
static u32 a_GetVersion(u32 *a) { (void)a; return 0xC0000004; /* Win95 */ }
static u32 a_GlobalAlloc(u32 *a) { return A(alloc32(a[1] ? a[1] : 1, 1)); }
static u32 a_GlobalFree(u32 *a) { free32(P(a[0])); return 0; }
static u32 a_GlobalLock(u32 *a) { return a[0]; }
static u32 a_GlobalUnlock(u32 *a) { (void)a; return 0; }
static u32 a_GlobalSize(u32 *a) { return size32(P(a[0])); }
static u32 a_GlobalReAlloc(u32 *a) { return A(realloc32(P(a[0]), a[1])); }
static u32 a_lopen(u32 *a) { int fd = open((char *)P(a[0]), O_RDONLY); if (trace) fprintf(stderr, "_lopen(%s)=%d\n", (char*)P(a[0]), fd); return fd < 0 ? 0xffffffff : (u32)fd; }
static u32 a_hread(u32 *a) { long r = read((int)a[0], P(a[1]), a[2]); return r < 0 ? 0xffffffff : (u32)r; }
static u32 a_lclose(u32 *a) { close((int)a[0]); return 0; }
static u32 a_GetLastError(u32 *a) { (void)a; return last_error; }
static u32 a_SetLastError(u32 *a) { last_error = a[0]; return 0; }
static u32 a_GetEnvironmentStrings(u32 *a) { (void)a; return A(envA); }
static u32 a_GetEnvironmentStringsW(u32 *a) { (void)a; return A(envW); }
static u32 a_GetACP(u32 *a) { (void)a; return 1252; }
static u32 a_GetOEMCP(u32 *a) { (void)a; return 437; }
static u32 a_GetCPInfo(u32 *a) { uint8_t *p = P(a[1]); memset(p, 0, 20); *(u32 *)p = 1; p[4] = '?'; return 1; }
static u32 a_GetModuleFileNameA(u32 *a) { u32 n = a[2]; strncpy(P(a[1]), modname, n); return (u32)strlen(modname); }
static u32 a_HeapCreate(u32 *a) { (void)a; return 0x00AB0000; }
static u32 a_HeapAlloc(u32 *a) { return A(alloc32(a[2] ? a[2] : 1, 1)); }
static u32 a_HeapFree(u32 *a) { free32(P(a[2])); return 1; }
static u32 a_GetCommandLineA(u32 *a) { (void)a; return A(cmdline); }
static u32 a_GetStartupInfoA(u32 *a) { memset(P(a[0]), 0, 68); *(u32 *)P(a[0]) = 68; return 0; }
static u32 a_TlsAlloc(u32 *a) { (void)a; return (u32)tlsn++; }
static u32 a_TlsSetValue(u32 *a) { tls[a[0]] = a[1]; return 1; }
static u32 a_TlsGetValue(u32 *a) { return tls[a[0]]; }
static u32 a_GetCurrentThreadId(u32 *a) { (void)a; return 1; }
static u32 a_GetStdHandle(u32 *a) { return (u32)(-(int32_t)a[0] - 10) + 0x100; }
static u32 a_GetFileType(u32 *a) { (void)a; return 2; /* char */ }
static u32 a_SetHandleCount(u32 *a) { return a[0]; }
static u32 a_WriteFile(u32 *a) { fwrite(P(a[1]), 1, a[2], stderr); if (a[3]) *(u32 *)P(a[3]) = a[2]; return 1; }
static u32 a_ExitProcess(u32 *a) { fprintf(stderr, "ExitProcess(%u)\n", a[0]); exit(3); }
static u32 a_GetModuleHandleA(u32 *a) { (void)a; return 0; }
static u32 a_GetProcAddress(u32 *a) { (void)a; return 0; }
static u32 a_LoadLibraryA(u32 *a) { (void)a; return 0; }
static u32 a_MultiByteToWideChar(u32 *a)
{ /* cp, flags, src, srclen, dst, dstlen */
    uint8_t *s = P(a[2]); int n = (int)a[3]; uint16_t *d = P(a[4]); int dn = (int)a[5], i;
    if (n < 0) n = (int)strlen((char *)s) + 1;
    if (!dn) return (u32)n;
    for (i = 0; i < n && i < dn; i++) d[i] = s[i];
    return (u32)i;
}
static u32 a_WideCharToMultiByte(u32 *a)
{
    uint16_t *s = P(a[2]); int n = (int)a[3]; uint8_t *d = P(a[4]); int dn = (int)a[5], i;
    if (n < 0) { n = 0; while (s[n]) n++; n++; }
    if (!dn) return (u32)n;
    for (i = 0; i < n && i < dn; i++) d[i] = (uint8_t)s[i];
    return (u32)i;
}
static u32 a_GetStringTypeA(u32 *a)
{ /* lcid, type, src, n, out */
    uint8_t *s = P(a[2]); int n = (int)a[3], i; uint16_t *o = P(a[4]);
    if (n < 0) n = (int)strlen((char *)s) + 1;
    for (i = 0; i < n; i++) {
        int c = s[i]; uint16_t t = 0;
        if (c >= 'A' && c <= 'Z') t |= 0x101; if (c >= 'a' && c <= 'z') t |= 0x102;
        if (c >= '0' && c <= '9') t |= 0x84; if (c == ' ' || (c >= 9 && c <= 13)) t |= 8;
        if (c < 32 || c == 127) t |= 0x20; if (c == ' ') t |= 0x40;
        if (c > 32 && c < 127 && !(t & 0x103) && !(t & 4)) t |= 0x10;
        o[i] = t;
    }
    return 1;
}
static u32 a_GetStringTypeW(u32 *a) { (void)a; return 0; }
static u32 a_LCMapStringA(u32 *a) { (void)a; return 0; }
static u32 a_LCMapStringW(u32 *a) { (void)a; return 0; }

/* resources */
static int rs_match(u32 key, u32 want)
{
    if (want < 0x10000) return !(key & 0x80000000) && key == want;
    if (!(key & 0x80000000)) return 0;
    {
        u32 rsrc = *(u32 *)(img + *(u32 *)(img + 0x3c) + 24 + 96 + 2 * 8);
        uint16_t *s = (uint16_t *)(img + rsrc + (key & 0x7fffffff));
        const char *w = P(want); int i, l = s[0];
        if (want && ((char*)P(want))[0] == '#') return 0;
        for (i = 0; i < l; i++) if (!w[i] || tolower(w[i]) != tolower(s[1 + i])) return 0;
        return w[l] == 0;
    }
}
static u32 rs_find(u32 dir, u32 want)
{
    u32 rsrc = *(u32 *)(img + *(u32 *)(img + 0x3c) + 24 + 96 + 2 * 8);
    uint8_t *d = img + rsrc + dir;
    int n = *(uint16_t *)(d + 12) + *(uint16_t *)(d + 14), i;
    for (i = 0; i < n; i++) {
        u32 k = *(u32 *)(d + 16 + 8 * i), o = *(u32 *)(d + 20 + 8 * i);
        if (want == 0xffffffff || rs_match(k, want)) return o;
    }
    return 0xffffffff;
}
static u32 a_FindResourceA(u32 *a)
{ /* hmod, name, type */
    u32 rsrc = *(u32 *)(img + *(u32 *)(img + 0x3c) + 24 + 96 + 2 * 8);
    u32 t = rs_find(0, a[2]), n, l;
    if (trace) fprintf(stderr, "FindResource(%s,%s)\n", a[1] > 0xffff ? (char*)P(a[1]) : "#", a[2] > 0xffff ? (char*)P(a[2]) : "#");
    if (t == 0xffffffff) return 0;
    n = rs_find(t & 0x7fffffff, a[1]);
    if (n == 0xffffffff) return 0;
    l = rs_find(n & 0x7fffffff, 0xffffffff);
    return imgbase + rsrc + l;
}
static u32 a_LoadResource(u32 *a) { return a[1] ? imgbase + *(u32 *)P(a[1]) : 0; }
static u32 a_LockResource(u32 *a) { return a[0]; }

/* USER32 */
static u32 wndproc;
static u32 a_RegisterClassA(u32 *a) { wndproc = *(u32 *)((uint8_t *)P(a[0]) + 4); return 0xC001; }
static u32 a_CreateWindowExA(u32 *a) { (void)a; return 0x5678; }
static u32 a_GetDesktopWindow(u32 *a) { (void)a; return 0x1234; }
static u32 a_LoadCursorA(u32 *a) { (void)a; return 0x99; }
/* WINMM */
static u32 a_waveOutGetVolume(u32 *a) { if (a[1]) *(u32 *)P(a[1]) = 0x80008000; return 0; }
static u32 a_mmerr(u32 *a) { (void)a; return 2; }


/* MSVCRT (cdecl) */
static u32 c_malloc(u32 *a) { return A(alloc32(a[0] ? a[0] : 1, 1)); }
static u32 c_calloc(u32 *a) { return A(alloc32(a[0] * a[1] ? a[0] * a[1] : 1, 1)); }
static u32 c_realloc(u32 *a) { return A(realloc32(P(a[0]), a[1])); }
static u32 c_free(u32 *a) { free32(P(a[0])); return 0; }
static u32 c_memcpy(u32 *a) { memcpy(P(a[0]), P(a[1]), a[2]); return a[0]; }
static u32 c_memmove(u32 *a) { memmove(P(a[0]), P(a[1]), a[2]); return a[0]; }
static u32 c_memset(u32 *a) { memset(P(a[0]), (int)a[1], a[2]); return a[0]; }
static u32 c_memcmp(u32 *a) { return (u32)memcmp(P(a[0]), P(a[1]), a[2]); }
static u32 c_strlen(u32 *a) { return (u32)strlen(P(a[0])); }
static u32 c_strcpy(u32 *a) { strcpy(P(a[0]), P(a[1])); return a[0]; }
static u32 c_strcat(u32 *a) { strcat(P(a[0]), P(a[1])); return a[0]; }
static u32 c_strncpy(u32 *a) { strncpy(P(a[0]), P(a[1]), a[2]); return a[0]; }
static u32 c_strncmp(u32 *a) { return (u32)strncmp(P(a[0]), P(a[1]), a[2]); }
static u32 c_strcmp(u32 *a) { return (u32)strcmp(P(a[0]), P(a[1])); }
u32 (*h_callback)(u32 *args);
static u32 c_cb(u32 *a) { return h_callback ? h_callback(a) : 0; }

static struct api apis[] = {
#define K(n, c, f) { "KERNEL32.dll", n, c, f }
    K("GetVersion", 0, a_GetVersion), K("LoadResource", 2, a_LoadResource), K("FindResourceA", 3, a_FindResourceA),
    K("FreeResource", 1, a_one), K("GlobalFree", 1, a_GlobalFree), K("GlobalUnlock", 1, a_GlobalUnlock),
    K("GlobalLock", 1, a_GlobalLock), K("GlobalSize", 1, a_GlobalSize), K("GlobalAlloc", 2, a_GlobalAlloc),
    K("_lclose", 1, a_lclose), K("_hread", 3, a_hread), K("GlobalReAlloc", 3, a_GlobalReAlloc), K("_lopen", 2, a_lopen),
    K("GetLastError", 0, a_GetLastError), K("GetProcAddress", 2, a_GetProcAddress), K("GetModuleHandleA", 1, a_GetModuleHandleA),
    K("FreeEnvironmentStringsW", 1, a_one), K("GetEnvironmentStrings", 0, a_GetEnvironmentStrings), K("FreeEnvironmentStringsA", 1, a_one),
    K("GetOEMCP", 0, a_GetOEMCP), K("GetACP", 0, a_GetACP), K("GetCPInfo", 2, a_GetCPInfo), K("GetModuleFileNameA", 3, a_GetModuleFileNameA),
    K("DeleteCriticalSection", 1, a_zero), K("LCMapStringW", 6, a_LCMapStringW), K("LCMapStringA", 6, a_LCMapStringA),
    K("SetFilePointer", 4, a_zero), K("SetStdHandle", 2, a_one), K("CloseHandle", 1, a_one), K("FlushFileBuffers", 1, a_one),
    K("LoadLibraryA", 1, a_LoadLibraryA), K("HeapFree", 3, a_HeapFree), K("LeaveCriticalSection", 1, a_zero),
    K("EnterCriticalSection", 1, a_zero), K("InitializeCriticalSection", 1, a_zero), K("HeapAlloc", 3, a_HeapAlloc),
    K("WriteFile", 5, a_WriteFile), K("GetEnvironmentStringsW", 0, a_GetEnvironmentStringsW), K("GetCommandLineA", 0, a_GetCommandLineA),
    K("GetStartupInfoA", 1, a_GetStartupInfoA), K("GetStringTypeA", 5, a_GetStringTypeA), K("LockResource", 1, a_LockResource),
    K("GetCurrentThreadId", 0, a_GetCurrentThreadId), K("TlsSetValue", 2, a_TlsSetValue), K("TlsAlloc", 0, a_TlsAlloc),
    K("TlsFree", 1, a_one), K("SetLastError", 1, a_SetLastError), K("TlsGetValue", 1, a_TlsGetValue), K("ExitProcess", 1, a_ExitProcess),
    K("HeapCreate", 3, a_HeapCreate), K("WideCharToMultiByte", 8, a_WideCharToMultiByte), K("GetStringTypeW", 4, a_GetStringTypeW),
    K("MultiByteToWideChar", 6, a_MultiByteToWideChar), K("GetFileType", 1, a_GetFileType), K("HeapDestroy", 1, a_one),
    K("SetHandleCount", 1, a_SetHandleCount), K("GetStdHandle", 1, a_GetStdHandle),
#define U(n, c, f) { "USER32.dll", n, c, f }
    U("SetCursor", 1, a_zero), U("GetDesktopWindow", 0, a_GetDesktopWindow), U("DefWindowProcA", 4, a_zero),
    U("SetTimer", 4, a_one), U("PostMessageA", 4, a_one), U("KillTimer", 2, a_one), U("CreateWindowExA", 12, a_CreateWindowExA),
    U("DestroyWindow", 1, a_one), U("LoadCursorA", 2, a_LoadCursorA), U("RegisterClassA", 1, a_RegisterClassA),
#define W(n, c, f) { "WINMM.dll", n, c, f }
    W("waveOutReset", 1, a_zero), W("waveOutRestart", 1, a_zero), W("waveOutPause", 1, a_zero),
    W("waveOutGetVolume", 2, a_waveOutGetVolume), W("waveOutGetPosition", 3, a_mmerr), W("waveOutOpen", 6, a_mmerr),
    W("waveOutPrepareHeader", 3, a_mmerr), W("waveOutWrite", 3, a_mmerr), W("waveOutUnprepareHeader", 3, a_zero),
    W("waveOutClose", 1, a_zero), W("waveOutGetNumDevs", 0, a_zero), W("waveOutGetDevCapsA", 3, a_mmerr),
    W("waveOutSetVolume", 2, a_zero), W("auxGetNumDevs", 0, a_zero), W("auxGetDevCapsA", 3, a_mmerr), W("auxSetVolume", 2, a_zero),
#define C(n, f) { "msvcrt.dll", n, 0, f }
    C("malloc", c_malloc), C("calloc", c_calloc), C("realloc", c_realloc), C("free", c_free),
    C("memcpy", c_memcpy), C("memmove", c_memmove), C("memset", c_memset), C("memcmp", c_memcmp),
    C("strlen", c_strlen), C("strcpy", c_strcpy), C("strcat", c_strcat), C("strncpy", c_strncpy),
    C("strncmp", c_strncmp), C("strcmp", c_strcmp), C("<callback>", c_cb),
    { 0, 0, 0, 0 }
};
u32 h_callback_addr(void) { int k; for (k = 0; apis[k].dll; k++) if (!strcmp(apis[k].name, "<callback>")) return STUB_BASE + 4 * (u32)k; return 0; }
#define NAPI ((int)(sizeof(apis) / sizeof(apis[0])) - 1)

static void handler(int sig, siginfo_t *si, void *ctx)
{
    ucontext_t *uc = ctx;
    greg_t *g = uc->uc_mcontext.gregs;
    u32 rip = (u32)g[REG_RIP];
    (void)si;
    if (entering) {
        entering = 0;
        g[REG_RIP] = ENTRY_STUB;
        g[REG_RSP] = g_esp;
        g[REG_RAX] = g_target;
        g[REG_CSGSFS] = (g[REG_CSGSFS] & ~(greg_t)0xffff) | 0x23;
        g[REG_CSGSFS] = (g[REG_CSGSFS] & ~((greg_t)0xffff << 48)) | ((greg_t)0x2b << 48);
        uc->uc_flags |= 0x2 | 0x4;
        return;
    }
    if (rip == RET_MAGIC) {
        g_eax = (u32)g[REG_RAX];
        siglongjmp(jb, 1);
    }
    if (rip >= STUB_BASE && rip < STUB_BASE + 4 * NAPI) {
        struct api *ap = &apis[(rip - STUB_BASE) / 4];
        u32 esp = (u32)g[REG_RSP];
        u32 ret = *(u32 *)P(esp), r;
        if (trace) fprintf(stderr, "API %s\n", ap->name);
        r = ap->fn((u32 *)P(esp + 4));
        g[REG_RAX] = r;
        g[REG_RIP] = ret;
        g[REG_RSP] = esp + 4 + 4 * (u32)ap->nargs;
        return;
    }
    if (getenv("HSURVIVE")) { g_eax = 0xDEADDEADu; siglongjmp(jb, 1); }
    fprintf(stderr, "fault sig %d at eip=%08x esp=%08x addr=%p eax=%08x ecx=%08x edx=%08x ebx=%08x esi=%08x edi=%08x ebp=%08x\n", sig, rip,
            (u32)g[REG_RSP], si->si_addr, (u32)g[REG_RAX], (u32)g[REG_RCX], (u32)g[REG_RDX], (u32)g[REG_RBX], (u32)g[REG_RSI], (u32)g[REG_RDI], (u32)g[REG_RBP]);
    _exit(2);
}

u32 call32(u32 fn, int n, const u32 *args)
{
    u32 *sp = P(STACK_BASE + STACK_SIZE - 64);
    int i;
    for (i = n - 1; i >= 0; i--) *--sp = args[i];
    *--sp = RET_MAGIC;
    g_target = fn; g_esp = A(sp);
    if (sigsetjmp(jb, 1) == 0) {
        entering = 1;
        __asm__ volatile("hlt");
        fprintf(stderr, "should not get here\n"); exit(1);
    }
    return g_eax;
}

u32 h_export(const char *name)
{
    u32 ed = *(u32 *)(img + *(u32 *)(img + 0x3c) + 24 + 96);
    u32 nn = *(u32 *)(img + ed + 24), *names = (u32 *)(img + *(u32 *)(img + ed + 32));
    uint16_t *ords = (uint16_t *)(img + *(u32 *)(img + ed + 36));
    u32 *funcs = (u32 *)(img + *(u32 *)(img + ed + 28));
    u32 i;
    for (i = 0; i < nn; i++) if (!strcmp((char *)img + names[i], name)) return imgbase + funcs[ords[i]];
    fprintf(stderr, "no export %s\n", name); exit(1);
}

void *h_alloc(u32 n) { return alloc32(n, 1); }
void h_free(void *p) { free32(p); }
u32 h_size(void *p) { return size32(p); }

int h_init(const char *dllpath)
{
    FILE *f = fopen(dllpath, "rb");
    uint8_t *file; long fl; u32 pe, nsec, i, opt;
    struct sigaction sa; stack_t ss;
    if (!f) { perror(dllpath); return -1; }
    fseek(f, 0, SEEK_END); fl = ftell(f); fseek(f, 0, SEEK_SET);
    file = malloc(fl); if (fread(file, 1, fl, f) != (size_t)fl) return -1; fclose(f);
    pe = *(u32 *)(file + 0x3c);
    nsec = *(uint16_t *)(file + pe + 6); opt = *(uint16_t *)(file + pe + 20);
    imgbase = *(u32 *)(file + pe + 24 + 28); imgsize = *(u32 *)(file + pe + 24 + 56);
    img = mmap(P(imgbase), imgsize, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    if (img != P(imgbase)) { perror("mmap img"); return -1; }
    memcpy(img, file, *(u32 *)(file + pe + 24 + 60));
    for (i = 0; i < nsec; i++) {
        uint8_t *s = file + pe + 24 + opt + 40 * i;
        u32 va = *(u32 *)(s + 12), rs = *(u32 *)(s + 16), ro = *(u32 *)(s + 20);
        memcpy(img + va, file + ro, rs);
    }
    free(file);
    /* stubs */
    if (mmap(P(STUB_BASE), 0x10000, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) != P(STUB_BASE)) return -1;
    memset(P(STUB_BASE), 0xf4, 0x10000);
    {
        static const uint8_t es[] = { 0x6a, 0x2b, 0x1f, 0x6a, 0x2b, 0x07, 0xfc, 0xff, 0xe0 };
        memcpy(P(ENTRY_STUB), es, sizeof es);
    }
    if (mmap(P(STACK_BASE), STACK_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) != P(STACK_BASE)) return -1;
    /* imports */
    {
        u32 idir = *(u32 *)(img + pe + 24 + 96 + 8);
        uint8_t *d;
        for (d = img + idir; *(u32 *)(d + 12); d += 20) {
            const char *dll = (char *)img + *(u32 *)(d + 12);
            u32 *ilt = (u32 *)(img + (*(u32 *)d ? *(u32 *)d : *(u32 *)(d + 16)));
            u32 *iat = (u32 *)(img + *(u32 *)(d + 16));
            for (; *ilt; ilt++, iat++) {
                const char *nm = (char *)img + *ilt + 2; int k;
                for (k = 0; k < NAPI; k++) if (!strcasecmp(apis[k].dll, dll) && !strcmp(apis[k].name, nm)) break;
                if (k == NAPI) { fprintf(stderr, "unresolved %s!%s\n", dll, nm); return -1; }
                *iat = STUB_BASE + 4 * (u32)k;
            }
        }
    }
    cmdline = alloc32(64, 1); strcpy(cmdline, "WSPEECH.EXE");
    envA = alloc32(16, 1); envW = alloc32(16, 1);
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = handler; sa.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_NODEFER;
    sigaction(SIGSEGV, &sa, NULL); sigaction(SIGILL, &sa, NULL); sigaction(SIGBUS, &sa, NULL);
    sigaction(SIGFPE, &sa, NULL); sigaction(SIGTRAP, &sa, NULL);
    ss.ss_sp = malloc(1 << 20); ss.ss_size = 1 << 20; ss.ss_flags = 0;
    sigaltstack(&ss, NULL);
    trace = getenv("HTRACE") != NULL;
    {
        u32 args[3]; u32 r;
        args[0] = imgbase; args[1] = 1; args[2] = 0;
        r = call32(imgbase + *(u32 *)(img + pe + 24 + 16), 3, args);
        if (!r) { fprintf(stderr, "DllMain failed\n"); return -1; }
    }
    return 0;
}
