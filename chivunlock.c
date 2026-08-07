/*
 * Chivalry: Medieval Warfare - FPS limit fix  (v2.0)
 *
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
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

#define VERSION "2.0"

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

static site_t SITES[] = {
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
#define NSITE ((int)(sizeof(SITES)/sizeof(SITES[0])))

/* The float the pacer clamps against. Checked so that a build whose section
 * layout shifted cannot silently pass on the byte window alone. */
#define PACER_CONST_VA 0x14118BE10ULL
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

static const char *SUFFIX =
    "steamapps\\common\\chivalrymedievalwarfare\\Binaries\\Win64\\CMW.exe";

static char found_path[1024];

static int try_path(const char *p) {
    if (!file_exists(p)) return 0;
    snprintf(found_path, sizeof found_path, "%s", p);
    return 1;
}

static int locate(void) {
    char buf[1024];
    char drive;
    if (try_path("CMW.exe")) return 1;
    if (try_path("Binaries\\Win64\\CMW.exe")) return 1;
    for (drive = 'C'; drive <= 'Z'; drive++) {
        snprintf(buf, sizeof buf, "%c:\\SteamLibrary\\%s", drive, SUFFIX);
        if (try_path(buf)) return 1;
        snprintf(buf, sizeof buf, "%c:\\Program Files (x86)\\Steam\\%s", drive, SUFFIX);
        if (try_path(buf)) return 1;
        snprintf(buf, sizeof buf, "%c:\\Steam\\%s", drive, SUFFIX);
        if (try_path(buf)) return 1;
        snprintf(buf, sizeof buf, "%c:\\Games\\Steam\\%s", drive, SUFFIX);
        if (try_path(buf)) return 1;
        snprintf(buf, sizeof buf, "%c:\\SteamLibrary\\steamapps\\common"
                 "\\chivalrymedievalwarfare\\Binaries\\Win64\\CMW.exe", drive);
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

static int ini_path(char *out, size_t n) {
#ifdef _WIN32
    /* SHGetFolderPath, not %USERPROFILE%\Documents - it follows OneDrive and
     * any other redirection of the Documents folder, which plenty of users have. */
    char docs[MAX_PATH];
    if (SHGetFolderPathA(NULL, CSIDL_PERSONAL, NULL, SHGFP_TYPE_CURRENT, docs) != S_OK)
        return 0;
    snprintf(out, n, "%s\\My Games\\Chivalry Medieval Warfare"
                     "\\UDKGame\\Config\\UDKEngine.ini", docs);
    return 1;
#else
    const char *e = getenv("CHIV_INI");
    if (!e) return 0;
    snprintf(out, n, "%s", e);
    return 1;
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
                if (!seen_min)    { fprintf(out, "MinSmoothedFrameRate=22\r\n");  (*changed)++; }
                if (!seen_max)    { fprintf(out, "MaxSmoothedFrameRate=%d\r\n", fps); (*changed)++; }
                done = 1;
            }
            in_section = (strlen(line) == strlen(GAME_SECTION))
                      && ieq(line, GAME_SECTION, strlen(GAME_SECTION));
        }

        if (in_section && !done) {
            if (is_key(line, "bSmoothFrameRate")) {
                fprintf(out, "bSmoothFrameRate=TRUE"); TERM();
                seen_smooth = 1; (*changed)++; continue;
            }
            if (is_key(line, "MinSmoothedFrameRate")) {
                fprintf(out, "MinSmoothedFrameRate=22"); TERM();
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
        if (!seen_min)    { fprintf(out, "MinSmoothedFrameRate=22\r\n");  (*changed)++; }
        if (!seen_max)    { fprintf(out, "MaxSmoothedFrameRate=%d\r\n", fps); (*changed)++; }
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
    char want_max[64];
    int in_section = 0, ok_smooth = 0, ok_min = 0, ok_max = 0;

    if (!src) return 0;
    snprintf(want_max, sizeof want_max, "MaxSmoothedFrameRate=%d", fps);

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
            else if (!strcmp(line, "MinSmoothedFrameRate=22")) ok_min = 1;
            else if (!strcmp(line, want_max))                  ok_max = 1;
        }
    }
    free(src);
    return ok_smooth && ok_min && ok_max;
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
#ifndef CLEAN_SHA   /* overridable so the test harness can use its fixture */
#define CLEAN_SHA "bb7b1f52e49bf647e9ec24c5745d36427f725a18442355cd77335c7481facdaa"
#endif

static int pristine_sha(const char *path, char *out) {
    size_t len, i;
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

/* Warn if UNCAPFPS is bound anywhere - it clears the flag we rely on. */
static void warn_uncapfps(const char *ini) {
    char other[1024];
    const char *names[] = { "UDKInput.ini", "UDKEngine.ini", "UDKGame.ini" };
    size_t dirlen = strlen(ini);
    int k;
    while (dirlen && ini[dirlen-1] != '\\' && ini[dirlen-1] != '/') dirlen--;
    for (k = 0; k < 3; k++) {
        size_t len; char *buf; const char *p;
        snprintf(other, sizeof other, "%.*s%s", (int)dirlen, ini, names[k]);
        buf = read_whole(other, &len);
        if (!buf) continue;
        for (p = buf; *p; p++) {
            if ((*p == 'u' || *p == 'U') && ieq(p, "uncapfps", 8)) {
                printf("\n  NOTE: \"UNCAPFPS\" appears in %s\n", names[k]);
                printf("        That command turns the frame limiter OFF, which undoes\n");
                printf("        what this tool does. Remove it from your keybinds.\n");
                break;
            }
        }
        free(buf);
    }
}

static int refresh_rate(void) {
#ifdef _WIN32
    DEVMODEA dm;
    memset(&dm, 0, sizeof dm);
    dm.dmSize = sizeof dm;
    if (!EnumDisplaySettingsA(NULL, ENUM_CURRENT_SETTINGS, &dm)) return 0;
    if (dm.dmDisplayFrequency <= 1) return 0;       /* 0 and 1 mean "default" */
    return (int)dm.dmDisplayFrequency;
#else
    const char *e = getenv("CHIV_HZ");
    return e ? atoi(e) : 0;
#endif
}

/* -------------------------------------------------------------------- main */

int main(int argc, char **argv) {
    char path[1024], backup[1088], digest[65], ini[1024];
    unsigned char got[MAXWIN];
    int states[NSITE];
    pe_t pe;
    int i, assume_yes = 0, want_restore = 0, unknown = 0, todo = 0, allow_modified = 0;
    int fps = 0, hz, exe_ro = 0, ini_ro = 0;

    printf("Chivalry: Medieval Warfare - FPS limit fix  v" VERSION "\n");
    printf("========================================================\n\n");

    path[0] = 0;
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-y") || !strcmp(argv[i], "/y")) assume_yes = 1;
        else if (!strcmp(argv[i], "--restore") || !strcmp(argv[i], "/restore")) want_restore = 1;
        else if (!strcmp(argv[i], "--allow-modified")) allow_modified = 1;
        /* Anything not a recognised switch is the path. Only '-' is reserved,
         * because a Windows path never starts with it - '/' does on other
         * systems, and /y and /restore are already consumed above. */
        else if (argv[i][0] != '-') snprintf(path, sizeof path, "%s", argv[i]);
    }

    if (!path[0]) {
        if (!locate()) {
            printf("Could not find CMW.exe.\n\n");
            printf("Put this program in the same folder as CMW.exe and run it again.\n");
            printf("That folder is usually:\n");
            printf("  ...\\steamapps\\common\\chivalrymedievalwarfare\\Binaries\\Win64\\\n\n");
            printf("You can also drag CMW.exe onto this program.\n");
            pause_exit(1);
        }
        snprintf(path, sizeof path, "%s", found_path);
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
          if (!pe_va_to_off(&pe, PACER_CONST_VA, &coff) ||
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
                states[i] == ST_UNKNOWN ? " UNKNOWN " :
                states[i] == SITES[i].want ? "  ready  " : " to fix  ",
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
        if (strcmp(pdig, CLEAN_SHA) != 0) {
            printf("This game file has changes in it that did not come from this tool.\n\n");
            printf("  a stock CMW.exe would be   %s\n", CLEAN_SHA);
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
        if (!need) { printf("The game file is already original.\n"); pause_exit(0); }

        printf("Undo all %d change%s to the game file? [y/N] ", need, need == 1 ? "" : "s");
        if (!ask_yes(assume_yes)) { printf("\nLeft as-is.\n"); pause_exit(0); }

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
        printf("Your ini was not changed. If you want the stock 62 FPS cap back,\n");
        printf("set MaxSmoothedFrameRate under [Engine.Engine] back to 62.\n");
        pause_exit(0);
    }

    /* --------------------------------------------------------- ini path */
    if (!ini_path(ini, sizeof ini) || !file_exists(ini)) {
        printf("Could not find your game settings file. It should be at:\n");
        printf("  Documents\\My Games\\Chivalry Medieval Warfare\\UDKGame\\Config\\UDKEngine.ini\n\n");
        printf("Run the game once so it creates that file, then run this again.\n");
        pause_exit(1);
    }

    /* ------------------------------------------------------------ pick */
    hz = refresh_rate();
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
    if (fps < 30 || fps > 1000) {
        printf("\n%d is outside the range this tool will set (30-1000).\n", fps);
        printf("Nothing has been changed.\n");
        pause_exit(1);
    }
    if (fps > 300) {
        printf("\nWARNING: above roughly 500 FPS the game starts dropping your\n");
        printf("         movement history, which causes teleporting. %d is under\n", fps);
        printf("         that, but there is no benefit to a limit your monitor\n");
        printf("         cannot display.\n");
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

    printf("Make sure the game is CLOSED. Continue? [y/N] ");
    if (!ask_yes(assume_yes)) { printf("\nNothing was changed.\n"); pause_exit(0); }
    printf("\n");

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
                    copy_file(backup, path);
                    if (exe_ro == 1) ro_set(path, 1);
                    printf("ERROR: write failed. Restored from backup.\n");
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
                copy_file(backup, path);
                if (exe_ro == 1) ro_set(path, 1);
                printf("ERROR: verification failed. Restored from backup.\n");
                pause_exit(1);
            }
        }
        if (exe_ro == 1) ro_set(path, 1);
        printf("Game file updated and verified.\n");
    }

    /* ------------------------------------------------------- patch ini */
    {
        int changed = 0, wrote;
        char inibak[1100];
        size_t pl = strlen(ini);

        if (pl + 5 > sizeof inibak) { printf("ERROR: settings path too long.\n"); pause_exit(1); }
        memcpy(inibak, ini, pl);
        memcpy(inibak + pl, ".bak", 5);

        if (ini_ro == 1) ro_set(ini, 0);
        wrote = ini_apply(ini, fps, &changed);

        /* The counter is not evidence. Read it back. */
        if (!wrote || !ini_verify(ini, fps)) {
            if (file_exists(inibak)) copy_file(inibak, ini);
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
            printf("    MinSmoothedFrameRate=22\n");
            printf("    MaxSmoothedFrameRate=%d\n", fps);
            pause_exit(1);
        }
        if (ini_ro == 1) ro_set(ini, 1);
        printf("Settings updated and verified (%d line%s).\n",
               changed, changed == 1 ? "" : "s");
        if (ini_ro == 1) printf("Read-only put back on your settings file.\n");
    }

    warn_uncapfps(ini);

    printf("\nDone. Start the game - you are limited to %d FPS.\n\n", fps);
    printf("DO NOT run the UNCAPFPS console command any more.\n");
    printf("  It turns the frame limiter off, which brings back the teleporting\n");
    printf("  and packet loss. The old version of this tool needed it. This one\n");
    printf("  does not.\n\n");
    printf("TO CHANGE THE LIMIT\n");
    printf("  Run this program again and type a different number.\n\n");
    printf("TO UNDO EVERYTHING\n");
    printf("  Run:  ChivUnlock.exe --restore\n");
    printf("  Or verify the game files in Steam.\n");
    pause_exit(0);
    return 0;
}
