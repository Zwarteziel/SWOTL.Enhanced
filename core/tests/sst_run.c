/* Runs SingleStepTests converted with sst_convert.py on the core's processor:
 *   cc -O2 -Ipc tests/sst_run.c pc/cpu86.c -o sst86            (8086 / 286)
 *   cc -O2 -DCORE_CPU386 -Ipc tests/sst_run.c pc/cpu386.c -o sst386
 *   sst86 <tests.txt> [8086|8088|moo]
 *     8088: the 8088 tests (addresses wrap at 1 MB); 8086: the same with CPU
 *     model 8086 (the XT); moo: the 286 and 386 tests, which end with the
 *     HLT after the instruction (it is run too)
 * Prints the tests that fail (at most 2 per file) and the totals.
 * GPL-3.0-or-later. */
#include "cpu.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t in8(void *h, uint16_t p) { (void)h; (void)p; return 0xFF; }
static void out8(void *h, uint16_t p, uint8_t v) { (void)h; (void)p; (void)v; }

static const char *rnames[] = {"ax", "cx", "dx", "bx", "sp", "bp", "si", "di"};
static const char *snames[] = {"es", "cs", "ss", "ds", "fs", "gs"};

/* register by name: 0-7 general, 10-15 segment, 20 ip, 21 flags, -1 other */
static int reg_id(const char *n, int *wide) {
    *wide = 0;
    if (n[0] == 'e' && strlen(n) == 3) { *wide = 1; n++; }
    for (int i = 0; i < 8; i++) if (!strcmp(n, rnames[i])) return i;
    for (int i = 0; i < 6; i++) if (!strcmp(n, snames[i])) return 10 + i;
    if (!strcmp(n, "ip") || !strcmp(n, "eip")) return 20;
    if (!strcmp(n, "flags") || !strcmp(n, "eflags")) return 21;
    return -1;
}

static char line[1 << 20];
static uint8_t mem[MEM_SIZE];

int main(int argc, char **argv) {
    FILE *f = fopen(argv[1], "r");
    if (!f) { perror(argv[1]); return 1; }
    int model = argc > 2 && !strcmp(argv[2], "8086") ? CPU_8086 : CPU_286;
    int wrap = argc > 2 && (!strcmp(argv[2], "8086") || !strcmp(argv[2], "8088"));
    int moo = argc > 2 && !strcmp(argv[2], "moo");
#ifdef CORE_CPU386
    model = CPU_386;
#endif
    CPU c; memset(&c, 0, sizeof c);
    c.mem = mem; c.in8 = in8; c.out8 = out8; cpu_reset(&c); c.model = model; c.rom_writable = 1; c.a20 = !wrap;
    long ntest = 0, nfail = 0; int fails_file = 0; char file[64] = "", key[64], name[512]; unsigned mask = 0xFFFF;
    struct { int id, wide; uint32_t v; } fin[32]; int nfin = 0;
    static uint32_t fa[8192]; static uint8_t fv[8192]; int nfa = 0;
    static uint32_t xa[16]; int nxa = 0;
    int skip = 0;
    while (fgets(line, sizeof line, f)) {
        char *p = line;
        if (line[0] == 'T') {
            sscanf(line, "T %63s %x %511s", key, &mask, name);
            if (strcmp(file, key)) { if (file[0] && fails_file) printf("  %s: %d fails\n", file, fails_file); strcpy(file, key); fails_file = 0; }
            skip = 0;
        } else if (line[0] == 'I') {
            p += 2;
            char n[16]; unsigned long v; int k;
            while (sscanf(p, " %15[a-z0-9]=%lu%n", n, &v, &k) == 2) {
                p += k; int wide, id = reg_id(n, &wide);
                if (id >= 0 && id < 8) {
#ifdef CORE_CPU386
                    c.r[id] = (uint32_t)v;
#else
                    c.r[id] = (uint16_t)v;
#endif
                } else if (id >= 10 && id < 16) { if (id - 10 < (int)(sizeof c.s / sizeof c.s[0])) c.s[id - 10] = (uint16_t)v; }
                else if (id == 20) { if (v > 0xFFFF) skip = 1; c.ip = (uint16_t)v; }
                else if (id == 21) c.fl = (uint16_t)v | 2;
            }
        } else if (line[0] == 'M' || line[0] == 'N' || line[0] == 'X') {
            int n, k; p += 1; sscanf(p, "%d%n", &n, &k); p += k;
            if (line[0] == 'X') nxa = 0; else if (line[0] == 'N') nfa = 0;
            for (int i = 0; i < n; i++) {
                unsigned long a, v = 0;
                if (line[0] == 'X') { sscanf(p, "%lu%n", &a, &k); p += k; if (nxa < 16) xa[nxa++] = (uint32_t)a; continue; }
                sscanf(p, "%lu %lu%n", &a, &v, &k); p += k;
                if (a >= MEM_SIZE) { skip = 1; continue; }
                if (line[0] == 'M') mem[a] = (uint8_t)v;
                else if (nfa < 8192) { fa[nfa] = (uint32_t)a; fv[nfa++] = (uint8_t)v; }
            }
            if (line[0] != 'X') continue;
            /* X is the last line of a test: run it */
            if (skip) continue;
            c.halted = 0; c.fault = 0;
            cpu_step(&c);   /* one instruction (cpu_run would run on after STI) */
            if (moo && !c.halted) cpu_step(&c);   /* the HLT */
            int bad = 0;
            for (int i = 0; i < nfin; i++) {
                int id = fin[i].id; uint32_t want = fin[i].v, got;
                if (id >= 0 && id < 8) {
#ifdef CORE_CPU386
                    got = fin[i].wide ? c.r[id] : (uint16_t)c.r[id]; if (!fin[i].wide) want &= 0xFFFF;
#else
                    got = c.r[id]; want &= 0xFFFF;
#endif
                    if (got != want) bad |= 1;
                } else if (id >= 10 && id < 16) { if (id - 10 < (int)(sizeof c.s / sizeof c.s[0]) && c.s[id - 10] != (uint16_t)want) bad |= 2; }
                else if (id == 20) { if (c.ip != (uint16_t)want) bad |= 4; }
                else if (id == 21) { if (((c.fl ^ want) & mask & 0xFFFF) != 0) bad |= 8; }
            }
            for (int i = 0; i < nfa; i++) {
                int x = 0;
                for (int j = 0; j < nxa; j++) if (xa[j] == fa[i]) x = 1;
                if (!x && mem[fa[i]] != fv[i]) bad |= 16;
            }
            ntest++;
            if (bad) {
                nfail++; fails_file++;
                if (fails_file <= 2) printf("FAIL %s %s bad=%d ip=%04X fl=%04X mask=%04X\n", key, name, bad, c.ip, (unsigned)c.fl & 0xFFFF, mask);
            }
        } else if (line[0] == 'F') {
            p += 2; nfin = 0;
            char n[16]; unsigned long v; int k;
            while (sscanf(p, " %15[a-z0-9]=%lu%n", n, &v, &k) == 2 && nfin < 32) {
                p += k; int wide, id = reg_id(n, &wide);
                if (id < 0) continue;
                fin[nfin].id = id; fin[nfin].wide = wide; fin[nfin].v = (uint32_t)v; nfin++;
            }
        }
    }
    if (fails_file) printf("  %s: %d fails\n", file, fails_file);
    printf("tests=%ld fails=%ld\n", ntest, nfail);
    return 0;
}
