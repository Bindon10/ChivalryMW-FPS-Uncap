/*
 * Chivalry - FPS limit fix  (v2.3)
 *
 * Handles both Medieval Warfare (CMW.exe) and Deadliest Warrior (CDW.exe).
 * Supersedes v1.0. Read this before touching anything.
 *
 * WHAT CHANGED, AND WHY
 * ---------------------
 * v1.0 removed the engine's frame limiter entirely and told users to run the
 * UNCAPFPS console command. That works, but it makes the game loop unpaced, and
 * an unpaced game loop is what causes the teleporting and packet loss people
 * reported:
 *
 *   PlayerController::ReplicateMove allocates one SavedMove per RENDERED frame.
 *   Moves only merge when acceleration matches, so while you are moving or
 *   turning nothing merges. GetFreeMove caps that list at 100, and on overflow
 *   it does not drop the oldest - it clears the ENTIRE unacknowledged history
 *   and nulls PendingMove. ClientUpdatePosition then has nothing to replay
 *   against the server's correction, so the next ClientAdjustPosition snaps
 *   your pawn with no reconciliation. In-flight moves are roughly
 *   FPS x (ping + 0.05s), so the limit is hit near 900 FPS at 60ms ping.
 *
 * v2.0 keeps the limiter ON and raises its ceiling instead, so you pick a
 * number and the engine paces to it. UNCAPFPS is no longer used and must NOT
 * be run - it turns the limiter back off, which is the thing we are avoiding.
 *
 * This tool normalises ANY prior state - clean, v1.0-patched, or partially
 * patched - because every byte window is known in both its original and its
 * modified form. Users do NOT need their .bak to switch over.
 *
 *
 * THE FOUR SITES
 * --------------
 *   netdriver-bypass        0x140463F4F   0F 84 -> 90 E9   REVERTED by v2
 *       v1.0 applied this. It makes UGameEngine::GetMaxTickRate skip the
 *       netdriver branch so it returns 0.0f, which makes the pacer's
 *       `if (rate > 0)` gate skip all limiting. That is the unpaced path.
 *
 *   netdriver-90-clamp      0x140464045   7F -> EB         REVERTED by v2
 *       Not used by v1.0, but the Python tool's other modes apply it, so it is
 *       normalised here too.
 *
 *   smoothing-120-ceiling   0x1404438D8   73 -> EB         APPLIED by v2
 *       EngineConfigValidate_ClampRates does
 *           if (120.0f < MaxSmoothedFrameRate) MaxSmoothedFrameRate = 120.0f;
 *       destroying the ini value before anything reads it.
 *
 *   pacer-120-ceiling       0x140C25BB6   76 -> EB         APPLIED by v2  *NEW*
 *       appUpdateTimeAndHandleMaxTickRate does rate = Min(rate, 120.0f) after
 *       the GetMaxTickRate vtable call. Independent of the ini - it truncates a
 *       rate arriving from any source. v1.0 did not know about this one, which
 *       is exactly why v1.0 had to disable the limiter rather than raise it:
 *       with this clamp in place, a paced cap can never exceed 120.
 *
 *
 * Build (from Linux):
 *   x86_64-w64-mingw32-gcc -O2 -s -static \
 *       -o ChivUnlock.exe chivunlock.c -lshell32 -luser32
 *
 * Test natively (Linux):  python3 test_chivunlock.py
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <ctype.h>

/*
 * The two Win32-specific helpers are isolated behind #ifdef so this exact file
 * also compiles natively on Linux, where CHIV_INI and CHIV_HZ stand in for the
 * Documents folder and the display refresh rate. That is what the test harness
 * drives - it exercises the shipped source, not a copy of it.
 */
#ifdef _WIN32
#include <windows.h>
#include <shlobj.h>
#include <tlhelp32.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#include <dirent.h>
#endif

#define VERSION "2.3"

/* --------------------------------------------------------------- SHA-256 */

typedef struct { uint32_t s[8]; uint64_t n; unsigned char b[64]; size_t bl; } sha256_t;

static const uint32_t K[64] = {
0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};

#define ROR(x,n) (((x)>>(n))|((x)<<(32-(n))))

static void sha256_block(sha256_t *c, const unsigned char *p) {
    uint32_t w[64], a,b,cc,d,e,f,g,h,t1,t2; int i;
    for (i = 0; i < 16; i++)
        w[i] = (uint32_t)p[i*4]<<24 | (uint32_t)p[i*4+1]<<16 | (uint32_t)p[i*4+2]<<8 | p[i*4+3];
    for (; i < 64; i++) {
        uint32_t s0 = ROR(w[i-15],7) ^ ROR(w[i-15],18) ^ (w[i-15]>>3);
        uint32_t s1 = ROR(w[i-2],17) ^ ROR(w[i-2],19)  ^ (w[i-2]>>10);
        w[i] = w[i-16] + s0 + w[i-7] + s1;
    }
    a=c->s[0];b=c->s[1];cc=c->s[2];d=c->s[3];e=c->s[4];f=c->s[5];g=c->s[6];h=c->s[7];
    for (i = 0; i < 64; i++) {
        uint32_t S1 = ROR(e,6)^ROR(e,11)^ROR(e,25);
        uint32_t ch = (e&f)^((~e)&g);
        t1 = h + S1 + ch + K[i] + w[i];
        uint32_t S0 = ROR(a,2)^ROR(a,13)^ROR(a,22);
        uint32_t mj = (a&b)^(a&cc)^(b&cc);
        t2 = S0 + mj;
        h=g; g=f; f=e; e=d+t1; d=cc; cc=b; b=a; a=t1+t2;
    }
    c->s[0]+=a;c->s[1]+=b;c->s[2]+=cc;c->s[3]+=d;c->s[4]+=e;c->s[5]+=f;c->s[6]+=g;c->s[7]+=h;
}

static void sha256_init(sha256_t *c) {
    c->s[0]=0x6a09e667;c->s[1]=0xbb67ae85;c->s[2]=0x3c6ef372;c->s[3]=0xa54ff53a;
    c->s[4]=0x510e527f;c->s[5]=0x9b05688c;c->s[6]=0x1f83d9ab;c->s[7]=0x5be0cd19;
    c->n = 0; c->bl = 0;
}

static void sha256_update(sha256_t *c, const unsigned char *p, size_t n) {
    c->n += n;
    while (n) {
        size_t k = 64 - c->bl; if (k > n) k = n;
        memcpy(c->b + c->bl, p, k);
        c->bl += k; p += k; n -= k;
        if (c->bl == 64) { sha256_block(c, c->b); c->bl = 0; }
    }
}

static void sha256_final(sha256_t *c, char *out) {
    uint64_t bits = c->n * 8;
    unsigned char pad = 0x80;
    sha256_update(c, &pad, 1);
    pad = 0;
    while (c->bl != 56) sha256_update(c, &pad, 1);
    unsigned char len[8]; int i;
    for (i = 0; i < 8; i++) len[i] = (unsigned char)(bits >> (56 - i*8));
    c->n -= 8;                      /* length bytes are not message bytes */
    sha256_update(c, len, 8);
    for (i = 0; i < 8; i++) sprintf(out + i*8, "%08x", c->s[i]);
    out[64] = 0;
}

/* ------------------------------------------------------------- PE headers */
/*
 * Every site is declared by VIRTUAL address and converted here through the real
 * section table. The "file = VA - base - 0xC00" shortcut only holds inside
 * .text, and the 120.0f constant the pacer compares against lives in .rdata.
 */

#define HDRBUF 4096

typedef struct {
    unsigned long long image_base;
    int nsec;
    struct { uint32_t vaddr, vsize, raw, rsize; } sec[32];
} pe_t;

static int pe_load(FILE *f, pe_t *pe) {
    unsigned char b[HDRBUF];
    uint32_t lfanew; uint16_t nsec, sizeopt, magic;
    size_t got, opt, tbl;
    int i;

    if (fseek(f, 0, SEEK_SET) != 0) return 0;
    got = fread(b, 1, sizeof b, f);
    if (got < 0x400 || b[0] != 'M' || b[1] != 'Z') return 0;

    memcpy(&lfanew, b + 0x3C, 4);
    if (lfanew + 4 + 20 + 2 > got) return 0;
    if (memcmp(b + lfanew, "PE\0\0", 4) != 0) return 0;

    memcpy(&nsec,    b + lfanew + 4 + 2,  2);
    memcpy(&sizeopt, b + lfanew + 4 + 16, 2);
    opt = lfanew + 4 + 20;
    if (opt + 32 > got) return 0;
    memcpy(&magic, b + opt, 2);
    if (magic != 0x20B) return 0;                       /* PE32+ only */
    memcpy(&pe->image_base, b + opt + 24, 8);

    tbl = opt + sizeopt;
    if (nsec == 0 || nsec > 32) return 0;
    if (tbl + (size_t)nsec * 40 > got) return 0;

    pe->nsec = nsec;
    for (i = 0; i < nsec; i++) {
        const unsigned char *s = b + tbl + (size_t)i * 40;
        memcpy(&pe->sec[i].vsize, s + 8,  4);
        memcpy(&pe->sec[i].vaddr, s + 12, 4);
        memcpy(&pe->sec[i].rsize, s + 16, 4);
        memcpy(&pe->sec[i].raw,   s + 20, 4);
    }
    return 1;
}

/* Returns 1 and sets *out, or 0 if the VA is not backed by file data. */
static int pe_va_to_off(const pe_t *pe, unsigned long long va, long *out) {
    int i;
    if (va < pe->image_base) return 0;
    unsigned long long rva = va - pe->image_base;
    if (rva > 0xFFFFFFFFULL) return 0;
    for (i = 0; i < pe->nsec; i++) {
        uint32_t span = pe->sec[i].vsize > pe->sec[i].rsize
                      ? pe->sec[i].vsize : pe->sec[i].rsize;
        if (rva >= pe->sec[i].vaddr && rva < (unsigned long long)pe->sec[i].vaddr + span) {
            unsigned long long off = pe->sec[i].raw + (rva - pe->sec[i].vaddr);
            if (off >= (unsigned long long)pe->sec[i].raw + pe->sec[i].rsize) return 0;
            *out = (long)off;
            return 1;
        }
    }
    return 0;
}

/* ----------------------------------------------------------------- sites */

#define MAXWIN 32
#define WANT_ORIGINAL 0
#define WANT_PATCHED  1

typedef struct {
    const char        *name;
    const char        *what;
    unsigned long long edit_va;      /* VA of the first byte we change      */
    int                window_len;
    unsigned char      window[MAXWIN];   /* ORIGINAL bytes                  */
    int                index;            /* edit position within the window */
    int                new_len;
    unsigned char      newb[4];          /* PATCHED bytes                   */
    int                want;             /* target state for v2.0           */
    long               off;              /* resolved at runtime             */
} site_t;

static site_t CMW_SITES[] = {
  { "netdriver-bypass",
    "restore the engine's frame limiter (undoes the old v1.0 uncap)",
    0x140463F4FULL, 9,
    {0x48,0x85,0xC9, 0x0F,0x84,0x43,0x01,0x00,0x00},
    3, 2, {0x90,0xE9}, WANT_ORIGINAL, -1 },

  { "netdriver-90-clamp",
    "restore the netdriver's own rate clamp",
    0x140464045ULL, 9,
    {0x81,0x78,0x70,0x10,0x27,0x00,0x00, 0x7F,0x47},
    7, 1, {0xEB}, WANT_ORIGINAL, -1 },

  { "smoothing-120-ceiling",
    "stop your FPS setting being forced down to 120 when the game loads",
    0x1404438D8ULL, 19,
    {0x0F,0x2F,0x83,0x00,0x07,0x00,0x00, 0x73,0x0A,
     0xC7,0x83,0x00,0x07,0x00,0x00, 0x00,0x00,0xF0,0x42},
    7, 1, {0xEB}, WANT_PATCHED, -1 },

  { "pacer-120-ceiling",
    "stop the frame limiter itself truncating your FPS to 120",
    0x140C25BB6ULL, 22,
    {0xFF,0x90,0x80,0x02,0x00,0x00,             /* CALL [RAX+0x280]         */
     0xF3,0x0F,0x10,0x0D,0x5D,0x62,0x56,0x00,   /* MOVSS XMM1,[0x14118BE10] */
     0x0F,0x2F,0xC1,                            /* COMISS XMM0,XMM1         */
     0x76,0x03,                                 /* JBE +3                   */
     0x0F,0x28,0xC1},                           /* MOVAPS XMM0,XMM1         */
    17, 1, {0xEB}, WANT_PATCHED, -1 },
};
/*
 * Deadliest Warrior needs ONE site.
 *
 * Its config validator has no counterpart to Ceiling A - cross-referencing the
 * 120.0f literal at 0x1411AEE00 returns four readers, and unlike CMW none of
 * them is EngineConfigValidate_ClampRates. That is confirmed independently by
 * player behaviour: the community works around the cap with
 * MaxSmoothedFrameRate=-1, which only produces an effect if the ini value
 * survives config load unmodified. Nothing is clamping it.
 *
 * What -1 actually does, for the record: UE3's Clamp is
 * `X<Min ? Min : X<Max ? X : Max`, so Clamp(rate, 120, -1) falls through to Max
 * and returns -1.0f. That is negative, so it passes Min(-1, 120) untouched and
 * then fails the `0.0f < rate` gate - the unpaced path, reached sideways.
 * Patching the pacer does NOT fix that on its own; the ini has to stop saying
 * -1, which is why this tool writes it.
 */
static site_t CDW_SITES[] = {
  { "pacer-120-ceiling",
    "stop the frame limiter truncating your FPS to 120",
    0x140C13A56ULL, 22,
    {0xFF,0x90,0x80,0x02,0x00,0x00,             /* CALL [RAX+0x280]         */
     0xF3,0x0F,0x10,0x0D,0xAD,0xB3,0x59,0x00,   /* MOVSS XMM1,[0x1411AEE00] */
     0x0F,0x2F,0xC1,                            /* COMISS XMM0,XMM1         */
     0x76,0x03,                                 /* JBE +3                   */
     0x0F,0x28,0xC1},                           /* MOVAPS XMM0,XMM1         */
    17, 1, {0xEB}, WANT_PATCHED, -1 },
};

/* --------------------------------------------------------------- builds */

typedef struct {
    const char *label;
    const char *exe;              /* file name to look for                 */
    const char *docs_subdir;      /* under Documents\My Games\             */
    const char *ini_rel[4];       /* candidates below that, '/' separated  */
    const char *clean_sha;        /* stock file, reconstructed             */
    unsigned long long const_va;  /* the 120.0f the pacer compares against */
    site_t *sites;
    int nsites;
} build_t;

#ifndef CLEAN_SHA_CMW   /* overridable so the test harness can use its fixture */
#define CLEAN_SHA_CMW "bb7b1f52e49bf647e9ec24c5745d36427f725a18442355cd77335c7481facdaa"
#endif
#ifndef CLEAN_SHA_CDW
#define CLEAN_SHA_CDW "d27933af73d3d3d3af50ea527eee546cf833a7e7e2b3ec7f7541bc2e4e6a9f5c"
#endif

static build_t BUILDS[] = {
  { "Chivalry: Medieval Warfare", "CMW.exe", "Chivalry Medieval Warfare",
    { "UDKGame/Config/UDKEngine.ini", NULL, NULL, NULL },
    CLEAN_SHA_CMW, 0x14118BE10ULL,
    CMW_SITES, (int)(sizeof CMW_SITES / sizeof CMW_SITES[0]) },

  { "Chivalry: Deadliest Warrior", "CDW.exe", "Chivalry Deadliest Warrior",
    { "CDWGame/Config/CDWEngine.ini", "CDWGame/Config/UDKEngine.ini",
      "UDKGame/Config/CDWEngine.ini", NULL },
    CLEAN_SHA_CDW, 0x1411AEE00ULL,
    CDW_SITES, (int)(sizeof CDW_SITES / sizeof CDW_SITES[0]) },
};
#define NBUILD ((int)(sizeof BUILDS / sizeof BUILDS[0]))

/* Selected once in main; the rest of the file works through these. */
static const build_t *BUILD = NULL;
static site_t *SITES = NULL;
static int NSITE = 0;

/* The float the pacer clamps against. Checked so that a build whose section
 * layout shifted cannot silently pass on the byte window alone. */
static const unsigned char PACER_CONST[4] = {0x00,0x00,0xF0,0x42};   /* 120.0f */

enum { ST_ORIGINAL, ST_PATCHED, ST_UNKNOWN };

static int window_state(const unsigned char *got, const site_t *p) {
    unsigned char want[MAXWIN];
    if (memcmp(got, p->window, p->window_len) == 0) return ST_ORIGINAL;
    memcpy(want, p->window, p->window_len);
    memcpy(want + p->index, p->newb, p->new_len);
    if (memcmp(got, want, p->window_len) == 0) return ST_PATCHED;
    return ST_UNKNOWN;
}

/* Put every site back to the state it was read in - not a .bak that may be older. */
static int revert_sites(const char *path, const int *states) {
    FILE *f = fopen(path, "r+b");
    int i, ok = 1;
    if (!f) return 0;
    for (i = 0; i < NSITE; i++) {
        const unsigned char *b = states[i] == ST_ORIGINAL
                               ? SITES[i].window + SITES[i].index : SITES[i].newb;
        if (fseek(f, SITES[i].off + SITES[i].index, SEEK_SET) != 0 ||
            fwrite(b, 1, SITES[i].new_len, f) != (size_t)SITES[i].new_len) ok = 0;
    }
    if (fclose(f) != 0) ok = 0;
    return ok;
}

/* ------------------------------------------------------------------- utils */

static void hexdump(const unsigned char *b, int n) {
    int i; for (i = 0; i < n; i++) printf("%02X%s", b[i], i+1<n ? " " : "");
}

static int file_exists(const char *p) {
    FILE *f = fopen(p, "rb"); if (!f) return 0; fclose(f); return 1;
}

static int read_at(FILE *f, long off, unsigned char *buf, int n) {
    if (fseek(f, off, SEEK_SET) != 0) return 0;
    return fread(buf, 1, n, f) == (size_t)n;
}

static int copy_file(const char *src, const char *dst) {
    FILE *a = fopen(src, "rb"); if (!a) return 0;
    FILE *b = fopen(dst, "wb"); if (!b) { fclose(a); return 0; }
    unsigned char buf[65536]; size_t n; int ok = 1;
    while ((n = fread(buf, 1, sizeof buf, a)) > 0)
        if (fwrite(buf, 1, n, b) != n) { ok = 0; break; }
    fclose(a);
    if (fclose(b) != 0) ok = 0;
    return ok;
}

static int write_whole(const char *path, const char *buf, size_t n) {
    FILE *f = fopen(path, "wb");
    int ok;
    if (!f) return 0;
    ok = fwrite(buf, 1, n, f) == n;
    if (fclose(f) != 0) ok = 0;
    return ok;
}

/*
 * Read-only handling.
 *
 * Marking UDKEngine.ini read-only is a WIDELY recommended trick for UE3 games -
 * it is how you stop the game rewriting your settings on exit. So a read-only
 * ini is not a mistake to be stamped over; it is a deliberate choice, and the
 * flag gets put back after we write.
 *
 * On Windows this is a file ATTRIBUTE, not an NTFS permission, so clearing it
 * needs no elevation - which is why "run as Administrator" is the wrong advice
 * for this failure and we no longer give it.
 *
 * ro_get: 1 = read-only, 0 = writable, -1 = could not tell.
 */
static int ro_get(const char *path) {
#ifdef _WIN32
    DWORD a = GetFileAttributesA(path);
    if (a == INVALID_FILE_ATTRIBUTES) return -1;
    return (a & FILE_ATTRIBUTE_READONLY) ? 1 : 0;
#else
    struct stat st;
    if (stat(path, &st) != 0) return -1;
    return (st.st_mode & S_IWUSR) ? 0 : 1;
#endif
}

static int ro_set(const char *path, int on) {
#ifdef _WIN32
    DWORD a = GetFileAttributesA(path);
    if (a == INVALID_FILE_ATTRIBUTES) return 0;
    if (on) a |= FILE_ATTRIBUTE_READONLY;
    else    a &= ~FILE_ATTRIBUTE_READONLY;
    return SetFileAttributesA(path, a) ? 1 : 0;
#else
    struct stat st;
    if (stat(path, &st) != 0) return 0;
    if (on) st.st_mode &= ~(mode_t)(S_IWUSR | S_IWGRP | S_IWOTH);
    else    st.st_mode |= S_IWUSR;
    return chmod(path, st.st_mode) == 0;
#endif
}

static void pause_exit(int code) {
    printf("\nPress Enter to close...");
    fflush(stdout);
    getchar();
    exit(code);
}

static int ask_yes(int assume_yes) {
    int ch;
    fflush(stdout);
    if (assume_yes) { printf("y\n"); return 1; }
    ch = getchar();
    if (ch == '\n' || ch == EOF) return 0;
    { int c2 = ch; while (c2 != '\n' && c2 != EOF) c2 = getchar(); }
    return ch == 'y' || ch == 'Y';
}

/* ------------------------------------------------------------------ locate */

/* Relative to a Steam library root. CDW is a separate binary in a subfolder. */
static const char *SUFFIX_CMW =
    "steamapps\\common\\chivalrymedievalwarfare\\Binaries\\Win64\\CMW.exe";
static const char *SUFFIX_CDW =
    "steamapps\\common\\chivalrymedievalwarfare\\CDW\\Binaries\\Win64\\CDW.exe";

static char found_path[1024];

static int try_path(const char *p) {
    if (!file_exists(p)) return 0;
    snprintf(found_path, sizeof found_path, "%s", p);
    return 1;
}

/*
 * Find one specific game. Used to build the menu, so it has to be able to say
 * "not installed" rather than just failing.
 */
static int locate_build(const build_t *b, char *out, size_t n) {
    int cmw = (strcmp(b->exe, "CMW.exe") == 0);
    char buf[1024];
    char drive;
    size_t i;

    if (try_path(b->exe)) goto hit;
    if (try_path(cmw ? "Binaries\\Win64\\CMW.exe"
                     : "CDW\\Binaries\\Win64\\CDW.exe")) goto hit;
    if (try_path(cmw ? "Binaries/Win64/CMW.exe"
                     : "CDW/Binaries/Win64/CDW.exe")) goto hit;
#ifndef _WIN32
    {
        /* CHIV_ROOT: an explicit install root. Also what the test harness uses
         * to exercise discovery without a real Steam library present. */
        const char *root = getenv("CHIV_ROOT");
        const char *home = getenv("HOME");
        const char *steam[] = { ".steam/steam", ".local/share/Steam", ".steam/root",
                                ".var/app/com.valvesoftware.Steam/.local/share/Steam" };
        if (root && *root) {
            snprintf(buf, sizeof buf, "%s/%s", root,
                     cmw ? "Binaries/Win64/CMW.exe" : "CDW/Binaries/Win64/CDW.exe");
            if (try_path(buf)) goto hit;
        }
        if (home) for (i = 0; i < sizeof steam / sizeof steam[0]; i++) {
            snprintf(buf, sizeof buf, "%s/%s/steamapps/common/chivalrymedievalwarfare/%s",
                     home, steam[i],
                     cmw ? "Binaries/Win64/CMW.exe" : "CDW/Binaries/Win64/CDW.exe");
            if (try_path(buf)) goto hit;
        }
        return 0;
    }
#else
    for (drive = 'C'; drive <= 'Z'; drive++) {
        const char *sfx = cmw ? SUFFIX_CMW : SUFFIX_CDW;
        snprintf(buf, sizeof buf, "%c:\\SteamLibrary\\%s", drive, sfx);
        if (try_path(buf)) goto hit;
        snprintf(buf, sizeof buf, "%c:\\Program Files (x86)\\Steam\\%s", drive, sfx);
        if (try_path(buf)) goto hit;
        snprintf(buf, sizeof buf, "%c:\\Steam\\%s", drive, sfx);
        if (try_path(buf)) goto hit;
        snprintf(buf, sizeof buf, "%c:\\Games\\Steam\\%s", drive, sfx);
        if (try_path(buf)) goto hit;
    }
    (void)i;
    return 0;
#endif
hit:
    snprintf(out, n, "%s", found_path);
    (void)drive;
    return 1;
}

static int locate(void) {
    char buf[1024];
    char drive;
    /* Next to the tool first - that is where the instructions put it. */
    if (try_path("CMW.exe")) return 1;
    if (try_path("CDW.exe")) return 1;
    if (try_path("Binaries\\Win64\\CMW.exe")) return 1;
    if (try_path("CDW\\Binaries\\Win64\\CDW.exe")) return 1;
#ifndef _WIN32
    {
        /* Proton / Wine: the game files themselves are ordinary Linux paths.
         * Only the settings file hides inside the prefix. */
        const char *home = getenv("HOME");
        const char *steam[] = { ".steam/steam", ".local/share/Steam", ".steam/root",
                                ".var/app/com.valvesoftware.Steam/.local/share/Steam" };
        size_t i;
        if (try_path("Binaries/Win64/CMW.exe")) return 1;
        if (try_path("CDW/Binaries/Win64/CDW.exe")) return 1;
        if (home) for (i = 0; i < sizeof steam / sizeof steam[0]; i++) {
            snprintf(buf, sizeof buf, "%s/%s/steamapps/common/chivalrymedievalwarfare"
                     "/Binaries/Win64/CMW.exe", home, steam[i]);
            if (try_path(buf)) return 1;
            snprintf(buf, sizeof buf, "%s/%s/steamapps/common/chivalrymedievalwarfare"
                     "/CDW/Binaries/Win64/CDW.exe", home, steam[i]);
            if (try_path(buf)) return 1;
        }
        return 0;      /* drive-letter scan below is meaningless here */
    }
#endif
    for (drive = 'C'; drive <= 'Z'; drive++) {
        snprintf(buf, sizeof buf, "%c:\\SteamLibrary\\%s", drive, SUFFIX_CMW);
        if (try_path(buf)) return 1;
        snprintf(buf, sizeof buf, "%c:\\SteamLibrary\\%s", drive, SUFFIX_CDW);
        if (try_path(buf)) return 1;
        snprintf(buf, sizeof buf, "%c:\\Program Files (x86)\\Steam\\%s", drive, SUFFIX_CMW);
        if (try_path(buf)) return 1;
        snprintf(buf, sizeof buf, "%c:\\Program Files (x86)\\Steam\\%s", drive, SUFFIX_CDW);
        if (try_path(buf)) return 1;
        snprintf(buf, sizeof buf, "%c:\\Steam\\%s", drive, SUFFIX_CMW);
        if (try_path(buf)) return 1;
        snprintf(buf, sizeof buf, "%c:\\Steam\\%s", drive, SUFFIX_CDW);
        if (try_path(buf)) return 1;
        snprintf(buf, sizeof buf, "%c:\\Games\\Steam\\%s", drive, SUFFIX_CMW);
        if (try_path(buf)) return 1;
        snprintf(buf, sizeof buf, "%c:\\Games\\Steam\\%s", drive, SUFFIX_CDW);
        if (try_path(buf)) return 1;

    }
    return 0;
}

/* --------------------------------------------------------------- ini work */
/*
 * The shipped UDKEngine.ini carries bSmoothFrameRate / MinSmoothedFrameRate /
 * MaxSmoothedFrameRate in TWO sections: [Engine.Engine], which the game reads,
 * and [UnrealEd.EditorEngine], which only the editor reads and which ships with
 * bSmoothFrameRate=FALSE. They are ~350 lines apart and look identical. Editing
 * the wrong one changes nothing and looks exactly like the patch failed.
 *
 * We touch [Engine.Engine] and nothing else.
 */

#define GAME_SECTION "[Engine.Engine]"

/* Relative to a Documents folder: "My Games/<subdir>/<candidate>" */
static int try_docs(char *out, size_t n, const char *docs, const build_t *b) {
    int i;
    /* Bound the caller-supplied prefix so the composed path cannot be silently
     * truncated into a different, possibly existing, path. */
    if (strlen(docs) + strlen(b->docs_subdir) + 96 > n) return 0;
    for (i = 0; i < 4 && b->ini_rel[i]; i++) {
        snprintf(out, n, "%s/My Games/%s/%s", docs, b->docs_subdir, b->ini_rel[i]);
        if (file_exists(out)) return 1;
    }
    return 0;
}

#ifndef _WIN32
/*
 * Under Proton the settings file is not in the user's real home - it is inside
 * the game's Wine prefix, under compatdata. Rather than hardcode Chivalry's
 * Steam AppID (which would be one more thing to be wrong about, and which
 * differs for a non-Steam shortcut), every prefix is scanned for a directory
 * named after the game. Whichever prefix owns it, we find it.
 *
 * Steam libraries on other disks are NOT found by this - their compatdata sits
 * next to the library, not under ~/.steam. That is what --ini is for.
 */
static int try_user_dir(char *out, size_t n, const char *userdir, const build_t *b) {
    const char *docs[] = { "Documents", "My Documents" };
    char d[640];
    size_t i;
    if (strlen(userdir) + 16 > sizeof d) return 0;
    for (i = 0; i < sizeof docs / sizeof docs[0]; i++) {
        snprintf(d, sizeof d, "%s/%s", userdir, docs[i]);
        if (try_docs(out, n, d, b)) return 1;
    }
    return 0;
}

static int scan_compatdata(char *out, size_t n, const char *cdroot, const build_t *b) {
    char userdir[2048];
    struct dirent *e;
    DIR *d = opendir(cdroot);
    if (!d) return 0;
    if (strlen(cdroot) > sizeof userdir - 320) { closedir(d); return 0; }
    while ((e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.') continue;
        if (strlen(e->d_name) > 255) continue;
        snprintf(userdir, sizeof userdir, "%s/%s/pfx/drive_c/users/steamuser",
                 cdroot, e->d_name);
        if (try_user_dir(out, n, userdir, b)) { closedir(d); return 1; }
    }
    closedir(d);
    return 0;
}
#endif

static int ini_path(char *out, size_t n, const build_t *b) {
#ifdef _WIN32
    /* SHGetFolderPath, not %USERPROFILE%\Documents - it follows OneDrive and
     * any other redirection of the Documents folder, which plenty of users have. */
    {
        char docs[MAX_PATH];
        if (SHGetFolderPathA(NULL, CSIDL_PERSONAL, NULL, SHGFP_TYPE_CURRENT, docs) != S_OK)
            return 0;
        if (try_docs(out, n, docs, b)) return 1;
        /* nothing on disk yet - report the first candidate so the message is useful */
        snprintf(out, n, "%s/My Games/%s/%s", docs, b->docs_subdir, b->ini_rel[0]);
        return 1;
    }
#else
    {
        /* CHIV_INI stays non-Windows: it is the test harness's hook, and on
         * Windows a hidden environment override of the Documents lookup would
         * be a behaviour nobody asked for. --ini is the documented override on
         * both platforms. */
        const char *env = getenv("CHIV_INI");
        const char *home = getenv("HOME");
        const char *steam[] = { ".steam/steam", ".local/share/Steam", ".steam/root",
                                ".var/app/com.valvesoftware.Steam/.local/share/Steam" };
        char buf[1024];
        size_t i;
        if (env && *env) { snprintf(out, n, "%s", env); return 1; }
        if (!home) return 0;

        for (i = 0; i < sizeof steam / sizeof steam[0]; i++) {
            snprintf(buf, sizeof buf, "%s/%s/steamapps/compatdata", home, steam[i]);
            if (scan_compatdata(out, n, buf, b)) return 1;
        }
        /* plain Wine / Lutris */
        snprintf(buf, sizeof buf, "%s/.wine/drive_c/users/steamuser", home);
        if (try_user_dir(out, n, buf, b)) return 1;
        {
            const char *u = getenv("USER");
            if (u) {
                snprintf(buf, sizeof buf, "%s/.wine/drive_c/users/%s", home, u);
                if (try_user_dir(out, n, buf, b)) return 1;
            }
        }
        return 0;
    }
#endif
}

static int ieq(const char *a, const char *b, size_t n) {
    size_t i;
    for (i = 0; i < n; i++)
        if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i])) return 0;
    return 1;
}

/* Does the line (already trimmed of leading space) start with "key=" ? */
static int is_key(const char *line, const char *key) {
    size_t k = strlen(key);
    if (!ieq(line, key, k)) return 0;
    while (line[k] == ' ' || line[k] == '\t') k++;
    return line[k] == '=';
}

static char *read_whole(const char *path, size_t *len) {
    FILE *f = fopen(path, "rb");
    char *buf; long sz;
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    sz = ftell(f);
    if (sz < 0 || sz > 64L*1024*1024) { fclose(f); return NULL; }
    rewind(f);
    buf = (char *)malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return NULL; }
    if (fread(buf, 1, (size_t)sz, f) != (size_t)sz) { free(buf); fclose(f); return NULL; }
    fclose(f);
    buf[sz] = 0;
    *len = (size_t)sz;
    return buf;
}

/*
 * Rewrites the three keys inside [Engine.Engine]. Keys already present are
 * replaced in place; missing keys are inserted at the end of that section.
 * Line endings are preserved per-line. Every other byte of the file is copied
 * through untouched.
 *
 * Returns 1 on success. *changed receives the number of key lines written.
 */
static int ini_apply(const char *path, int fps, int *changed) {
    size_t len, i;
    char *src = read_whole(path, &len);
    FILE *out;
    char bak[1024];
    int in_section = 0, seen_smooth = 0, seen_min = 0, seen_max = 0, done = 0;

    if (!src) return 0;
    *changed = 0;

    { size_t pl = strlen(path);
      if (pl + 5 > sizeof bak) { free(src); return 0; }
      memcpy(bak, path, pl);
      memcpy(bak + pl, ".bak", 5); }
    if (!file_exists(bak) && !copy_file(path, bak)) { free(src); return 0; }

    out = fopen(path, "wb");
    if (!out) { free(src); return 0; }

    i = 0;
    while (i < len) {
        size_t s = i, ce, te;
        char line[4096];
        size_t n, a, b2;

        while (i < len && src[i] != '\n') i++;
        ce = i;                      /* end of content, may still include \r  */
        if (i < len) i++;            /* take the \n into the terminator       */
        te = i;                      /* end of terminator                     */
        if (ce > s && src[ce-1] == '\r') ce--;

        /* trimmed copy of the line's content, for matching only */
        a = s; b2 = ce;
        while (a < b2 && (src[a] == ' ' || src[a] == '\t')) a++;
        while (b2 > a && (src[b2-1] == ' ' || src[b2-1] == '\t')) b2--;
        n = b2 - a;
        if (n >= sizeof line) n = sizeof line - 1;
        memcpy(line, src + a, n);
        line[n] = 0;

#define TERM() do { if (te > ce) fwrite(src + ce, 1, te - ce, out); \
                    else fputs("\r\n", out); } while (0)

        if (line[0] == '[') {
            if (in_section && !done) {
                /* leaving our section - emit whatever was missing from it */
                if (!seen_smooth) { fprintf(out, "bSmoothFrameRate=TRUE\r\n");    (*changed)++; }
                if (!seen_min)    { fprintf(out, "MinSmoothedFrameRate=%d\r\n", fps); (*changed)++; }
                if (!seen_max)    { fprintf(out, "MaxSmoothedFrameRate=%d\r\n", fps); (*changed)++; }
                done = 1;
            }
            in_section = (strlen(line) == strlen(GAME_SECTION))
                      && ieq(line, GAME_SECTION, strlen(GAME_SECTION));
        }

        if (in_section) {
            if (is_key(line, "bSmoothFrameRate")) {
                fprintf(out, "bSmoothFrameRate=TRUE"); TERM();
                seen_smooth = 1; (*changed)++; continue;
            }
            if (is_key(line, "MinSmoothedFrameRate")) {
                /* Min == Max pins the rate; otherwise it tracks the running average */
                fprintf(out, "MinSmoothedFrameRate=%d", fps); TERM();
                seen_min = 1; (*changed)++; continue;
            }
            if (is_key(line, "MaxSmoothedFrameRate")) {
                fprintf(out, "MaxSmoothedFrameRate=%d", fps); TERM();
                seen_max = 1; (*changed)++; continue;
            }
        }

        /* untouched: copy content and its own terminator through byte-exactly */
        if (te > s) fwrite(src + s, 1, te - s, out);
#undef TERM
    }

    /* file ended while still inside the section */
    if (in_section && !done) {
        if (len && src[len-1] != '\n') fputs("\r\n", out);
        if (!seen_smooth) { fprintf(out, "bSmoothFrameRate=TRUE\r\n");    (*changed)++; }
        if (!seen_min)    { fprintf(out, "MinSmoothedFrameRate=%d\r\n", fps); (*changed)++; }
        if (!seen_max)    { fprintf(out, "MaxSmoothedFrameRate=%d\r\n", fps); (*changed)++; }
        done = 1;
    }

    /* no [Engine.Engine] at all: add one */
    if (!done) {
        if (len && src[len-1] != '\n') fputs("\r\n", out);
        fprintf(out, "\r\n" GAME_SECTION "\r\nbSmoothFrameRate=TRUE\r\n"
                "MinSmoothedFrameRate=%d\r\nMaxSmoothedFrameRate=%d\r\n", fps, fps);
        *changed += 3;
        done = 1;
    }

    free(src);
    if (fclose(out) != 0) return 0;
    return done || *changed > 0;
}

/*
 * Re-read the file from disk and confirm all three keys landed in
 * [Engine.Engine] with the intended values.
 *
 * ini_apply's line counter says what we TRIED to write. If the file is
 * read-only, on a full disk, or held open by something else, the counter is
 * still cheerfully non-zero. Only this function can honestly say the settings
 * are in the file.
 */
static int ini_verify(const char *path, int fps) {
    size_t len, i = 0;
    char *src = read_whole(path, &len);
    char want_max[64], want_min[64];
    int in_section = 0, ok_smooth = 0, ok_min = 0, ok_max = 0, clash = 0;

    if (!src) return 0;
    snprintf(want_max, sizeof want_max, "MaxSmoothedFrameRate=%d", fps);
    snprintf(want_min, sizeof want_min, "MinSmoothedFrameRate=%d", fps);

    while (i < len) {
        size_t s = i, ce, a, b2, n;
        char line[4096];
        while (i < len && src[i] != '\n') i++;
        ce = i;
        if (i < len) i++;
        if (ce > s && src[ce-1] == '\r') ce--;
        a = s; b2 = ce;
        while (a < b2 && (src[a] == ' ' || src[a] == '\t')) a++;
        while (b2 > a && (src[b2-1] == ' ' || src[b2-1] == '\t')) b2--;
        n = b2 - a;
        if (n >= sizeof line) n = sizeof line - 1;
        memcpy(line, src + a, n);
        line[n] = 0;

        if (line[0] == '[') {
            in_section = (strlen(line) == strlen(GAME_SECTION))
                      && ieq(line, GAME_SECTION, strlen(GAME_SECTION));
        } else if (in_section) {
            if      (!strcmp(line, "bSmoothFrameRate=TRUE"))   ok_smooth = 1;
            else if (!strcmp(line, want_min))                  ok_min = 1;
            else if (!strcmp(line, want_max))                  ok_max = 1;
            else if (is_key(line, "bSmoothFrameRate") || is_key(line, "MinSmoothedFrameRate") ||
                     is_key(line, "MaxSmoothedFrameRate")) clash = 1;   /* duplicate section */
        }
    }
    free(src);
    return ok_smooth && ok_min && ok_max && !clash;
}

/*
 * Whole-file integrity, without giving up on already-patched files.
 *
 * A plain SHA-256 comparison cannot work here: this tool must accept a file it
 * has already modified, and a modified file has a different hash. v1.0 had a
 * CLEAN_SHA constant for exactly this reason and never compared it - it was
 * dead code, and the tool checked nothing outside its four byte windows.
 *
 * The way out: the only bytes allowed to differ are the four sites. So put
 * every site back to its ORIGINAL value in a memory copy and hash THAT. If the
 * file is stock, or stock plus any combination of this tool's own edits, the
 * reconstruction is byte-identical to the shipped executable and the hash
 * matches. Anything else - another mod, a crack, corruption, a tampered
 * download - changes bytes we do not put back, and the hash does not match.
 *
 * This is strictly stronger than what a hash check on an untouched file would
 * give, because it covers all ~19MB while still permitting our own edits.
 */
static int pristine_sha(const char *path, char *out) {
    size_t len;
    int i;
    char *buf = read_whole(path, &len);
    sha256_t c;
    if (!buf) return 0;
    for (i = 0; i < NSITE; i++) {
        if (SITES[i].off < 0 ||
            (size_t)SITES[i].off + SITES[i].window_len > len) { free(buf); return 0; }
        memcpy(buf + SITES[i].off, SITES[i].window, (size_t)SITES[i].window_len);
    }
    sha256_init(&c);
    sha256_update(&c, (const unsigned char *)buf, len);
    sha256_final(&c, out);
    free(buf);
    return 1;
}

/* "<dir>/<prefix><what>", prefix taken from the engine ini (UDK, CDW, ...). */
static void cfg_sibling(char *out, size_t n, const char *ini, const char *what) {
    size_t dl = strlen(ini), bl;
    const char *base;
    while (dl && ini[dl-1] != '\\' && ini[dl-1] != '/') dl--;
    base = ini + dl;
    bl = strlen(base);
    if (bl > 10 && ieq(base + bl - 10, "Engine.ini", 10)) bl -= 10;
    else { base = "UDK"; bl = 3; }
    snprintf(out, n, "%.*s%.*s%s", (int)dl, ini, (int)bl, base, what);
}

/* Trimmed value of key under section. 1 if found. */
static int ini_get(const char *path, const char *sect, const char *key, char *out, size_t n) {
    size_t len, i = 0;
    char *src = read_whole(path, &len);
    int in = 0, found = 0;
    if (!src) return 0;
    while (i < len && !found) {
        size_t s = i, e, k;
        char line[512];
        while (i < len && src[i] != '\n') i++;
        e = i;
        if (i < len) i++;
        while (s < e && (src[s] == ' ' || src[s] == '\t')) s++;
        while (e > s && (src[e-1] == '\r' || src[e-1] == ' ' || src[e-1] == '\t')) e--;
        k = e - s;
        if (k >= sizeof line) k = sizeof line - 1;
        memcpy(line, src + s, k);
        line[k] = 0;
        if (line[0] == '[')
            in = strlen(line) == strlen(sect) && ieq(line, sect, strlen(sect));
        else if (in && is_key(line, key)) {
            const char *v = strchr(line, '=') + 1;
            while (*v == ' ' || *v == '\t') v++;
            snprintf(out, n, "%s", v);
            found = 1;
        }
    }
    free(src);
    return found;
}

static int truthy(const char *v) {
    return v[0] == '1' || tolower((unsigned char)v[0]) == 't';
}

/* UNCAPFPS clears the smoothing flag, so the pacer stops limiting at all. */
static int warn_uncapfps(const char *ini) {
    const char *names[] = { "Input.ini", "Engine.ini", "Game.ini" };
    char other[1100];
    int k, hits = 0;
    for (k = 0; k < 3; k++) {
        size_t len; char *buf; const char *p;
        cfg_sibling(other, sizeof other, ini, names[k]);
        buf = read_whole(other, &len);
        if (!buf) continue;
        for (p = buf; *p; p++) {
            if ((*p == 'u' || *p == 'U') && ieq(p, "uncapfps", 8)) {
                printf("  - \"UNCAPFPS\" appears in %s. That command turns the\n"
                       "    frame limiter OFF. Remove it from your keybinds.\n", other);
                hits++;
                break;
            }
        }
        free(buf);
    }
    return hits;
}

#ifdef _WIN32
static int proc_running(const char *exe) {
    PROCESSENTRY32 pe;
    HANDLE h = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    int hit = 0;
    if (h == INVALID_HANDLE_VALUE) return 0;
    pe.dwSize = sizeof pe;
    if (Process32First(h, &pe)) do {
        if (!_stricmp(pe.szExeFile, exe)) { hit = 1; break; }
    } while (Process32Next(h, &pe));
    CloseHandle(h);
    return hit;
}
#endif

/* RTSS installed or running: its limiter sits outside anything we patch. */
static int rtss_present(void) {
#ifdef _WIN32
    const int dirs[] = { CSIDL_PROGRAM_FILESX86, CSIDL_PROGRAM_FILES };
    char p[MAX_PATH + 64];
    int i;
    for (i = 0; i < 2; i++) {
        if (SHGetFolderPathA(NULL, dirs[i], NULL, SHGFP_TYPE_CURRENT, p) != S_OK) continue;
        strcat(p, "\\RivaTuner Statistics Server\\RTSS.exe");
        if (file_exists(p)) return 1;
    }
    return proc_running("RTSS.exe");
#else
    return 0;
#endif
}

#ifdef _WIN32
/* System32 only, so a DLL planted next to the game can't be picked up. */
static HMODULE sys_dll(const char *name) {
    return LoadLibraryExA(name, NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
}

/*
 * AMD Adrenalin via ADLX: Radeon Chill, Frame Rate Target Control and Wait for
 * Vertical Refresh. ADLX only exposes global settings, not per-game profiles.
 * Vtable indices from the ADLX SDK C headers.
 */
#define VT(o, i) (((void **)*(void **)(o))[i])
typedef int (*ad_init_t)(unsigned long long, void **);
typedef int (*ad_ver_t)(unsigned long long *);
typedef int (*ad_term_t)(void);
typedef int (*ad_get_t)(void *, void **);
typedef long (*ad_rel_t)(void *);
typedef unsigned (*ad_u_t)(void *);
typedef int (*ad_at_t)(void *, unsigned, void **);
typedef int (*ad_svc_t)(void *, void *, void **);
typedef int (*ad_b_t)(void *, unsigned char *);
typedef int (*ad_i_t)(void *, int *);

static void ad_release(void *o) { if (o) ((ad_rel_t)VT(o, 1))(o); }

static int amd_limits(int fps) {
    HMODULE m = sys_dll("amdadlx64.dll");
    ad_init_t init;
    ad_ver_t qver;
    ad_term_t term;
    unsigned long long ver;
    void *sys = NULL, *gpus = NULL, *svc = NULL;
    int n = 0;
    if (!m) return 0;
    init = (ad_init_t)(void (*)(void))GetProcAddress(m, "ADLXInitialize");
    qver = (ad_ver_t)(void (*)(void))GetProcAddress(m, "ADLXQueryFullVersion");
    term = (ad_term_t)(void (*)(void))GetProcAddress(m, "ADLXTerminate");
    if (init && qver && term && qver(&ver) == 0 && init(ver, &sys) == 0 && sys) {
        if (((ad_get_t)VT(sys, 1))(sys, &gpus) == 0 &&            /* GetGPUs */
            ((ad_get_t)VT(sys, 7))(sys, &svc) == 0) {             /* Get3DSettingsServices */
            unsigned i, end = ((ad_u_t)VT(gpus, 6))(gpus);        /* End */
            int chill = 0, frtc = 0, vsync = 0;
            for (i = ((ad_u_t)VT(gpus, 5))(gpus); i < end; i++) { /* Begin */
                void *gpu = NULL, *f = NULL;
                unsigned char b;
                int v, mode;
                if (((ad_at_t)VT(gpus, 11))(gpus, i, &gpu) != 0) continue;   /* At_GPUList */

                if (((ad_svc_t)VT(svc, 4))(svc, gpu, &f) == 0) {             /* GetChill */
                    if (((ad_b_t)VT(f, 4))(f, &b) == 0 && b &&               /* IsEnabled */
                        ((ad_i_t)VT(f, 7))(f, &v) == 0 && v > 0 && v < fps && !chill) { /* GetMaxFPS */
                        printf("  - AMD Radeon Chill is on, with a maximum of %d FPS.\n", v);
                        chill = 1; n++;
                    }
                    ad_release(f); f = NULL;
                }
                if (((ad_svc_t)VT(svc, 9))(svc, gpu, &f) == 0) {             /* GetFrameRateTargetControl */
                    if (((ad_b_t)VT(f, 4))(f, &b) == 0 && b &&
                        ((ad_i_t)VT(f, 6))(f, &v) == 0 && v > 0 && v < fps && !frtc) {  /* GetFPS */
                        printf("  - AMD Frame Rate Target Control limits you to %d FPS.\n", v);
                        frtc = 1; n++;
                    }
                    ad_release(f); f = NULL;
                }
                if (((ad_svc_t)VT(svc, 8))(svc, gpu, &f) == 0) {             /* GetWaitForVerticalRefresh */
                    if (((ad_i_t)VT(f, 5))(f, &mode) == 0 && mode == 3 && !vsync) {  /* GetMode: WFVR_ALWAYS_ON */
                        printf("  - AMD \"Wait for Vertical Refresh\" is set to Always On, which\n"
                               "    holds you to your monitor's refresh rate.\n");
                        vsync = 1; n++;
                    }
                    ad_release(f);
                }
                ad_release(gpu);
            }
        }
        ad_release(svc);
        ad_release(gpus);
        term();     /* every interface released first, or ADLX reports orphans */
    }
    FreeLibrary(m);
    return n;
}

/*
 * Intel Graphics Control Library: frame limiter and VSync / capped flip modes,
 * per game and global. Struct layouts from igcl_api.h (x64).
 */
typedef struct {
    unsigned Size;
    unsigned char Version;
    int FeatureType;
    char *ApplicationName;
    signed char ApplicationNameLength;
    unsigned char bSet;
    int ValueType;
    union { struct { unsigned char Enable; int Value; } i; unsigned EnableType; } Value;
    int CustomValueSize;
    void *pCustomValue;
} ig3d_t;
typedef char ig3d_size_check[sizeof(ig3d_t) == 56 ? 1 : -1];

typedef struct {
    unsigned Size;
    unsigned char Version;
    unsigned AppVersion, flags, SupportedVersion;
    unsigned char uid[16];
} iginit_t;
typedef char iginit_size_check[sizeof(iginit_t) == 36 ? 1 : -1];

typedef int (*ig_init_t)(iginit_t *, void **);
typedef int (*ig_close_t)(void *);
typedef int (*ig_enum_t)(void *, unsigned *, void **);
typedef int (*ig_3d_t)(void *, ig3d_t *);

static int ig_get(ig_3d_t get, void *dev, int feature, int vtype, char *app, ig3d_t *out) {
    memset(out, 0, sizeof *out);
    out->Size = sizeof *out;
    out->FeatureType = feature;
    out->ApplicationName = app;
    out->ApplicationNameLength = (signed char)strlen(app);
    out->ValueType = vtype;
    return get(dev, out) == 0;
}

static int intel_limits(const char *exe, int fps) {
    static const char *where[2] = { "for this game", "globally" };
    HMODULE m = sys_dll("ControlLib.dll");
    ig_init_t init;
    ig_close_t closef;
    ig_enum_t enumf;
    ig_3d_t get;
    iginit_t ia;
    void *api = NULL, *devs[8];
    unsigned cnt = 0, d;
    int n = 0, frl = 0, vs = 0;
    char app[64], none[1] = "";
    const char *b = exe + strlen(exe);
    if (!m) return 0;
    while (b > exe && b[-1] != '\\' && b[-1] != '/') b--;
    snprintf(app, sizeof app, "%s", b);
    init   = (ig_init_t)(void (*)(void))GetProcAddress(m, "ctlInit");
    closef = (ig_close_t)(void (*)(void))GetProcAddress(m, "ctlClose");
    enumf  = (ig_enum_t)(void (*)(void))GetProcAddress(m, "ctlEnumerateDevices");
    get    = (ig_3d_t)(void (*)(void))GetProcAddress(m, "ctlGetSet3DFeature");
    memset(&ia, 0, sizeof ia);
    ia.Size = sizeof ia;
    ia.AppVersion = (1u << 16) | 1u;        /* CTL_MAKE_VERSION(1, 1) */
    if (init && closef && enumf && get && init(&ia, &api) == 0) {
        if (enumf(api, &cnt, NULL) == 0 && cnt) {
            if (cnt > 8) cnt = 8;
            if (enumf(api, &cnt, devs) == 0) {
                for (d = 0; d < cnt; d++) {
                    int k;
                    for (k = 0; k < 2; k++) {
                        char *name = k ? none : app;
                        ig3d_t f;
                        /* CTL_3D_FEATURE_FRAME_LIMIT, int32 */
                        if (!frl && ig_get(get, devs[d], 2, 2, name, &f) && f.Value.i.Enable &&
                            f.Value.i.Value > 0 && f.Value.i.Value < fps) {
                            printf("  - Intel's frame rate limiter is set to %d FPS %s.\n",
                                   f.Value.i.Value, where[k]);
                            frl = 1; n++;
                        }
                        /* CTL_3D_FEATURE_GAMING_FLIP_MODES, enum: VSYNC_ON or CAPPED_FPS */
                        if (!vs && ig_get(get, devs[d], 9, 4, name, &f) &&
                            (f.Value.EnableType & ((1u << 2) | (1u << 5)))) {
                            printf("  - Intel forces VSync %s, which holds you to your\n"
                                   "    monitor's refresh rate.\n", where[k]);
                            vs = 1; n++;
                        }
                    }
                }
            }
        }
        closef(api);
    }
    FreeLibrary(m);
    return n;
}

/*
 * NVIDIA driver profile: Max Frame Rate and forced VSync. IDs, values and
 * struct layouts from the NVAPI SDK. Any failure just means no warning.
 */
typedef void *(*nvqi_t)(unsigned);
typedef int (*nvv_t)(void);
typedef int (*nvp_t)(void *);
typedef int (*nvo_t)(void **);
typedef int (*nvpp_t)(void *, void **);
typedef int (*nvfa_t)(void *, const unsigned short *, void **, void *);
typedef int (*nvgs_t)(void *, void *, unsigned, void *);

#define NV_BADVER   (-9)
#define NV_FRL      0x10835002u
#define NV_VSYNC    0x00A879CFu

/* Returns 0 app profile, 1 global, -1 not found. */
static int nv_get(nvgs_t gs, void *ses, void *prof[2], unsigned id, unsigned *out) {
    /* current SDK layout (12328, value at 8224), then the pre-u64 one */
    static const unsigned size[2] = { 12328, 12320 }, off[2] = { 8224, 8220 };
    static unsigned char set[12328];
    int k, l;
    for (k = 0; k < 2; k++) {
        if (!prof[k]) continue;
        for (l = 0; l < 2; l++) {
            int r;
            memset(set, 0, sizeof set);
            *(unsigned *)set = size[l] | (1u << 16);
            r = gs(ses, prof[k], id, set);
            if (r == 0) { memcpy(out, set + off[l], 4); return k; }
            if (r != NV_BADVER) break;
        }
    }
    return -1;
}

static int nvidia_limits(const char *exe, int fps) {
    static const char *where[2] = { "in this game's NVIDIA profile", "in the NVIDIA global profile" };
    HMODULE m = sys_dll("nvapi64.dll");
    nvqi_t qi;
    int n = 0;
    if (!m) return 0;
    qi = (nvqi_t)(void (*)(void))GetProcAddress(m, "nvapi_QueryInterface");
    if (qi) {
        nvv_t init = (nvv_t)qi(0x0150E828);
        nvo_t cs   = (nvo_t)qi(0x0694D52E);
        nvp_t ds   = (nvp_t)qi(0xDAD9CFF8), ls = (nvp_t)qi(0x375DBD6B);
        nvpp_t gg  = (nvpp_t)qi(0x617BFF9F);
        nvfa_t fa  = (nvfa_t)qi(0xEEE566B2);
        nvgs_t gs  = (nvgs_t)qi(0x73BF8338);
        void *ses = NULL, *prof[2] = { NULL, NULL };
        if (init && cs && ds && ls && gg && fa && gs && init() == 0 && cs(&ses) == 0) {
            if (ls(ses) == 0) {
                static unsigned short wname[2048];
                static unsigned char app[20492];
                const char *b = exe + strlen(exe);
                unsigned v;
                int i, w;
                while (b > exe && b[-1] != '\\' && b[-1] != '/') b--;
                for (i = 0; b[i] && i < 2047; i++) wname[i] = (unsigned char)tolower((unsigned char)b[i]);
                wname[i] = 0;
                gg(ses, &prof[1]);
                memset(app, 0, sizeof app);
                *(unsigned *)app = 20492 | (4u << 16);
                if ((i = fa(ses, wname, &prof[0], app)) == NV_BADVER) {
                    *(unsigned *)app = 12296 | (1u << 16);
                    i = fa(ses, wname, &prof[0], app);
                }
                if (i != 0) prof[0] = NULL;

                if ((w = nv_get(gs, ses, prof, NV_FRL, &v)) >= 0 && v && (int)v < fps) {
                    printf("  - NVIDIA \"Max Frame Rate\" is set to %u FPS %s.\n", v, where[w]);
                    n++;
                }
                if ((w = nv_get(gs, ses, prof, NV_VSYNC, &v)) >= 0 &&
                    (v == 0x47814940u || v == 0x32610244u || v == 0x71271021u || v == 0x13245256u)) {
                    printf("  - NVIDIA \"Vertical sync\" is forced on %s, which holds\n"
                           "    you to your monitor's refresh rate.\n", where[w]);
                    n++;
                }
            }
            ds(ses);
        }
    }
    FreeLibrary(m);
    return n;
}

/* Windows "Graphics settings" can pin the game to the power-saving GPU. */
static int gpu_power_saving(const char *exe) {
    char full[MAX_PATH], data[256];
    DWORD type, len = sizeof data - 1;
    HKEY k;
    int hit = 0;
    if (!GetFullPathNameA(exe, sizeof full, full, NULL)) return 0;
    if (RegOpenKeyExA(HKEY_CURRENT_USER, "Software\\Microsoft\\DirectX\\UserGpuPreferences",
                      0, KEY_READ, &k) != ERROR_SUCCESS) return 0;
    if (RegQueryValueExA(k, full, NULL, &type, (BYTE *)data, &len) == ERROR_SUCCESS &&
        type == REG_SZ) {
        data[len] = 0;
        hit = strstr(data, "GpuPreference=1;") != NULL;
    }
    RegCloseKey(k);
    return hit;
}
#endif

/* First number after "key =" on a non-comment line, or -1. */
static long conf_num(const char *path, const char *key) {
    size_t len, i = 0, kl = strlen(key);
    char *src = read_whole(path, &len);
    long v = -1;
    if (!src) return -1;
    while (i < len) {
        const char *p = src + i;
        while (i < len && src[i] != '\n') i++;
        if (i < len) src[i++] = 0;
        while (*p == ' ' || *p == '\t') p++;
        if (ieq(p, key, kl)) {
            p += kl;
            while (*p == ' ' || *p == '\t') p++;
            if (*p == '=') { v = strtol(p + 1, NULL, 10); }
        }
    }
    free(src);
    return v;
}

/* Wrappers next to the game exe (DXVK, ReShade, Special K) and their limits. */
static int wrapper_limits(const char *exe, int fps) {
    static const char *dlls[] = { "d3d9.dll", "d3d11.dll", "dxgi.dll", "d3d10core.dll", "opengl32.dll" };
    char dir[1024], p[1100];
    const char *e;
    size_t dl = strlen(exe), k;
    long v;
    int n = 0, any = 0;
    while (dl && exe[dl-1] != '\\' && exe[dl-1] != '/') dl--;
    snprintf(dir, sizeof dir, "%.*s", (int)dl, exe);

    for (k = 0; k < sizeof dlls / sizeof dlls[0]; k++) {
        snprintf(p, sizeof p, "%s%s", dir, dlls[k]);
        if (file_exists(p)) {
            if (!any) printf("  - %s is next to the game. Graphics wrappers (DXVK, ReShade,\n"
                             "    Special K) can have their own frame limit or VSync.\n", dlls[k]);
            any = 1;
        }
    }
    n += any;
    snprintf(p, sizeof p, "%sdxvk.conf", dir);
    if (((v = conf_num(p, "d3d9.maxFrameRate")) > 0 && v < fps) ||
        ((v = conf_num(p, "dxgi.maxFrameRate")) > 0 && v < fps)) {
        printf("  - dxvk.conf limits the game to %ld FPS (maxFrameRate).\n", v);
        n++;
    }
    if (conf_num(p, "d3d9.presentInterval") > 0 || conf_num(p, "dxgi.syncInterval") > 0) {
        printf("  - dxvk.conf forces VSync (presentInterval / syncInterval).\n");
        n++;
    }
    if ((e = getenv("DXVK_FRAME_RATE")) && (v = atol(e)) > 0 && v < fps) {
        printf("  - The DXVK_FRAME_RATE environment variable limits you to %ld FPS.\n", v);
        n++;
    }
    return n;
}

#ifndef _WIN32
/* MangoHud's fps_limit, global or per-game. */
static int mangohud_limits(int fps) {
    const char *cfg = getenv("XDG_CONFIG_HOME"), *home = getenv("HOME"), *env;
    const char *files[] = { "MangoHud.conf", "wine-CMW.conf", "wine-CDW.conf" };
    char p[1100];
    size_t k;
    long v;
    int n = 0;
    for (k = 0; k < sizeof files / sizeof files[0]; k++) {
        if (cfg && *cfg) snprintf(p, sizeof p, "%s/MangoHud/%s", cfg, files[k]);
        else if (home)   snprintf(p, sizeof p, "%s/.config/MangoHud/%s", home, files[k]);
        else return n;
        if ((v = conf_num(p, "fps_limit")) > 0 && v < fps) {
            printf("  - MangoHud limits you to %ld FPS (fps_limit in %s).\n", v, files[k]);
            n++;
        }
    }
    if ((env = getenv("MANGOHUD_CONFIG")) && strstr(env, "fps_limit")) {
        printf("  - MANGOHUD_CONFIG sets an fps_limit.\n");
        n++;
    }
    return n;
}
#endif

/*
 * Frame-rate limits outside the game file and ini. Prints each one found and
 * returns the count. hz is the display refresh, 0 if unknown.
 */
static int check_limiters(const char *ini, const char *exe, int fps, int hz) {
    char p[1100], v[64];
    int n = 0;

    if (rtss_present()) {
        printf("  - You have RivaTuner installed, which may limit your framerate outside\n"
               "    of the ini and game patch. Check its framerate limit for this game.\n");
        n++;
    }
#ifdef _WIN32
    {
        static const char *tools[][2] = {
            { "bdcam.exe", "Bandicam" }, { "Dxtory.exe", "Dxtory" },
            { "fraps.exe", "Fraps" },    { "LosslessScaling.exe", "Lossless Scaling" },
            { "SKIF.exe", "Special K" } };
        size_t k;
        for (k = 0; k < sizeof tools / sizeof tools[0]; k++)
            if (proc_running(tools[k][0])) {
                printf("  - %s is running. It has its own frame rate limit.\n", tools[k][1]);
                n++;
            }
    }
    {
        SYSTEM_POWER_STATUS ps;
        if (GetSystemPowerStatus(&ps) && (ps.ACLineStatus == 0 || ps.SystemStatusFlag == 1)) {
            printf("  - This PC is on battery or battery saver. Laptop graphics drivers\n"
                   "    cap the frame rate on battery (e.g. NVIDIA Battery Boost).\n");
            n++;
        }
    }
    n += nvidia_limits(exe, fps);
    n += amd_limits(fps);
    n += intel_limits(exe, fps);
    if (gpu_power_saving(exe)) {
        printf("  - Windows Graphics settings run this game on the power-saving GPU.\n");
        n++;
    }
#else
    n += mangohud_limits(fps);
#endif
    n += wrapper_limits(exe, fps);
    cfg_sibling(p, sizeof p, ini, "SystemSettings.ini");
    if (ini_get(p, "[SystemSettings]", "UseVsync", v, sizeof v) && truthy(v) &&
        (!hz || hz < fps)) {
        if (hz) printf("  - VSync is on in the game's settings, which holds you to %d FPS.\n", hz);
        else    printf("  - VSync is on in the game's settings, which holds you to your\n"
                       "    monitor's refresh rate.\n");
        n++;
    }
    n += warn_uncapfps(ini);
    return n;
}

/* Driver limiters can't be read from here, so name where to look. */
static void driver_hints(const char *ini) {
    char p[1100], fs[16] = "", bl[16] = "";
#ifdef _WIN32
    DISPLAY_DEVICEA dd;
    DWORD i;
    int nv = 0, amd = 0, intel = 0;
    for (i = 0; ; i++) {
        memset(&dd, 0, sizeof dd); dd.cb = sizeof dd;
        if (!EnumDisplayDevicesA(NULL, i, &dd, 0)) break;
        if (strstr(dd.DeviceString, "NVIDIA")) nv = 1;
        if (strstr(dd.DeviceString, "AMD") || strstr(dd.DeviceString, "Radeon")) amd = 1;
        if (strstr(dd.DeviceString, "Intel")) intel = 1;
    }
    printf("IF YOU STILL SEE A CAP\n");
    if (nv)    printf("  NVIDIA Control Panel / NVIDIA App: Max Frame Rate and Vertical sync,\n"
                      "  both Global and the CMW.exe / CDW.exe program profile.\n");
    if (amd)   printf("  AMD Adrenalin, Chivalry's game profile: Radeon Chill, Frame Rate\n"
                      "  Target Control and Wait for Vertical Refresh (global ones were checked).\n");
    if (intel) printf("  Intel Graphics Software: frame rate limiter and VSync.\n");
    if (!nv && !amd && !intel)
        printf("  Your graphics driver's frame rate limiter and forced VSync settings.\n");
#else
    printf("IF YOU STILL SEE A CAP\n");
    printf("  Check DXVK_FRAME_RATE / MangoHud fps_limit and your driver's VSync.\n");
#endif
    cfg_sibling(p, sizeof p, ini, "SystemSettings.ini");
    if (ini_get(p, "[SystemSettings]", "Fullscreen", fs, sizeof fs) && truthy(fs) &&
        !(ini_get(p, "[SystemSettings]", "Borderless", bl, sizeof bl) && truthy(bl)))
        printf("  You use exclusive fullscreen: the game picks the display mode, and a\n"
               "  driver that forces VSync holds you to that mode's refresh rate.\n");
    printf("\n");
}

/* Highest refresh across attached displays - the primary is often not the gaming one. */
static int refresh_rate(void) {
#ifdef _WIN32
    DISPLAY_DEVICEA dd;
    DEVMODEA dm;
    DWORD i;
    int best = 0;
    for (i = 0; ; i++) {
        memset(&dd, 0, sizeof dd); dd.cb = sizeof dd;
        if (!EnumDisplayDevicesA(NULL, i, &dd, 0)) break;
        if (!(dd.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP)) continue;
        memset(&dm, 0, sizeof dm); dm.dmSize = sizeof dm;
        if (EnumDisplaySettingsA(dd.DeviceName, ENUM_CURRENT_SETTINGS, &dm) &&
            dm.dmDisplayFrequency > 1 && (int)dm.dmDisplayFrequency > best)
            best = (int)dm.dmDisplayFrequency;
    }
    return best;
#else
    const char *e = getenv("CHIV_HZ");
    return e ? atoi(e) : 0;
#endif
}

/*
 * Given one game's exe, find the other one's.
 *
 * Both live in the same install: CMW at <root>/Binaries/Win64/CMW.exe and CDW
 * at <root>/CDW/Binaries/Win64/CDW.exe. Deriving the sibling from the path we
 * already have is far more reliable than searching the disk again, because it
 * cannot land on a different Steam library than the one in use.
 */
static int strip_tail(char *buf, const char *tail) {
    size_t bl = strlen(buf), tl = strlen(tail);
    size_t i;
    if (bl < tl) return 0;
    for (i = 0; i < tl; i++) {
        char a = buf[bl - tl + i], b = tail[i];
        if (a == '\\') a = '/';
        if (b == '\\') b = '/';
        if (tolower((unsigned char)a) != tolower((unsigned char)b)) return 0;
    }
    buf[bl - tl] = 0;
    return 1;
}

/* Length-checked concatenation. snprintf here trips -Wformat-truncation
 * because the destination size is a runtime value the compiler cannot bound. */
static int join(char *out, size_t n, const char *a, const char *b) {
    size_t la = strlen(a), lb = strlen(b);
    if (la + lb + 1 > n) return 0;
    memcpy(out, a, la);
    memcpy(out + la, b, lb + 1);
    return 1;
}

static int find_sibling(const char *path, const build_t *cur, char *out, size_t n) {
    char root[1024];
    if (strlen(path) >= sizeof root) return 0;
    memcpy(root, path, strlen(path) + 1);

    if (strcmp(cur->exe, "CMW.exe") == 0) {
        if (!strip_tail(root, "Binaries/Win64/CMW.exe")) return 0;
        if (!join(out, n, root, "CDW/Binaries/Win64/CDW.exe")) return 0;
    } else {
        if (!strip_tail(root, "CDW/Binaries/Win64/CDW.exe")) return 0;
        if (!join(out, n, root, "Binaries/Win64/CMW.exe")) return 0;
    }
    return file_exists(out);
}

/*
 * For the menu: is this game already fully patched?
 *   1 = yes   0 = no, work to do   -1 = cannot tell (wrong build, unreadable)
 */
static int menu_state(const build_t *b, const char *path) {
    FILE *f = fopen(path, "rb");
    pe_t pe;
    int k, all = 1;
    if (!f) return -1;
    if (!pe_load(f, &pe)) { fclose(f); return -1; }
    for (k = 0; k < b->nsites; k++) {
        long woff;
        unsigned char w[MAXWIN];
        site_t *st = &b->sites[k];
        int state;
        if (!pe_va_to_off(&pe, st->edit_va - st->index, &woff) ||
            !read_at(f, woff, w, st->window_len)) { fclose(f); return -1; }
        state = window_state(w, st);
        if (state == ST_UNKNOWN) { fclose(f); return -1; }
        if (state != st->want) all = 0;
    }
    fclose(f);
    return all;
}

/* -------------------------------------------------------------------- main */

int main(int argc, char **argv) {
    char path[1024], backup[1088], digest[65], ini[1024];
    unsigned char got[MAXWIN];
    int states[8];
    pe_t pe;
    int i, assume_yes = 0, want_restore = 0, unknown = 0, todo = 0, allow_modified = 0;
    int fps = 0, hz, exe_ro = 0, ini_ro = 0, did_sibling = 0;
    int use_menu = 0, fps_from_flag = 0, ghave[2] = {0, 0};
    char gpath[2][1024];
    const char *ini_override = NULL;

    printf("Chivalry - FPS limit fix  v" VERSION "\n");
    printf("Medieval Warfare and Deadliest Warrior\n");
    printf("=======================================\n\n");

    path[0] = 0;
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-y") || !strcmp(argv[i], "/y")) assume_yes = 1;
        else if (!strcmp(argv[i], "--restore") || !strcmp(argv[i], "/restore")) want_restore = 1;
        else if (!strcmp(argv[i], "--allow-modified")) allow_modified = 1;
        else if (!strcmp(argv[i], "--ini") && i + 1 < argc) ini_override = argv[++i];
        else if (!strcmp(argv[i], "--fps") && i + 1 < argc) { fps = atoi(argv[++i]); fps_from_flag = 1; }
        /* Anything not a recognised switch is the path. Only '-' is reserved,
         * because a Windows path never starts with it - '/' does on other
         * systems, and /y and /restore are already consumed above. */
        else if (argv[i][0] != '-') snprintf(path, sizeof path, "%s", argv[i]);
    }

    /*
     * No path on the command line means the menu drives things. With a path
     * (or --restore) the caller has already said what they want, so the tool
     * does exactly that and nothing else - which is what scripts and the test
     * harness rely on.
     */
    use_menu = (!path[0] && !want_restore);

    if (use_menu) {
        int k;
        for (k = 0; k < NBUILD; k++)
            ghave[k] = locate_build(&BUILDS[k], gpath[k], sizeof gpath[k]);
        if (!ghave[0] && !ghave[1]) {
            printf("Could not find CMW.exe or CDW.exe.\n\n");
            printf("Put this program in the same folder as the game and run it again:\n");
            printf("  Medieval Warfare   ...\\chivalrymedievalwarfare\\Binaries\\Win64\\\n");
            printf("  Deadliest Warrior  ...\\chivalrymedievalwarfare\\CDW\\Binaries\\Win64\\\n\n");
            printf("You can also drag the game's .exe onto this program.\n");
            pause_exit(1);
        }
    } else if (!path[0]) {
        if (!locate()) {
            printf("Could not find CMW.exe or CDW.exe.\n\n");
            printf("Drag the game's .exe onto this program, or pass it as an argument.\n");
            pause_exit(1);
        }
        snprintf(path, sizeof path, "%s", found_path);
    }

  for (;;) {                      /* one pass per game; see the tail of main */
    unknown = 0; todo = 0; exe_ro = 0; ini_ro = 0;

    if (use_menu) {
        int choice = -1, k, st[2];
        for (k = 0; k < NBUILD; k++)
            st[k] = ghave[k] ? menu_state(&BUILDS[k], gpath[k]) : -2;

        while (choice < 0) {
            char line[64];
            printf("\n");
            for (k = 0; k < NBUILD; k++) {
                const char *note = st[k] == -2 ? "not installed" :
                                   st[k] == -1 ? "UNRECOGNISED BUILD" :
                                   st[k] ==  1 ? "already patched" : "";
                if (*note) printf("  [%d] Patch %-28s  %s\n", k + 1, BUILDS[k].label, note);
                else       printf("  [%d] Patch %s\n", k + 1, BUILDS[k].label);
            }
            for (k = 0; k < NBUILD; k++) {
                const char *note = st[k] == -2 ? "not installed" :
                                   st[k] == -1 ? "UNRECOGNISED BUILD" :
                                   st[k] ==  0 ? "nothing to undo" : "";
                if (*note) printf("  [%d] Undo  %-28s  %s\n", k + 3, BUILDS[k].label, note);
                else       printf("  [%d] Undo  %s\n", k + 3, BUILDS[k].label);
            }
            printf("\n  [0] Quit\n\n");
            printf("Choose: ");
            fflush(stdout);
            if (!fgets(line, sizeof line, stdin)) { printf("\n"); return 0; }
            if (line[0] == '0' || line[0] == 'q' || line[0] == 'Q') return 0;
            if (line[0] >= '1' && line[0] <= '4') {
                k = (line[0] - '1') % 2;
                if (!ghave[k]) { printf("\n%s is not installed here.\n", BUILDS[k].label); continue; }
                if (st[k] == -1) {
                    printf("\n%s is not a build this tool recognises - refusing.\n",
                           BUILDS[k].label);
                    continue;
                }
                want_restore = (line[0] >= '3');
                if (want_restore && st[k] == 0) {
                    printf("\n%s is not patched - nothing to undo.\n", BUILDS[k].label);
                    continue;
                }
                snprintf(path, sizeof path, "%s", gpath[k]);
                choice = k;
            } else {
                printf("\nType 1, 2, 3, 4 or 0.\n");
            }
        }
        if (!fps_from_flag) fps = 0;    /* ask per game - they may differ */
        printf("\n");
    }

    printf("Game file : %s\n", path);
    snprintf(backup, sizeof backup, "%s.bak", path);

    {
        FILE *f = fopen(path, "rb");
        if (!f) { printf("\nERROR: cannot open that file.\n"); pause_exit(1); }

        if (!pe_load(f, &pe)) {
            printf("\nERROR: that is not a 64-bit Windows program.\n");
            fclose(f); pause_exit(1);
        }

        /*
         * Which game is this? Try each build's site table and keep the one
         * whose every window resolves AND reads as a known state. That is a
         * stronger test than the filename, and it is what lets a renamed or
         * relocated copy still be identified correctly.
         */
        {
            int bi, best = -1;
            for (bi = 0; bi < NBUILD; bi++) {
                int ok = 1, k;
                for (k = 0; k < BUILDS[bi].nsites && ok; k++) {
                    long woff; unsigned char w[MAXWIN];
                    site_t *st = &BUILDS[bi].sites[k];
                    if (!pe_va_to_off(&pe, st->edit_va - st->index, &woff) ||
                        !read_at(f, woff, w, st->window_len) ||
                        window_state(w, st) == ST_UNKNOWN) ok = 0;
                }
                if (ok) { best = bi; break; }
            }
            if (best < 0) {
                /* Nothing matched cleanly. Rather than stop with a vague
                 * message, fall back to the build whose filename this is and
                 * let the per-site report below show exactly what differs. */
                const char *base = path + strlen(path);
                int k;
                while (base > path && base[-1] != '\\' && base[-1] != '/') base--;
                best = 0;
                for (k = 0; k < NBUILD; k++) {
                    size_t bl = strlen(BUILDS[k].exe);
                    if (strlen(base) == bl && ieq(base, BUILDS[k].exe, bl)) { best = k; break; }
                }
            }
            BUILD  = &BUILDS[best];
            SITES  = BUILD->sites;
            NSITE  = BUILD->nsites;
        }
        printf("Game      : %s\n", BUILD->label);

        { sha256_t c; sha256_init(&c);
          unsigned char buf[65536]; size_t n;
          fseek(f, 0, SEEK_SET);
          while ((n = fread(buf, 1, sizeof buf, f)) > 0) sha256_update(&c, buf, n);
          sha256_final(&c, digest); }
        printf("SHA-256   : %s\n\n", digest);

        /* resolve every site through the section table */
        for (i = 0; i < NSITE; i++) {
            long woff;
            if (!pe_va_to_off(&pe, SITES[i].edit_va - SITES[i].index, &woff)) {
                printf("ERROR: this build's layout does not match. Nothing changed.\n");
                fclose(f); pause_exit(1);
            }
            SITES[i].off = woff;
        }

        /* the pacer's 120.0f, followed through .rdata */
        { long coff; unsigned char cb[4];
          if (!pe_va_to_off(&pe, BUILD->const_va, &coff) ||
              !read_at(f, coff, cb, 4) ||
              memcmp(cb, PACER_CONST, 4) != 0) {
              printf("ERROR: this is not the game build this tool was made for.\n");
              printf("Nothing has been changed.\n\n");
              printf("If the game updated, this tool is out of date and must not be used.\n");
              fclose(f); pause_exit(1);
          } }

        for (i = 0; i < NSITE; i++) {
            if (!read_at(f, SITES[i].off, got, SITES[i].window_len)) {
                printf("ERROR: file is too small - this is not CMW.exe.\n");
                fclose(f); pause_exit(1);
            }
            states[i] = window_state(got, &SITES[i]);
            printf("  [%s] %s\n",
                states[i] == ST_UNKNOWN ? " UNKNOWN  " :
                states[i] == SITES[i].want ? "already patched" : "  will change",
                SITES[i].what);
            if (states[i] == ST_UNKNOWN) {
                printf("        at file offset 0x%lX (VA 0x%llX)\n",
                       SITES[i].off, SITES[i].edit_va);
                printf("        expected "); hexdump(SITES[i].window, SITES[i].window_len);
                printf("\n        found    "); hexdump(got, SITES[i].window_len);
                printf("\n");
                unknown++;
            } else if (states[i] != SITES[i].want) {
                todo++;
            }
        }
        fclose(f);
    }
    printf("\n");

    if (unknown) {
        printf("This does not look like the game build this tool was made for.\n");
        printf("Nothing has been changed.\n\n");
        printf("If the game updated, this tool is out of date and must not be used.\n");
        pause_exit(1);
    }

    /* Whole-file check: stock, or stock plus only our own edits? */
    {
        char pdig[65];
        if (!pristine_sha(path, pdig)) {
            printf("ERROR: could not read the game file for verification.\n");
            pause_exit(1);
        }
        if (strcmp(pdig, BUILD->clean_sha) != 0) {
            printf("This game file has changes in it that did not come from this tool.\n\n");
            printf("  a stock %s would be\n     %s\n", BUILD->exe, BUILD->clean_sha);
            printf("  yours, with this tool's own changes undone, is\n");
            printf("                             %s\n\n", pdig);
            printf("That usually means one of:\n");
            printf("  - the game updated (most likely)\n");
            printf("  - another mod or tool has edited CMW.exe\n");
            printf("  - the file is damaged, or the download was tampered with\n\n");
            printf("Nothing has been changed. Verify the game files in Steam and try\n");
            printf("again. If you know why it differs and want to continue anyway,\n");
            printf("run this from a command prompt with:  --allow-modified\n");
            if (!allow_modified) pause_exit(1);
            printf("\n--allow-modified given, continuing.\n\n");
        } else {
            printf("Verified: apart from this tool's own changes, the game file is stock.\n\n");
        }
    }

    /* ---------------------------------------------------------- restore
     *
     * Reconstructed from the known original bytes rather than copied from the
     * .bak. Every site has already been proven to be in one of its two known
     * states above, so writing each one back to its original value reproduces
     * the stock file byte-for-byte.
     *
     * This matters: a user who ran v1.0 without ever having a backup, then ran
     * this tool, would otherwise have a .bak containing the v1.0-PATCHED file,
     * and "restore" would hand them back the thing they were trying to undo.
     */
    if (want_restore) {
        int need = 0;
        for (i = 0; i < NSITE; i++) if (states[i] != ST_ORIGINAL) need++;
        if (!need) { printf("The game file is already original.\n"); goto round_done; }

        printf("Undo all %d change%s to the game file? [y/N] ", need, need == 1 ? "" : "s");
        if (!ask_yes(assume_yes)) { printf("\nLeft as-is.\n"); goto round_done; }

        exe_ro = ro_get(path);
        if (exe_ro == 1) ro_set(path, 0);
        {
            FILE *f = fopen(path, "r+b");
            if (!f) {
                if (exe_ro == 1) ro_set(path, 1);
                printf("\nERROR: cannot write to the game file.\n");
                printf("Close the game and Steam, then try again.\n");
                pause_exit(1);
            }
            for (i = 0; i < NSITE; i++) {
                if (states[i] == ST_ORIGINAL) continue;
                if (fseek(f, SITES[i].off + SITES[i].index, SEEK_SET) != 0 ||
                    fwrite(SITES[i].window + SITES[i].index, 1,
                           SITES[i].new_len, f) != (size_t)SITES[i].new_len) {
                    fclose(f);
                    printf("\nERROR: write failed. The game file may be incomplete -\n");
                    printf("verify the game files in Steam.\n");
                    pause_exit(1);
                }
            }
            fclose(f);
        }
        {
            FILE *f = fopen(path, "rb");
            int bad = 0;
            if (!f) { printf("\nERROR: cannot re-open for verification.\n"); pause_exit(1); }
            for (i = 0; i < NSITE; i++)
                if (!read_at(f, SITES[i].off, got, SITES[i].window_len) ||
                    window_state(got, &SITES[i]) != ST_ORIGINAL) bad = 1;
            fclose(f);
            if (exe_ro == 1) ro_set(path, 1);
            if (bad) {
                printf("\nERROR: verification failed. Verify the game files in Steam.\n");
                pause_exit(1);
            }
        }
        printf("\nOriginal restored.\n");
        printf("Your settings file was not changed. The game will simply ignore\n");
        printf("anything above 120 again.\n");
        goto round_done;
    }

    /* --------------------------------------------------------- ini path */
    if (ini_override) snprintf(ini, sizeof ini, "%s", ini_override);
    if ((ini_override || ini_path(ini, sizeof ini, BUILD)) && file_exists(ini)) {
        /* found */
    } else {
        printf("Could not find your game settings file.\n\n");
#ifdef _WIN32
        printf("It should be at:\n");
        printf("  Documents\\My Games\\Chivalry Medieval Warfare\\UDKGame\\Config\\UDKEngine.ini\n\n");
        printf("Run the game once so it creates that file, then run this again.\n");
#else
        printf("Under Proton it lives inside the game's Wine prefix, normally:\n");
        printf("  ~/.steam/steam/steamapps/compatdata/<id>/pfx/drive_c/users/steamuser/\n");
        printf("      My Games/%s/%s\n\n", BUILD->docs_subdir, BUILD->ini_rel[0]);
        printf("Every prefix under ~/.steam, ~/.local/share/Steam and ~/.wine was\n");
        printf("checked. If your Steam library is on another disk, its compatdata is\n");
        printf("next to that library instead - point at it directly:\n\n");
        printf("  ./chivunlock /path/to/CMW.exe --ini /path/to/UDKEngine.ini\n\n");
        printf("If the file does not exist at all, run the game once to create it.\n");
#endif
        pause_exit(1);
    }

    /* ------------------------------------------------------------ pick */
    hz = refresh_rate();
    if (fps > 0) {
        printf("FPS limit: %d\n\n", fps);
        goto have_fps;
    }
    printf("This sets your FPS limit and keeps the game's own frame pacing on.\n");
    printf("Pacing is what stops the teleporting and packet loss that the old\n");
    printf("uncapped method caused.\n\n");
    if (hz) printf("Your monitor reports %d Hz.\n", hz);
    else    printf("Could not read your monitor's refresh rate.\n");
    printf("FPS limit [%d]: ", hz ? hz : 165);
    fflush(stdout);
    {
        char line[64];
        if (!fgets(line, sizeof line, stdin)) { printf("\n"); pause_exit(1); }
        fps = atoi(line);
        if (fps == 0) fps = hz ? hz : 165;
    }
have_fps:
    if (fps < 30 || fps > 1000) {
        printf("\n%d is outside the range this tool will set (30-1000).\n", fps);
        printf("Nothing has been changed.\n");
        pause_exit(1);
    }
    if (fps > 300) {
        printf("\nWARNING: very high limits bring back the movement problems online,\n");
        printf("         and there is no benefit to a limit your monitor cannot display.\n");
    }
    printf("\n");

    printf("Will set the limit to %d FPS.\n", fps);
    printf("Backups:\n  %s\n  %s.bak\n\n", backup, ini);

    exe_ro = ro_get(path);
    ini_ro = ro_get(ini);
    if (exe_ro == 1 || ini_ro == 1) {
        printf("These are marked READ-ONLY:\n");
        if (exe_ro == 1) printf("  %s\n", path);
        if (ini_ro == 1) printf("  %s\n", ini);
        printf("Read-only is a file attribute, not a permission, so this does not\n");
        printf("need Administrator. The flag will be cleared while writing and put\n");
        printf("back afterwards - if you set it to stop the game overwriting your\n");
        printf("settings, it keeps doing that.\n\n");
    }

    printf("Other frame rate limits on this PC:\n");
    if (check_limiters(ini, path, fps, hz)) {
        printf("\nAre you sure you want to proceed? [y/N] ");
        if (!ask_yes(assume_yes)) { printf("\nNothing was changed.\n"); goto round_done; }
        printf("\n");
    } else {
        printf("  none found\n\n");
    }

    if (did_sibling) {
        /* They already said yes to this game when it was offered; asking a
         * second time for the same decision just reads as a stuck program. */
        printf("(already confirmed)\n\n");
    } else {
        printf("Make sure the game is CLOSED. Continue? [y/N] ");
        if (!ask_yes(assume_yes)) { printf("\nNothing was changed.\n"); goto round_done; }
        printf("\n");
    }

    /* ------------------------------------------------------- patch exe */
    if (todo == 0) {
        printf("Game file already correct, leaving it alone.\n");
    } else {
        if (file_exists(backup)) {
            printf("Backup already exists, keeping it.\n");
        } else if (!copy_file(path, backup)) {
            printf("ERROR: could not write the backup. Nothing was changed.\n");
            printf("Try running this program as Administrator.\n");
            pause_exit(1);
        } else {
            printf("Backup written.\n");
        }

        if (exe_ro == 1) ro_set(path, 0);
        {
            FILE *f = fopen(path, "r+b");
            if (!f) {
                if (exe_ro == 1) ro_set(path, 1);
                printf("ERROR: cannot write to the game file. Nothing was changed.\n");
                printf("Close the game and Steam, then try again.\n");
                pause_exit(1);
            }
            for (i = 0; i < NSITE; i++) {
                const unsigned char *bytes;
                if (states[i] == SITES[i].want) continue;
                bytes = SITES[i].want == WANT_PATCHED
                      ? SITES[i].newb
                      : SITES[i].window + SITES[i].index;
                if (fseek(f, SITES[i].off + SITES[i].index, SEEK_SET) != 0 ||
                    fwrite(bytes, 1, SITES[i].new_len, f) != (size_t)SITES[i].new_len) {
                    fclose(f);
                    revert_sites(path, states);
                    if (exe_ro == 1) ro_set(path, 1);
                    printf("ERROR: write failed. Game file put back as it was.\n");
                    pause_exit(1);
                }
            }
            fclose(f);
        }

        {
            FILE *f = fopen(path, "rb");
            int bad = 0;
            if (!f) {
                if (exe_ro == 1) ro_set(path, 1);
                printf("ERROR: cannot re-open for verification.\n");
                pause_exit(1);
            }
            for (i = 0; i < NSITE; i++)
                if (!read_at(f, SITES[i].off, got, SITES[i].window_len) ||
                    window_state(got, &SITES[i]) != SITES[i].want) bad = 1;
            fclose(f);
            if (bad) {
                revert_sites(path, states);
                if (exe_ro == 1) ro_set(path, 1);
                printf("ERROR: verification failed. Game file put back as it was.\n");
                pause_exit(1);
            }
        }
        if (exe_ro == 1) ro_set(path, 1);
        printf("Game file updated and verified.\n");
    }

    /* ------------------------------------------------------- patch ini */
    {
        int changed = 0, wrote;
        char inibak[1100], *orig;
        size_t olen = 0;
        size_t pl = strlen(ini);

        if (pl + 5 > sizeof inibak) { printf("ERROR: settings path too long.\n"); pause_exit(1); }
        memcpy(inibak, ini, pl);
        memcpy(inibak + pl, ".bak", 5);

        if (ini_ro == 1) ro_set(ini, 0);
        orig = read_whole(ini, &olen);
        wrote = ini_apply(ini, fps, &changed);

        /* The counter is not evidence. Read it back. */
        if (!wrote || !ini_verify(ini, fps)) {
            if (orig) write_whole(ini, orig, olen);
            else if (file_exists(inibak)) copy_file(inibak, ini);
            if (ini_ro == 1) ro_set(ini, 1);
            printf("\nERROR: your settings file did not take the change:\n  %s\n\n", ini);
            if (ini_ro == 1)
                printf("It is read-only and the flag could not be cleared.\n");
            else
                printf("Something else may have it open - close the game and Steam.\n");
            printf("\nThe game file is patched and fine. Set these three by hand,\n");
            printf("under [Engine.Engine] - NOT under [UnrealEd.EditorEngine],\n");
            printf("which looks almost identical and is further down the file:\n");
            printf("    bSmoothFrameRate=TRUE\n");
            printf("    MinSmoothedFrameRate=%d\n", fps);
            printf("    MaxSmoothedFrameRate=%d\n", fps);
            pause_exit(1);
        }
        if (ini_ro == 1) ro_set(ini, 1);
        printf("Settings updated and verified (%d line%s).\n",
               changed, changed == 1 ? "" : "s");
        if (ini_ro == 1) printf("Read-only put back on your settings file.\n");
        free(orig);
    }

    printf("\nDone. Start the game - you are limited to %d FPS.\n\n", fps);
    printf("DO NOT run the UNCAPFPS console command any more.\n");
    printf("  It turns the frame limiter off, which brings back the teleporting\n");
    printf("  and packet loss. The old version of this tool needed it. This one\n");
    printf("  does not.\n\n");
    driver_hints(ini);
    printf("TO CHANGE THE LIMIT\n");
    printf("  Run this program again and type a different number.\n\n");
    printf("TO UNDO EVERYTHING\n");
    printf("  Run:  ChivUnlock.exe --restore\n");
    printf("  Or verify the game files in Steam.\n");

    /*
     * The two games are separate executables with separate settings files, so
     * one run can only ever fix one of them. Rather than finish silently and
     * leave the other capped, offer it - most people who own both play both.
     */
round_done:
    if (use_menu) continue;         /* straight back to the menu */

    {
        char other[1024];
        const build_t *done_build = BUILD;
        if (!did_sibling && find_sibling(path, BUILD, other, sizeof other)) {
            const build_t *ob = (done_build == &BUILDS[0]) ? &BUILDS[1] : &BUILDS[0];
            printf("\n----------------------------------------------------------\n");
            printf("%s is installed here too:\n  %s\n\n", ob->label, other);
            printf("It has the same 120 cap and is not fixed yet.\n");
            printf("Do that now as well, at %d FPS? [y/N] ", fps);
            if (ask_yes(assume_yes)) {
                printf("\n");
                snprintf(path, sizeof path, "%s", other);
                did_sibling = 1;
                ini_override = NULL;      /* its settings file is a different one */
                continue;
            }
            printf("\nLeft alone. Run this again on that file when you want it.\n");
        }
    }
    break;
  }
    pause_exit(0);
    return 0;
}
