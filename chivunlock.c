/*
 * Chivalry: Medieval Warfare - online FPS unlocker
 *
 * Standalone, no dependencies. Removes the compiled-in online frame-rate
 * ceilings from CMW.exe:
 *
 *   1. Bypasses the netdriver branch in UGameEngine::GetMaxTickRate so it
 *      never computes a cap  (VA 0x140463F4F, file 0x46334F: 0F 84 -> 90 E9)
 *   2. Stops MaxSmoothedFrameRate being clamped to 120.0f at config load
 *      (VA 0x1404438D8, file 0x442CD8: 73 -> EB)
 *
 * Verifies a byte window around every edit before writing anything, backs the
 * original up to CMW.exe.bak, and re-verifies from disk afterwards. Fails
 * closed: if anything does not match exactly, nothing is written.
 *
 * Build (from Linux):
 *   x86_64-w64-mingw32-gcc -O2 -s -static -o ChivUnlock.exe chivunlock.c
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#define VERSION "1.0"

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

/* ----------------------------------------------------------------- patches */

#define CLEAN_SHA "bb7b1f52e49bf647e9ec24c5745d36427f725a18442355cd77335c7481facdaa"
#define MAXWIN 24

typedef struct {
    const char *name;
    const char *what;
    unsigned long long va;   /* virtual address, for reference */
    long   window_off;
    int    window_len;
    unsigned char window[MAXWIN];
    int    index;
    int    new_len;
    unsigned char newb[4];
} patch_t;

static patch_t PATCHES[] = {
  { "netdriver-bypass",
    "stop the engine computing an online frame-rate cap at all",
    0x140463F4FULL, 0x46334C, 9,
    {0x48,0x85,0xC9, 0x0F,0x84,0x43,0x01,0x00,0x00},
    3, 2, {0x90,0xE9} },

  { "smoothing-120-ceiling",
    "stop MaxSmoothedFrameRate being forced down to 120",
    0x1404438D8ULL, 0x442CD1, 19,
    {0x0F,0x2F,0x83,0x00,0x07,0x00,0x00, 0x73,0x0A,
     0xC7,0x83,0x00,0x07,0x00,0x00, 0x00,0x00,0xF0,0x42},
    7, 1, {0xEB} },
};
#define NPATCH ((int)(sizeof(PATCHES)/sizeof(PATCHES[0])))

enum { ST_CLEAN, ST_PATCHED, ST_UNKNOWN };

static int window_state(const unsigned char *got, const patch_t *p) {
    unsigned char want[MAXWIN];
    if (memcmp(got, p->window, p->window_len) == 0) return ST_CLEAN;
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

static int read_window(FILE *f, long off, unsigned char *buf, int n) {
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

static void pause_exit(int code) {
    printf("\nPress Enter to close...");
    fflush(stdout);
    getchar();
    exit(code);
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
    }
    return 0;
}

/* -------------------------------------------------------------------- main */

int main(int argc, char **argv) {
    char path[1024], backup[1088], digest[65];
    unsigned char got[MAXWIN];
    int states[NPATCH];
    int i, assume_yes = 0, want_restore = 0, clean = 0, patched = 0, unknown = 0;

    printf("Chivalry: Medieval Warfare - online FPS unlocker v" VERSION "\n");
    printf("=========================================================\n\n");

    path[0] = 0;
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-y") || !strcmp(argv[i], "/y")) assume_yes = 1;
        else if (!strcmp(argv[i], "--restore") || !strcmp(argv[i], "/restore")) want_restore = 1;
        else snprintf(path, sizeof path, "%s", argv[i]);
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

    /* hash */
    {
        FILE *f = fopen(path, "rb");
        if (!f) { printf("\nERROR: cannot open that file.\n"); pause_exit(1); }
        sha256_t c; sha256_init(&c);
        unsigned char buf[65536]; size_t n;
        while ((n = fread(buf, 1, sizeof buf, f)) > 0) sha256_update(&c, buf, n);
        fclose(f);
        sha256_final(&c, digest);
    }
    printf("SHA-256   : %s\n\n", digest);

    /* inspect */
    {
        FILE *f = fopen(path, "rb");
        if (!f) { printf("ERROR: cannot open that file.\n"); pause_exit(1); }
        for (i = 0; i < NPATCH; i++) {
            if (!read_window(f, PATCHES[i].window_off, got, PATCHES[i].window_len)) {
                printf("ERROR: file is too small - this is not CMW.exe.\n");
                fclose(f); pause_exit(1);
            }
            states[i] = window_state(got, &PATCHES[i]);
            printf("  [%s] %s\n",
                states[i] == ST_CLEAN   ? "not applied" :
                states[i] == ST_PATCHED ? "  applied  " : "  UNKNOWN  ",
                PATCHES[i].what);
            if (states[i] == ST_UNKNOWN) {
                printf("        at file offset 0x%lX\n", PATCHES[i].window_off);
                printf("        expected "); hexdump(PATCHES[i].window, PATCHES[i].window_len);
                printf("\n        found    "); hexdump(got, PATCHES[i].window_len);
                printf("\n");
            }
            if (states[i] == ST_CLEAN)   clean++;
            if (states[i] == ST_PATCHED) patched++;
            if (states[i] == ST_UNKNOWN) unknown++;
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

    /* restore */
    if (want_restore || (patched == NPATCH && clean == 0)) {
        if (patched == 0) { printf("Nothing to restore - the game is already original.\n"); pause_exit(0); }
        printf("The FPS unlock is already applied.\n\n");
        if (!file_exists(backup)) {
            printf("No backup found next to the game (%s).\n", backup);
            printf("Use Steam > Chivalry > Properties > Installed Files >\n");
            printf("Verify integrity of game files to restore the original.\n");
            pause_exit(0);
        }
        printf("Restore the ORIGINAL game file from the backup? [y/N] ");
        fflush(stdout);
        if (!assume_yes) {
            int ch = getchar();
            if (ch != 'y' && ch != 'Y') { printf("\nLeft as-is.\n"); pause_exit(0); }
            while (ch != '\n' && ch != EOF) ch = getchar();
        } else printf("y\n");
        if (!copy_file(backup, path)) { printf("\nERROR: restore failed.\n"); pause_exit(1); }
        printf("\nOriginal restored. The FPS cap is back to normal.\n");
        pause_exit(0);
    }

    /* apply */
    printf("This will remove the 90 FPS online cap.\n");
    printf("A backup will be saved as:\n  %s\n\n", backup);
    printf("Make sure the game is CLOSED. Continue? [y/N] ");
    fflush(stdout);
    if (!assume_yes) {
        int ch = getchar();
        if (ch != 'y' && ch != 'Y') { printf("\nNothing was changed.\n"); pause_exit(0); }
        while (ch != '\n' && ch != EOF) ch = getchar();
    } else printf("y\n");
    printf("\n");

    if (file_exists(backup)) {
        printf("Backup already exists, keeping it.\n");
    } else if (!copy_file(path, backup)) {
        printf("ERROR: could not write the backup. Nothing was changed.\n");
        printf("Try running this program as Administrator.\n");
        pause_exit(1);
    } else {
        printf("Backup written.\n");
    }

    {
        FILE *f = fopen(path, "r+b");
        if (!f) {
            printf("ERROR: cannot write to the game file. Nothing was changed.\n");
            printf("Close the game and Steam, then try again as Administrator.\n");
            pause_exit(1);
        }
        for (i = 0; i < NPATCH; i++) {
            if (states[i] != ST_CLEAN) continue;
            if (fseek(f, PATCHES[i].window_off + PATCHES[i].index, SEEK_SET) != 0 ||
                fwrite(PATCHES[i].newb, 1, PATCHES[i].new_len, f) != (size_t)PATCHES[i].new_len) {
                fclose(f);
                printf("ERROR: write failed. Restoring from backup.\n");
                copy_file(backup, path);
                pause_exit(1);
            }
        }
        fclose(f);
    }

    /* verify */
    {
        FILE *f = fopen(path, "rb");
        int bad = 0;
        if (!f) { printf("ERROR: cannot re-open for verification.\n"); pause_exit(1); }
        for (i = 0; i < NPATCH; i++) {
            if (!read_window(f, PATCHES[i].window_off, got, PATCHES[i].window_len) ||
                window_state(got, &PATCHES[i]) != ST_PATCHED) bad = 1;
        }
        fclose(f);
        if (bad) {
            printf("ERROR: verification failed. Restoring from backup.\n");
            copy_file(backup, path);
            pause_exit(1);
        }
    }

    printf("Done - both changes applied and verified.\n\n");
    printf("HOW TO USE IT\n");
    printf("  1. Start the game.\n");
    printf("  2. Open the console and type:  UNCAPFPS\n");
    printf("  3. Join a server. Your FPS is no longer limited to 90.\n\n");
    printf("You must run UNCAPFPS each time you start the game.\n\n");
    printf("TO UNDO\n");
    printf("  Run this program again and answer y, or verify the game files in Steam.\n");
    pause_exit(0);
    return 0;
}
