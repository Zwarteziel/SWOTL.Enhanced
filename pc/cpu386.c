/* ZWZ.DOS.Enhanced.Core - 80386 real-mode interpreter (from BloodNet and
 * Shadow Sorcerer Enhanced); build with -DCORE_CPU386 (core.sh: CORE_CPU=386).
 * Operand-size (66h) and address-size (67h) prefixes, 32-bit registers,
 * FS/GS and the 0Fh instructions of the 386. No protected mode, no
 * coprocessor (x87 instructions are skipped, as on a PC without one).
 * Flags are computed eagerly. GPL-3.0-or-later. */
#ifndef CORE_CPU386
#error "pc/cpu386.c needs -DCORE_CPU386 (core.sh: CORE_CPU=386)"
#endif
#include "cpu.h"
#include <stdio.h>
#include <string.h>

/* 16-bit and 8-bit register helpers */
static inline void set16(CPU *c, int i, uint16_t v) { c->r[i] = (c->r[i] & 0xFFFF0000u) | v; }

static uint8_t parity_tab[256];

/* ---------------------------------------------------------------- memory */
uint8_t mem_rb(CPU *c, uint32_t a) {
    if (a >= 0xA0000 && a < 0xB0000 && c->vga_hooked) return c->vga_rd(c->host, a);
    if (a >= 0xE0000 && a < 0xF0000) { uint8_t *w = c->ems_win[(a >> 14) & 3]; if (w) return w[a & 0x3FFF]; }
    if (a >= MEM_SIZE) a &= 0xFFFFF;
    return c->mem[a];
}
void mem_wb(CPU *c, uint32_t a, uint8_t v) {
    if (a >= 0xA0000) {
        if (a < 0xB0000) {
            c->vram_writes++;
            if (c->vga_hooked) { c->vga_wr(c->host, a, v); return; }
        } else if (a >= 0xE0000 && a < 0xF0000 && c->ems_win[(a >> 14) & 3]) {
            c->ems_win[(a >> 14) & 3][a & 0x3FFF] = v; return;   /* EMS page frame */
        } else if (a >= 0xF0000 && a < 0x100000 && !c->rom_writable) {
            return; /* BIOS ROM */
        }
        if (a >= MEM_SIZE) a &= 0xFFFFF;
    }
    c->mem[a] = v;
}
uint16_t mem_rw(CPU *c, uint32_t a) { return (uint16_t)(mem_rb(c, a) | (mem_rb(c, a + 1) << 8)); }
void mem_ww(CPU *c, uint32_t a, uint16_t v) { mem_wb(c, a, (uint8_t)v); mem_wb(c, a + 1, (uint8_t)(v >> 8)); }

static inline uint8_t rb(CPU *c, uint16_t s, uint32_t o) {
    uint32_t a = cpu_lin(c, s, o);
    if (a < 0xA0000) return c->mem[a];
    return mem_rb(c, a);
}
static inline uint16_t rw(CPU *c, uint16_t s, uint32_t o) {
    uint32_t a = cpu_lin(c, s, o);
    if (a < 0x9FFFF) return (uint16_t)(c->mem[a] | (c->mem[a + 1] << 8));
    return (uint16_t)(mem_rb(c, a) | (mem_rb(c, cpu_lin(c, s, o + 1)) << 8));
}
static inline uint32_t rd(CPU *c, uint16_t s, uint32_t o) {
    uint32_t a = cpu_lin(c, s, o);
    if (a < 0x9FFFD) { uint32_t v; memcpy(&v, c->mem + a, 4); return v; }
    return (uint32_t)rw(c, s, o) | ((uint32_t)rw(c, s, o + 2) << 16);
}
static inline void wb(CPU *c, uint16_t s, uint32_t o, uint8_t v) {
    uint32_t a = cpu_lin(c, s, o);
    if (a < 0xA0000) { c->mem[a] = v; return; }
    mem_wb(c, a, v);
}
static inline void ww(CPU *c, uint16_t s, uint32_t o, uint16_t v) {
    uint32_t a = cpu_lin(c, s, o);
    if (a < 0x9FFFF) { c->mem[a] = (uint8_t)v; c->mem[a + 1] = (uint8_t)(v >> 8); return; }
    mem_wb(c, a, (uint8_t)v); mem_wb(c, cpu_lin(c, s, o + 1), (uint8_t)(v >> 8));
}
static inline void wd(CPU *c, uint16_t s, uint32_t o, uint32_t v) {
    uint32_t a = cpu_lin(c, s, o);
    if (a < 0x9FFFD) { memcpy(c->mem + a, &v, 4); return; }
    ww(c, s, o, (uint16_t)v); ww(c, s, o + 2, (uint16_t)(v >> 16));
}
static inline uint32_t rmem(CPU *c, uint16_t s, uint32_t o, int sz) {
    return sz == 1 ? rb(c, s, o) : (sz == 2 ? rw(c, s, o) : rd(c, s, o));
}
static inline void wmem(CPU *c, uint16_t s, uint32_t o, int sz, uint32_t v) {
    if (sz == 1) wb(c, s, o, (uint8_t)v); else if (sz == 2) ww(c, s, o, (uint16_t)v); else wd(c, s, o, v);
}

/* the stack is always 16-bit in real mode */
void cpu_push(CPU *c, uint16_t v) { uint16_t sp = (uint16_t)(c->r[SP] - 2); set16(c, SP, sp); ww(c, c->s[SS], sp, v); }
uint16_t cpu_pop(CPU *c) { uint16_t sp = (uint16_t)c->r[SP]; uint16_t v = rw(c, c->s[SS], sp); set16(c, SP, (uint16_t)(sp + 2)); return v; }
static void push32(CPU *c, uint32_t v) { uint16_t sp = (uint16_t)(c->r[SP] - 4); set16(c, SP, sp); wd(c, c->s[SS], sp, v); }
static uint32_t pop32(CPU *c) { uint16_t sp = (uint16_t)c->r[SP]; uint32_t v = rd(c, c->s[SS], sp); set16(c, SP, (uint16_t)(sp + 4)); return v; }
static inline void pushv(CPU *c, uint32_t v, int os32) { if (os32) push32(c, v); else cpu_push(c, (uint16_t)v); }
static inline uint32_t popv(CPU *c, int os32) { return os32 ? pop32(c) : cpu_pop(c); }

static inline uint8_t fetch8(CPU *c) { uint8_t v = rb(c, c->s[CS], c->ip); c->ip++; return v; }
static inline uint16_t fetch16(CPU *c) { uint16_t v = rw(c, c->s[CS], c->ip); c->ip += 2; return v; }
static inline uint32_t fetch32(CPU *c) { uint32_t v = rd(c, c->s[CS], c->ip); c->ip += 4; return v; }
static inline uint32_t fetchsz(CPU *c, int sz) { return sz == 1 ? fetch8(c) : (sz == 2 ? fetch16(c) : fetch32(c)); }

/* registers by operand size; byte registers: AL CL DL BL AH CH DH BH */
static inline uint32_t getreg(CPU *c, int r, int sz) {
    if (sz == 4) return c->r[r];
    if (sz == 2) return (uint16_t)c->r[r];
    return r < 4 ? (uint8_t)c->r[r] : (uint8_t)(c->r[r - 4] >> 8);
}
static inline void setreg(CPU *c, int r, int sz, uint32_t v) {
    if (sz == 4) c->r[r] = v;
    else if (sz == 2) c->r[r] = (c->r[r] & 0xFFFF0000u) | (uint16_t)v;
    else if (r < 4) c->r[r] = (c->r[r] & 0xFFFFFF00u) | (uint8_t)v;
    else c->r[r - 4] = (c->r[r - 4] & 0xFFFF00FFu) | ((uint32_t)(uint8_t)v << 8);
}

void cpu_reset(CPU *c) {
    for (int i = 0; i < 256; i++) {
        int p = 0;
        for (int b = 0; b < 8; b++) p ^= (i >> b) & 1;
        parity_tab[i] = p ? 0 : F_PF;
    }
    memset(c->r, 0, sizeof c->r);
    memset(c->s, 0, sizeof c->s);
    c->fl = 0x0002;
    c->ip = 0;
    c->cr0 = 0x00000010;
    c->halted = 0;
    c->icount = 0;
    c->model = CPU_386;
}

void cpu_interrupt(CPU *c, uint8_t num) {
    cpu_push(c, (uint16_t)c->fl);
    cpu_push(c, c->s[CS]);
    cpu_push(c, c->ip);
    c->fl &= ~(uint32_t)(F_IF | F_TF);
    c->ip = rw(c, 0, (uint16_t)(num * 4));
    c->s[CS] = rw(c, 0, (uint16_t)(num * 4 + 2));
    c->halted = 0;
}

/* ---------------------------------------------------------------- flags */
static inline uint32_t szmask(int sz) { return sz == 1 ? 0xFFu : (sz == 2 ? 0xFFFFu : 0xFFFFFFFFu); }
static inline uint32_t szsign(int sz) { return sz == 1 ? 0x80u : (sz == 2 ? 0x8000u : 0x80000000u); }

static inline void set_szp(CPU *c, uint32_t res, int sz) {
    c->fl &= ~(uint32_t)(F_SF | F_ZF | F_PF);
    res &= szmask(sz);
    if (res & szsign(sz)) c->fl |= F_SF;
    if (!res) c->fl |= F_ZF;
    c->fl |= parity_tab[res & 0xFF];
}
#define SETF(f, cond) do { if (cond) c->fl |= (f); else c->fl &= ~(uint32_t)(f); } while (0)

/* op: 0 add,1 or,2 adc,3 sbb,4 and,5 sub,6 xor,7 cmp */
static uint32_t alu(CPU *c, int op, uint32_t a, uint32_t b, int sz) {
    uint32_t mask = szmask(sz), sign = szsign(sz);
    uint64_t res; uint32_t cf;
    a &= mask; b &= mask;
    switch (op) {
    case 0: case 2:
        cf = (op == 2) ? (c->fl & F_CF) : 0;
        res = (uint64_t)a + b + cf;
        SETF(F_CF, res > mask);
        SETF(F_OF, ((a ^ (uint32_t)res) & (b ^ (uint32_t)res) & sign) != 0);
        SETF(F_AF, ((a ^ b ^ (uint32_t)res) & 0x10) != 0);
        set_szp(c, (uint32_t)res, sz);
        return (uint32_t)res & mask;
    case 3: case 5: case 7:
        cf = (op == 3) ? (c->fl & F_CF) : 0;
        res = (uint64_t)a - b - cf;
        SETF(F_CF, (uint64_t)a < (uint64_t)b + cf);
        SETF(F_OF, ((a ^ b) & (a ^ (uint32_t)res) & sign) != 0);
        SETF(F_AF, ((a ^ b ^ (uint32_t)res) & 0x10) != 0);
        set_szp(c, (uint32_t)res, sz);
        return (uint32_t)res & mask;
    case 1: res = a | b; break;
    case 4: res = a & b; break;
    default: res = a ^ b; break;
    }
    c->fl &= ~(uint32_t)(F_CF | F_OF | F_AF);
    set_szp(c, (uint32_t)res, sz);
    return (uint32_t)res & mask;
}

static uint32_t inc_dec(CPU *c, uint32_t a, int dec, int sz) {
    uint32_t cf = c->fl & F_CF;
    uint32_t r = alu(c, dec ? 5 : 0, a, 1, sz);
    c->fl = (c->fl & ~(uint32_t)F_CF) | cf;
    return r;
}

/* shifts/rotates: op 0 rol,1 ror,2 rcl,3 rcr,4 shl,5 shr,6 sal(=shl),7 sar */
static uint32_t shift(CPU *c, int op, uint32_t v, uint8_t cnt, int sz) {
    int bits = sz * 8;
    uint32_t mask = szmask(sz), sign = szsign(sz);
    cnt &= 0x1F;
    if (!cnt) return v & mask;
    uint32_t x = v & mask;
    int cf = 0;
    switch (op) {
    case 0: {
        int n = cnt % bits;
        if (n) x = ((x << n) | (x >> (bits - n))) & mask;
        cf = x & 1;
        SETF(F_CF, cf);
        SETF(F_OF, ((x & sign) != 0) ^ cf);
        break;
    }
    case 1: {
        int n = cnt % bits;
        if (n) x = ((x >> n) | (x << (bits - n))) & mask;
        cf = (x & sign) != 0;
        SETF(F_CF, cf);
        SETF(F_OF, (((x << 1) ^ x) & sign) != 0);
        break;
    }
    case 2:
        cf = (c->fl & F_CF) != 0;
        for (int i = 0; i < cnt; i++) { int nc = (x & sign) != 0; x = ((x << 1) | (uint32_t)cf) & mask; cf = nc; }
        SETF(F_CF, cf);
        SETF(F_OF, ((x & sign) != 0) ^ cf);
        break;
    case 3:
        cf = (c->fl & F_CF) != 0;
        for (int i = 0; i < cnt; i++) {
            if (i == cnt - 1) SETF(F_OF, (((x & sign) != 0) ^ cf));
            int nc = x & 1; x = (x >> 1) | (cf ? sign : 0); cf = nc;
        }
        SETF(F_CF, cf);
        break;
    case 4: case 6:
        cf = cnt <= bits ? (int)((x >> (bits - cnt)) & 1) : 0;
        x = cnt < bits ? (x << cnt) & mask : 0;
        SETF(F_CF, cf);
        SETF(F_OF, ((x & sign) != 0) ^ cf);
        SETF(F_AF, 0);
        set_szp(c, x, sz);
        break;
    case 5:
        SETF(F_OF, (x & sign) != 0);
        cf = cnt <= bits ? (int)((x >> (cnt - 1)) & 1) : 0;
        x = cnt < bits ? x >> cnt : 0;
        SETF(F_CF, cf);
        SETF(F_AF, 0);
        set_szp(c, x, sz);
        break;
    case 7: {
        int32_t sx = sz == 4 ? (int32_t)x : (sz == 2 ? (int16_t)x : (int8_t)x);
        int n = cnt >= bits ? bits - 1 : cnt;
        cf = (int)((sx >> (n - 1)) & 1);
        sx >>= n;
        if (cnt >= bits) cf = sx & 1;
        x = (uint32_t)sx & mask;
        SETF(F_CF, cf);
        SETF(F_OF, 0);
        SETF(F_AF, 0);
        set_szp(c, x, sz);
        break;
    }
    }
    return x;
}

/* ---------------------------------------------------------------- decode */
typedef struct {
    int mod, reg, rm;
    uint16_t seg;      /* segment value */
    uint32_t off;
} ModRM;

static int seg_ovr;    /* -1 none, else segment index */
static int os32, as32; /* operand / address size prefixes */

static void decode_modrm(CPU *c, ModRM *m) {
    uint8_t b = fetch8(c);
    m->mod = b >> 6; m->reg = (b >> 3) & 7; m->rm = b & 7;
    if (m->mod == 3) return;
    int seg = DS;
    uint32_t off = 0;
    if (!as32) {
        switch (m->rm) {
        case 0: off = (uint16_t)(c->r[BX] + c->r[SI]); break;
        case 1: off = (uint16_t)(c->r[BX] + c->r[DI]); break;
        case 2: off = (uint16_t)(c->r[BP] + c->r[SI]); seg = SS; break;
        case 3: off = (uint16_t)(c->r[BP] + c->r[DI]); seg = SS; break;
        case 4: off = (uint16_t)c->r[SI]; break;
        case 5: off = (uint16_t)c->r[DI]; break;
        case 6:
            if (m->mod == 0) off = fetch16(c);
            else { off = (uint16_t)c->r[BP]; seg = SS; }
            break;
        case 7: off = (uint16_t)c->r[BX]; break;
        }
        if (m->mod == 1) off += (uint32_t)(int32_t)(int8_t)fetch8(c);
        else if (m->mod == 2) off += fetch16(c);
        off &= 0xFFFF;
    } else {
        int rm = m->rm;
        if (rm == 4) {
            uint8_t sib = fetch8(c);
            int ss = sib >> 6, idx = (sib >> 3) & 7, base = sib & 7;
            if (base == 5 && m->mod == 0) off = fetch32(c);
            else { off = c->r[base]; if (base == ESP || base == EBP) seg = SS; }
            if (idx != 4) off += c->r[idx] << ss;
        } else if (rm == 5 && m->mod == 0) {
            off = fetch32(c);
        } else {
            off = c->r[rm];
            if (rm == EBP) seg = SS;
        }
        if (m->mod == 1) off += (uint32_t)(int32_t)(int8_t)fetch8(c);
        else if (m->mod == 2) off += fetch32(c);
    }
    m->off = off;
    m->seg = c->s[seg_ovr >= 0 ? seg_ovr : seg];
}

static inline uint32_t rm_read(CPU *c, ModRM *m, int sz) { return m->mod == 3 ? getreg(c, m->rm, sz) : rmem(c, m->seg, m->off, sz); }
static inline void rm_write(CPU *c, ModRM *m, int sz, uint32_t v) { if (m->mod == 3) setreg(c, m->rm, sz, v); else wmem(c, m->seg, m->off, sz, v); }

static uint32_t port_in(CPU *c, uint16_t p, int sz) {
    uint32_t v = c->in8(c->host, p);
    if (sz >= 2) v |= (uint32_t)c->in8(c->host, (uint16_t)(p + 1)) << 8;
    if (sz == 4) { v |= (uint32_t)c->in8(c->host, (uint16_t)(p + 2)) << 16; v |= (uint32_t)c->in8(c->host, (uint16_t)(p + 3)) << 24; }
    return v;
}
static void port_out(CPU *c, uint16_t p, int sz, uint32_t v) {
    c->out8(c->host, p, (uint8_t)v);
    if (sz >= 2) c->out8(c->host, (uint16_t)(p + 1), (uint8_t)(v >> 8));
    if (sz == 4) { c->out8(c->host, (uint16_t)(p + 2), (uint8_t)(v >> 16)); c->out8(c->host, (uint16_t)(p + 3), (uint8_t)(v >> 24)); }
}

static void div_fault(CPU *c) {
    c->ip = c->op_ip; c->s[CS] = c->op_cs;
    cpu_interrupt(c, 0);
}

static int cond(CPU *c, int cc) {
    uint32_t f = c->fl; int r;
    switch (cc >> 1) {
    case 0: r = (f & F_OF) != 0; break;
    case 1: r = (f & F_CF) != 0; break;
    case 2: r = (f & F_ZF) != 0; break;
    case 3: r = (f & (F_CF | F_ZF)) != 0; break;
    case 4: r = (f & F_SF) != 0; break;
    case 5: r = (f & F_PF) != 0; break;
    case 6: r = ((f & F_SF) != 0) != ((f & F_OF) != 0); break;
    default: r = (f & F_ZF) || (((f & F_SF) != 0) != ((f & F_OF) != 0)); break;
    }
    return (cc & 1) ? !r : r;
}

/* ---------------------------------------------------------------- strings */
static inline uint32_t sreg_get(CPU *c, int r) { return as32 ? c->r[r] : (uint16_t)c->r[r]; }
static inline void sreg_add(CPU *c, int r, int32_t d) {
    if (as32) c->r[r] += (uint32_t)d; else set16(c, r, (uint16_t)(c->r[r] + (uint32_t)d));
}

static void string_op(CPU *c, uint8_t op, int rep) {
    int sz = (op & 1) ? (os32 ? 4 : 2) : 1;
    int32_t d = (c->fl & F_DF) ? -sz : sz;
    uint16_t sseg = c->s[seg_ovr >= 0 ? seg_ovr : DS];
    /* fast path: REP MOVSB/W/D and STOSB/W/D forward in plain RAM */
    if (rep && !(c->fl & F_DF) && (op == 0xA4 || op == 0xA5 || op == 0xAA || op == 0xAB)) {
        uint32_t n = sreg_get(c, CX);
        if (!n) return;
        uint32_t bytes = n * (uint32_t)sz;
        uint32_t di = sreg_get(c, DI), si = sreg_get(c, SI);
        uint32_t da = cpu_lin(c, c->s[ES], di), sa = cpu_lin(c, sseg, si);
        int wrap = !as32 && (di + bytes > 0x10000 || ((op & 0xFE) == 0xA4 && si + bytes > 0x10000));
        if (!wrap && da + bytes <= 0xA0000 && ((op & 0xFE) == 0xAA || sa + bytes <= 0xA0000) &&
            (!((op & 0xFE) == 0xA4) || sa >= da || sa + bytes <= da)) {
            if ((op & 0xFE) == 0xA4) {
                memmove(c->mem + da, c->mem + sa, bytes);
                sreg_add(c, SI, (int32_t)bytes);
            } else {
                uint32_t v = c->r[AX];
                if (sz == 1) memset(c->mem + da, (uint8_t)v, bytes);
                else for (uint32_t i = 0; i < n; i++) memcpy(c->mem + da + i * sz, &v, (size_t)sz);
            }
            sreg_add(c, DI, (int32_t)bytes);
            if (as32) c->r[CX] = 0; else set16(c, CX, 0);
            c->icount += n;
            return;
        }
    }
    for (;;) {
        if (rep && sreg_get(c, CX) == 0) break;
        switch (op) {
        case 0x6C: case 0x6D: /* INS */
            wmem(c, c->s[ES], sreg_get(c, DI), sz, port_in(c, (uint16_t)c->r[DX], sz));
            sreg_add(c, DI, d); break;
        case 0x6E: case 0x6F: /* OUTS */
            port_out(c, (uint16_t)c->r[DX], sz, rmem(c, sseg, sreg_get(c, SI), sz));
            sreg_add(c, SI, d); break;
        case 0xA4: case 0xA5:
            wmem(c, c->s[ES], sreg_get(c, DI), sz, rmem(c, sseg, sreg_get(c, SI), sz));
            sreg_add(c, SI, d); sreg_add(c, DI, d); break;
        case 0xA6: case 0xA7: {
            uint32_t a = rmem(c, sseg, sreg_get(c, SI), sz);
            uint32_t b = rmem(c, c->s[ES], sreg_get(c, DI), sz);
            alu(c, 7, a, b, sz);
            sreg_add(c, SI, d); sreg_add(c, DI, d); break;
        }
        case 0xAA: case 0xAB:
            wmem(c, c->s[ES], sreg_get(c, DI), sz, c->r[AX]);
            sreg_add(c, DI, d); break;
        case 0xAC: case 0xAD:
            setreg(c, AX, sz, rmem(c, sseg, sreg_get(c, SI), sz));
            sreg_add(c, SI, d); break;
        case 0xAE: case 0xAF: {
            uint32_t b = rmem(c, c->s[ES], sreg_get(c, DI), sz);
            alu(c, 7, getreg(c, AX, sz), b, sz);
            sreg_add(c, DI, d); break;
        }
        }
        if (!rep) break;
        sreg_add(c, CX, -1);
        c->icount++;
        if ((op & 0xF6) == 0xA6) { /* CMPS/SCAS */
            int zf = (c->fl & F_ZF) != 0;
            if (rep == 1 && !zf) break;  /* REPE */
            if (rep == 2 && zf) break;   /* REPNE */
        }
    }
}

static void unimpl(CPU *c, uint8_t op, int ext) {
    fprintf(stderr, "[cpu] unimplemented opcode %s%02X at %04X:%04X\n", ext ? "0F " : "", op, c->op_cs, c->op_ip);
    c->fault = 1;
    c->ip = c->op_ip; c->s[CS] = c->op_cs;
    cpu_interrupt(c, 6);
}

/* ---------------------------------------------------------------- 0F xx */
static void step_0f(CPU *c, int rep) {
    (void)rep;
    uint8_t op = fetch8(c);
    ModRM m;
    int osz = os32 ? 4 : 2;
    uint32_t a, b;
    switch (op) {
    case 0x00: unimpl(c, op, 1); break;  /* SLDT etc.: not in real mode */
    case 0x01:
        decode_modrm(c, &m);
        switch (m.reg) {
        case 0: case 1: /* SGDT/SIDT */
            if (m.mod != 3) { ww(c, m.seg, m.off, m.reg ? 0x03FF : 0); wd(c, m.seg, m.off + 2, 0xFF000000u); }
            break;
        case 2: case 3: break;                         /* LGDT/LIDT: ignored */
        case 4: rm_write(c, &m, 2, (uint16_t)c->cr0); break;  /* SMSW */
        case 6: c->cr0 = (c->cr0 & ~0xFu) | (rm_read(c, &m, 2) & 0xE) | (c->cr0 & 1); break; /* LMSW: PE stays */
        default: unimpl(c, op, 1); break;
        }
        break;
    case 0x06: c->cr0 &= ~8u; break; /* CLTS */
    case 0x20: decode_modrm(c, &m); c->r[m.rm] = m.reg == 0 ? c->cr0 : 0; break;
    case 0x22: decode_modrm(c, &m);
        if (m.reg == 0) {
            if (c->r[m.rm] & 1) fprintf(stderr, "[cpu] attempt to enter protected mode at %04X:%04X (ignored)\n", c->op_cs, c->op_ip);
            c->cr0 = (c->r[m.rm] & ~1u) | 0x10;
        }
        break;
    case 0x21: case 0x23: decode_modrm(c, &m); if (op == 0x21) c->r[m.rm] = 0; break;
    case 0x80: case 0x81: case 0x82: case 0x83: case 0x84: case 0x85: case 0x86: case 0x87:
    case 0x88: case 0x89: case 0x8A: case 0x8B: case 0x8C: case 0x8D: case 0x8E: case 0x8F: {
        uint32_t d = os32 ? fetch32(c) : (uint32_t)(int32_t)(int16_t)fetch16(c);
        if (cond(c, op & 15)) c->ip = (uint16_t)(c->ip + d);
        break;
    }
    case 0x90: case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97:
    case 0x98: case 0x99: case 0x9A: case 0x9B: case 0x9C: case 0x9D: case 0x9E: case 0x9F:
        decode_modrm(c, &m); rm_write(c, &m, 1, (uint32_t)cond(c, op & 15)); break;
    case 0xA0: pushv(c, c->s[FS], os32); break;
    case 0xA1: c->s[FS] = (uint16_t)popv(c, os32); break;
    case 0xA8: pushv(c, c->s[GS], os32); break;
    case 0xA9: c->s[GS] = (uint16_t)popv(c, os32); break;
    case 0xA3: case 0xAB: case 0xB3: case 0xBB: case 0xBA: { /* BT/BTS/BTR/BTC */
        decode_modrm(c, &m);
        int kind; uint32_t bit;
        int bits = osz * 8;
        if (op == 0xBA) {
            kind = m.reg - 4;
            if (kind < 0) { unimpl(c, op, 1); break; }
            bit = fetch8(c) & (uint32_t)(bits - 1);
        } else {
            kind = op == 0xA3 ? 0 : (op == 0xAB ? 1 : (op == 0xB3 ? 2 : 3));
            int32_t bo = os32 ? (int32_t)c->r[m.reg] : (int16_t)c->r[m.reg];
            if (m.mod != 3) {
                int32_t elem = bo >= 0 ? bo / bits : -((-bo + bits - 1) / bits);
                m.off += (uint32_t)(elem * osz);
                if (!as32) m.off &= 0xFFFF;
                bit = (uint32_t)(bo - elem * bits);
            } else bit = (uint32_t)bo & (uint32_t)(bits - 1);
        }
        a = rm_read(c, &m, osz);
        SETF(F_CF, (a >> bit) & 1);
        if (kind == 1) rm_write(c, &m, osz, a | (1u << bit));
        else if (kind == 2) rm_write(c, &m, osz, a & ~(1u << bit));
        else if (kind == 3) rm_write(c, &m, osz, a ^ (1u << bit));
        break;
    }
    case 0xA4: case 0xA5: case 0xAC: case 0xAD: { /* SHLD / SHRD */
        decode_modrm(c, &m);
        uint8_t cnt = (op == 0xA4 || op == 0xAC) ? fetch8(c) : (uint8_t)c->r[CX];
        cnt &= 31;
        if (!cnt) break;
        int bits = osz * 8;
        uint64_t dst = rm_read(c, &m, osz), src = getreg(c, m.reg, osz), res;
        uint32_t mask = szmask(osz);
        int cf;
        if (op <= 0xA5) {
            uint64_t x = (dst << bits) | src;
            res = (x << cnt) >> bits;
            cf = (int)((dst >> (bits - cnt)) & 1);
        } else {
            uint64_t x = (src << bits) | dst;
            res = x >> cnt;
            cf = (int)((dst >> (cnt - 1)) & 1);
        }
        res &= mask;
        SETF(F_CF, cf);
        SETF(F_OF, ((res ^ dst) & szsign(osz)) != 0);
        set_szp(c, (uint32_t)res, osz);
        rm_write(c, &m, osz, (uint32_t)res);
        break;
    }
    case 0xAF: {
        decode_modrm(c, &m);
        if (os32) {
            int64_t r = (int64_t)(int32_t)c->r[m.reg] * (int32_t)rm_read(c, &m, 4);
            c->r[m.reg] = (uint32_t)r;
            SETF(F_CF | F_OF, r != (int32_t)r);
        } else {
            int32_t r = (int32_t)(int16_t)c->r[m.reg] * (int16_t)rm_read(c, &m, 2);
            set16(c, m.reg, (uint16_t)r);
            SETF(F_CF | F_OF, r != (int16_t)r);
        }
        break;
    }
    case 0xB2: case 0xB4: case 0xB5: { /* LSS LFS LGS */
        decode_modrm(c, &m);
        uint32_t off = rmem(c, m.seg, m.off, osz);
        uint16_t seg = rw(c, m.seg, m.off + (uint32_t)osz);
        setreg(c, m.reg, osz, off);
        c->s[op == 0xB2 ? SS : (op == 0xB4 ? FS : GS)] = seg;
        if (op == 0xB2) c->inhibit_irq = 1;
        break;
    }
    case 0xB6: decode_modrm(c, &m); setreg(c, m.reg, osz, rm_read(c, &m, 1)); break;
    case 0xB7: decode_modrm(c, &m); setreg(c, m.reg, osz, rm_read(c, &m, 2)); break;
    case 0xBE: decode_modrm(c, &m); setreg(c, m.reg, osz, (uint32_t)(int32_t)(int8_t)rm_read(c, &m, 1)); break;
    case 0xBF: decode_modrm(c, &m); setreg(c, m.reg, osz, (uint32_t)(int32_t)(int16_t)rm_read(c, &m, 2)); break;
    case 0xBC: case 0xBD: { /* BSF BSR */
        decode_modrm(c, &m);
        b = rm_read(c, &m, osz);
        if (!b) { c->fl |= F_ZF; break; }
        c->fl &= ~(uint32_t)F_ZF;
        int i;
        if (op == 0xBC) { for (i = 0; !(b & (1u << i)); i++) {} }
        else { for (i = osz * 8 - 1; !(b & (1u << i)); i--) {} }
        setreg(c, m.reg, osz, (uint32_t)i);
        break;
    }
    default: unimpl(c, op, 1); break;
    }
}

/* ---------------------------------------------------------------- main */
static void step(CPU *c) {
    int rep = 0;
    seg_ovr = -1; os32 = 0; as32 = 0;
    c->op_cs = c->s[CS]; c->op_ip = c->ip;
    uint8_t op;
    for (;;) {
        op = fetch8(c);
        switch (op) {
        case 0x26: seg_ovr = ES; continue;
        case 0x2E: seg_ovr = CS; continue;
        case 0x36: seg_ovr = SS; continue;
        case 0x3E: seg_ovr = DS; continue;
        case 0x64: seg_ovr = FS; continue;
        case 0x65: seg_ovr = GS; continue;
        case 0x66: os32 = 1; continue;
        case 0x67: as32 = 1; continue;
        case 0xF0: continue;           /* LOCK */
        case 0xF2: rep = 2; continue;  /* REPNE */
        case 0xF3: rep = 1; continue;  /* REP/REPE */
        }
        break;
    }
    ModRM m;
    int osz = os32 ? 4 : 2;
    int sz = (op & 1) ? osz : 1;
    uint32_t a, b, t;

    if (op < 0x40 && (op & 7) < 6) {
        int aop = op >> 3;
        switch (op & 7) {
        case 0: case 1: decode_modrm(c, &m);
            a = rm_read(c, &m, sz); b = getreg(c, m.reg, sz);
            t = alu(c, aop, a, b, sz);
            if (aop != 7) rm_write(c, &m, sz, t);
            return;
        case 2: case 3: decode_modrm(c, &m);
            a = getreg(c, m.reg, sz); b = rm_read(c, &m, sz);
            t = alu(c, aop, a, b, sz);
            if (aop != 7) setreg(c, m.reg, sz, t);
            return;
        case 4:
            b = fetch8(c);
            t = alu(c, aop, (uint8_t)c->r[AX], b, 1);
            if (aop != 7) setreg(c, AX, 1, t);
            return;
        case 5:
            b = fetchsz(c, osz);
            t = alu(c, aop, c->r[AX], b, osz);
            if (aop != 7) setreg(c, AX, osz, t);
            return;
        }
    }

    switch (op) {
    case 0x06: pushv(c, c->s[ES], os32); break;
    case 0x07: c->s[ES] = (uint16_t)popv(c, os32); break;
    case 0x0E: pushv(c, c->s[CS], os32); break;
    case 0x0F: step_0f(c, rep); break;
    case 0x16: pushv(c, c->s[SS], os32); break;
    case 0x17: c->s[SS] = (uint16_t)popv(c, os32); c->inhibit_irq = 1; break;
    case 0x1E: pushv(c, c->s[DS], os32); break;
    case 0x1F: c->s[DS] = (uint16_t)popv(c, os32); break;
    case 0x27: { /* DAA */
        uint8_t al = (uint8_t)c->r[AX], old = al; uint32_t cf = c->fl & F_CF, af = c->fl & F_AF;
        if ((al & 0x0F) > 9 || af) { al += 6; c->fl |= F_AF; } else c->fl &= ~(uint32_t)F_AF;
        if (old > (af ? 0x9F : 0x99) || cf) { al += 0x60; c->fl |= F_CF; } else c->fl &= ~(uint32_t)F_CF;
        setreg(c, AX, 1, al); set_szp(c, al, 1); break;
    }
    case 0x2F: { /* DAS */
        uint8_t al = (uint8_t)c->r[AX], old = al; uint32_t cf = c->fl & F_CF, af = c->fl & F_AF;
        if ((al & 0x0F) > 9 || af) { al -= 6; c->fl |= F_AF; } else c->fl &= ~(uint32_t)F_AF;
        if (old > (af ? 0x9F : 0x99) || cf) { al -= 0x60; c->fl |= F_CF; } else c->fl &= ~(uint32_t)F_CF;
        setreg(c, AX, 1, al); set_szp(c, al, 1); break;
    }
    case 0x37: case 0x3F: { /* AAA / AAS */
        uint16_t ax = (uint16_t)c->r[AX];
        if ((ax & 0x0F) > 9 || (c->fl & F_AF)) {
            if (op == 0x37) ax += 0x106; else ax -= 0x106;
            c->fl |= F_AF | F_CF;
        } else c->fl &= ~(uint32_t)(F_AF | F_CF);
        set16(c, AX, ax & 0xFF0F);
        break;
    }
    case 0x40: case 0x41: case 0x42: case 0x43: case 0x44: case 0x45: case 0x46: case 0x47:
        setreg(c, op & 7, osz, inc_dec(c, getreg(c, op & 7, osz), 0, osz)); break;
    case 0x48: case 0x49: case 0x4A: case 0x4B: case 0x4C: case 0x4D: case 0x4E: case 0x4F:
        setreg(c, op & 7, osz, inc_dec(c, getreg(c, op & 7, osz), 1, osz)); break;
    case 0x50: case 0x51: case 0x52: case 0x53: case 0x54: case 0x55: case 0x56: case 0x57:
        pushv(c, getreg(c, op & 7, osz), os32); break;   /* PUSH SP pushes the old value (286+) */
    case 0x58: case 0x59: case 0x5A: case 0x5B: case 0x5C: case 0x5D: case 0x5E: case 0x5F:
        t = popv(c, os32); setreg(c, op & 7, osz, t); break;
    case 0x60: { /* PUSHA / PUSHAD */
        uint32_t sp = c->r[SP];
        for (int i = 0; i < 8; i++) pushv(c, i == SP ? sp : c->r[i], os32);
        break;
    }
    case 0x61: /* POPA / POPAD */
        for (int i = 7; i >= 0; i--) { t = popv(c, os32); if (i != SP) setreg(c, i, osz, t); }
        break;
    case 0x62: { /* BOUND */
        decode_modrm(c, &m);
        int32_t lo, hi, v;
        if (os32) { lo = (int32_t)rd(c, m.seg, m.off); hi = (int32_t)rd(c, m.seg, m.off + 4); v = (int32_t)c->r[m.reg]; }
        else { lo = (int16_t)rw(c, m.seg, m.off); hi = (int16_t)rw(c, m.seg, m.off + 2); v = (int16_t)c->r[m.reg]; }
        if (v < lo || v > hi) { c->ip = c->op_ip; cpu_interrupt(c, 5); }
        break;
    }
    case 0x68: pushv(c, fetchsz(c, osz), os32); break;
    case 0x6A: pushv(c, (uint32_t)(int32_t)(int8_t)fetch8(c), os32); break;
    case 0x69: case 0x6B: {
        decode_modrm(c, &m);
        if (os32) {
            int64_t x = (int32_t)rm_read(c, &m, 4);
            int64_t y = op == 0x69 ? (int32_t)fetch32(c) : (int8_t)fetch8(c);
            int64_t r = x * y;
            c->r[m.reg] = (uint32_t)r;
            SETF(F_CF | F_OF, r != (int32_t)r);
        } else {
            int32_t x = (int16_t)rm_read(c, &m, 2);
            int32_t y = op == 0x69 ? (int16_t)fetch16(c) : (int8_t)fetch8(c);
            int32_t r = x * y;
            set16(c, m.reg, (uint16_t)r);
            SETF(F_CF | F_OF, r != (int16_t)r);
        }
        break;
    }
    case 0x6C: case 0x6D: case 0x6E: case 0x6F:
    case 0xA4: case 0xA5: case 0xA6: case 0xA7:
    case 0xAA: case 0xAB: case 0xAC: case 0xAD: case 0xAE: case 0xAF:
        string_op(c, op, rep); break;
    case 0x70: case 0x71: case 0x72: case 0x73: case 0x74: case 0x75: case 0x76: case 0x77:
    case 0x78: case 0x79: case 0x7A: case 0x7B: case 0x7C: case 0x7D: case 0x7E: case 0x7F: {
        int8_t d = (int8_t)fetch8(c);
        if (cond(c, op & 15)) c->ip = (uint16_t)(c->ip + d);
        break;
    }
    case 0x80: case 0x81: case 0x82: case 0x83:
        decode_modrm(c, &m);
        a = rm_read(c, &m, sz);
        if (op == 0x81) b = fetchsz(c, osz);
        else if (op == 0x83) b = (uint32_t)(int32_t)(int8_t)fetch8(c);
        else b = fetch8(c);
        t = alu(c, m.reg, a, b, sz);
        if (m.reg != 7) rm_write(c, &m, sz, t);
        break;
    case 0x84: case 0x85:
        decode_modrm(c, &m);
        alu(c, 4, rm_read(c, &m, sz), getreg(c, m.reg, sz), sz);
        break;
    case 0x86: case 0x87:
        decode_modrm(c, &m);
        a = rm_read(c, &m, sz); b = getreg(c, m.reg, sz);
        rm_write(c, &m, sz, b); setreg(c, m.reg, sz, a);
        break;
    case 0x88: case 0x89: decode_modrm(c, &m); rm_write(c, &m, sz, getreg(c, m.reg, sz)); break;
    case 0x8A: case 0x8B: decode_modrm(c, &m); setreg(c, m.reg, sz, rm_read(c, &m, sz)); break;
    case 0x8C: decode_modrm(c, &m); rm_write(c, &m, m.mod == 3 ? osz : 2, c->s[m.reg < 6 ? m.reg : 0]); break;
    case 0x8D: decode_modrm(c, &m); setreg(c, m.reg, osz, m.off); break;
    case 0x8E: decode_modrm(c, &m);
        if (m.reg == CS || m.reg > GS) { unimpl(c, op, 0); break; }
        c->s[m.reg] = (uint16_t)rm_read(c, &m, 2);
        if (m.reg == SS) c->inhibit_irq = 1;
        break;
    case 0x8F: {
        uint32_t v = popv(c, os32);
        decode_modrm(c, &m);
        rm_write(c, &m, osz, v);
        break;
    }
    case 0x90: break;
    case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97:
        t = getreg(c, AX, osz); setreg(c, AX, osz, getreg(c, op & 7, osz)); setreg(c, op & 7, osz, t); break;
    case 0x98: if (os32) c->r[AX] = (uint32_t)(int32_t)(int16_t)c->r[AX]; else set16(c, AX, (uint16_t)(int8_t)c->r[AX]); break;
    case 0x99: if (os32) c->r[DX] = (c->r[AX] & 0x80000000u) ? 0xFFFFFFFFu : 0; else set16(c, DX, (c->r[AX] & 0x8000) ? 0xFFFF : 0); break;
    case 0x9A: {
        uint32_t off = fetchsz(c, osz); uint16_t seg = fetch16(c);
        pushv(c, c->s[CS], os32); pushv(c, c->ip, os32);
        c->s[CS] = seg; c->ip = (uint16_t)off; break;
    }
    case 0x9B: break; /* WAIT */
    case 0x9C: pushv(c, (c->fl & 0x7FD5) | 0x0002, os32); break;
    case 0x9D: {
        uint32_t f = popv(c, os32);
        c->fl = (c->fl & 0xFFFF0000u & ~0x00040000u) | (f & 0x7FD5) | 0x0002;
        break;
    }
    case 0x9E: c->fl = (c->fl & 0xFFFFFF00u) | ((c->r[AX] >> 8) & 0xD5) | 0x02; break;
    case 0x9F: setreg(c, 4, 1, (c->fl & 0xD5) | 0x02); break;
    case 0xA0: case 0xA1: case 0xA2: case 0xA3: {
        uint32_t o = as32 ? fetch32(c) : fetch16(c);
        uint16_t s = c->s[seg_ovr >= 0 ? seg_ovr : DS];
        if (op < 0xA2) setreg(c, AX, sz, rmem(c, s, o, sz));
        else wmem(c, s, o, sz, getreg(c, AX, sz));
        break;
    }
    case 0xA8: alu(c, 4, (uint8_t)c->r[AX], fetch8(c), 1); break;
    case 0xA9: alu(c, 4, c->r[AX], fetchsz(c, osz), osz); break;
    case 0xB0: case 0xB1: case 0xB2: case 0xB3: case 0xB4: case 0xB5: case 0xB6: case 0xB7:
        setreg(c, op & 7, 1, fetch8(c)); break;
    case 0xB8: case 0xB9: case 0xBA: case 0xBB: case 0xBC: case 0xBD: case 0xBE: case 0xBF:
        setreg(c, op & 7, osz, fetchsz(c, osz)); break;
    case 0xC0: case 0xC1: case 0xD0: case 0xD1: case 0xD2: case 0xD3: {
        decode_modrm(c, &m);
        uint8_t cnt = (op <= 0xC1) ? fetch8(c) : (op <= 0xD1 ? 1 : (uint8_t)c->r[CX]);
        rm_write(c, &m, sz, shift(c, m.reg, rm_read(c, &m, sz), cnt, sz));
        break;
    }
    case 0xC2: t = fetch16(c); c->ip = (uint16_t)popv(c, os32); set16(c, SP, (uint16_t)(c->r[SP] + t)); break;
    case 0xC3: c->ip = (uint16_t)popv(c, os32); break;
    case 0xC4: case 0xC5:
        decode_modrm(c, &m);
        setreg(c, m.reg, osz, rmem(c, m.seg, m.off, osz));
        c->s[op == 0xC4 ? ES : DS] = rw(c, m.seg, m.off + (uint32_t)osz);
        break;
    case 0xC6: decode_modrm(c, &m); rm_write(c, &m, 1, fetch8(c)); break;
    case 0xC7: decode_modrm(c, &m); rm_write(c, &m, osz, fetchsz(c, osz)); break;
    case 0xC8: { /* ENTER */
        uint16_t size = fetch16(c); uint8_t lvl = fetch8(c) & 31;
        pushv(c, c->r[BP], os32);
        uint16_t fp = (uint16_t)c->r[SP];
        if (lvl) {
            for (int i = 1; i < lvl; i++) {
                set16(c, BP, (uint16_t)(c->r[BP] - (uint32_t)osz));
                pushv(c, rmem(c, c->s[SS], (uint16_t)c->r[BP], osz), os32);
            }
            pushv(c, fp, os32);
        }
        set16(c, BP, fp); set16(c, SP, (uint16_t)(c->r[SP] - size));
        break;
    }
    case 0xC9: set16(c, SP, (uint16_t)c->r[BP]); setreg(c, BP, osz, popv(c, os32)); break;
    case 0xCA: t = fetch16(c); c->ip = (uint16_t)popv(c, os32); c->s[CS] = (uint16_t)popv(c, os32); set16(c, SP, (uint16_t)(c->r[SP] + t)); break;
    case 0xCB: c->ip = (uint16_t)popv(c, os32); c->s[CS] = (uint16_t)popv(c, os32); break;
    case 0xCC: cpu_interrupt(c, 3); break;
    case 0xCD: { uint8_t n = fetch8(c); cpu_interrupt(c, n); break; }
    case 0xCE: if (c->fl & F_OF) cpu_interrupt(c, 4); break;
    case 0xCF:
        c->ip = (uint16_t)popv(c, os32); c->s[CS] = (uint16_t)popv(c, os32);
        t = popv(c, os32);
        c->fl = (c->fl & 0xFFFF0000u) | (t & 0x7FD5) | 0x0002;
        break;
    case 0xD4: { /* AAM */
        uint8_t base = fetch8(c), al = (uint8_t)c->r[AX];
        if (!base) { div_fault(c); break; }
        set16(c, AX, (uint16_t)(((al / base) << 8) | (al % base)));
        set_szp(c, c->r[AX] & 0xFF, 1);
        break;
    }
    case 0xD5: { /* AAD */
        uint8_t base = fetch8(c);
        uint8_t al = (uint8_t)((c->r[AX] & 0xFF) + ((c->r[AX] >> 8) & 0xFF) * base);
        set16(c, AX, al); set_szp(c, al, 1);
        break;
    }
    case 0xD6: setreg(c, AX, 1, (c->fl & F_CF) ? 0xFF : 0); break; /* SALC */
    case 0xD7: {
        uint32_t o = (as32 ? c->r[BX] : (uint16_t)c->r[BX]) + (c->r[AX] & 0xFF);
        if (!as32) o &= 0xFFFF;
        setreg(c, AX, 1, rb(c, c->s[seg_ovr >= 0 ? seg_ovr : DS], o));
        break;
    }
    case 0xD8: case 0xD9: case 0xDA: case 0xDB: case 0xDC: case 0xDD: case 0xDE: case 0xDF:
        decode_modrm(c, &m); /* no coprocessor: ignore */
        break;
    case 0xE0: case 0xE1: case 0xE2: case 0xE3: {
        int8_t d = (int8_t)fetch8(c);
        int jmp;
        if (op == 0xE3) jmp = sreg_get(c, CX) == 0;
        else {
            sreg_add(c, CX, -1);
            jmp = sreg_get(c, CX) != 0;
            if (op == 0xE0) jmp = jmp && !(c->fl & F_ZF);
            if (op == 0xE1) jmp = jmp && (c->fl & F_ZF);
        }
        if (jmp) c->ip = (uint16_t)(c->ip + d);
        break;
    }
    case 0xE4: case 0xE5: setreg(c, AX, sz, port_in(c, fetch8(c), sz)); break;
    case 0xE6: case 0xE7: port_out(c, fetch8(c), sz, c->r[AX]); break;
    case 0xE8: t = fetchsz(c, osz); pushv(c, c->ip, os32); c->ip = (uint16_t)(c->ip + t); break;
    case 0xE9: t = fetchsz(c, osz); c->ip = (uint16_t)(c->ip + t); break;
    case 0xEA: { uint32_t off = fetchsz(c, osz); uint16_t seg = fetch16(c); c->ip = (uint16_t)off; c->s[CS] = seg; break; }
    case 0xEB: { int8_t d = (int8_t)fetch8(c); c->ip = (uint16_t)(c->ip + d); break; }
    case 0xEC: case 0xED: setreg(c, AX, sz, port_in(c, (uint16_t)c->r[DX], sz)); break;
    case 0xEE: case 0xEF: port_out(c, (uint16_t)c->r[DX], sz, c->r[AX]); break;
    case 0xF1: { uint8_t n = fetch8(c); if (c->hle) c->hle(c->host, c, n); break; }
    case 0xF4: c->halted = 1; break;
    case 0xF5: c->fl ^= F_CF; break;
    case 0xF6: case 0xF7: {
        decode_modrm(c, &m);
        switch (m.reg) {
        case 0: case 1:
            alu(c, 4, rm_read(c, &m, sz), fetchsz(c, sz), sz); break;
        case 2: rm_write(c, &m, sz, ~rm_read(c, &m, sz)); break;
        case 3: rm_write(c, &m, sz, alu(c, 5, 0, rm_read(c, &m, sz), sz)); break;
        case 4: /* MUL */
            if (sz == 4) {
                uint64_t r = (uint64_t)c->r[AX] * rm_read(c, &m, 4);
                c->r[AX] = (uint32_t)r; c->r[DX] = (uint32_t)(r >> 32);
                SETF(F_CF | F_OF, c->r[DX] != 0); set_szp(c, c->r[AX], 4);
            } else if (sz == 2) {
                uint32_t r = (uint32_t)(uint16_t)c->r[AX] * rm_read(c, &m, 2);
                set16(c, AX, (uint16_t)r); set16(c, DX, (uint16_t)(r >> 16));
                SETF(F_CF | F_OF, (r >> 16) != 0); set_szp(c, r, 2);
            } else {
                uint16_t r = (uint16_t)((c->r[AX] & 0xFF) * rm_read(c, &m, 1));
                set16(c, AX, r);
                SETF(F_CF | F_OF, (r & 0xFF00) != 0); set_szp(c, r, 1);
            }
            break;
        case 5: /* IMUL */
            if (sz == 4) {
                int64_t r = (int64_t)(int32_t)c->r[AX] * (int32_t)rm_read(c, &m, 4);
                c->r[AX] = (uint32_t)r; c->r[DX] = (uint32_t)((uint64_t)r >> 32);
                SETF(F_CF | F_OF, r != (int32_t)r); set_szp(c, c->r[AX], 4);
            } else if (sz == 2) {
                int32_t r = (int32_t)(int16_t)c->r[AX] * (int16_t)rm_read(c, &m, 2);
                set16(c, AX, (uint16_t)r); set16(c, DX, (uint16_t)((uint32_t)r >> 16));
                SETF(F_CF | F_OF, r != (int16_t)r); set_szp(c, (uint32_t)r, 2);
            } else {
                int16_t r = (int16_t)((int8_t)c->r[AX] * (int8_t)rm_read(c, &m, 1));
                set16(c, AX, (uint16_t)r);
                SETF(F_CF | F_OF, r != (int8_t)r); set_szp(c, (uint32_t)r, 1);
            }
            break;
        case 6: /* DIV */
            if (sz == 4) {
                uint64_t num = ((uint64_t)c->r[DX] << 32) | c->r[AX];
                uint32_t dv = rm_read(c, &m, 4);
                if (!dv || num / dv > 0xFFFFFFFFull) { div_fault(c); break; }
                c->r[AX] = (uint32_t)(num / dv); c->r[DX] = (uint32_t)(num % dv);
            } else if (sz == 2) {
                uint32_t num = ((uint32_t)(uint16_t)c->r[DX] << 16) | (uint16_t)c->r[AX];
                uint16_t dv = (uint16_t)rm_read(c, &m, 2);
                if (!dv || num / dv > 0xFFFF) { div_fault(c); break; }
                set16(c, AX, (uint16_t)(num / dv)); set16(c, DX, (uint16_t)(num % dv));
            } else {
                uint16_t num = (uint16_t)c->r[AX]; uint8_t dv = (uint8_t)rm_read(c, &m, 1);
                if (!dv || num / dv > 0xFF) { div_fault(c); break; }
                set16(c, AX, (uint16_t)(((num % dv) << 8) | (num / dv)));
            }
            break;
        case 7: /* IDIV */
            if (sz == 4) {
                int64_t num = (int64_t)(((uint64_t)c->r[DX] << 32) | c->r[AX]);
                int32_t dv = (int32_t)rm_read(c, &m, 4);
                if (!dv || (num == INT64_MIN && dv == -1)) { div_fault(c); break; }
                int64_t q = num / dv, r = num % dv;
                if (q > INT32_MAX || q < INT32_MIN) { div_fault(c); break; }
                c->r[AX] = (uint32_t)q; c->r[DX] = (uint32_t)r;
            } else if (sz == 2) {
                int32_t num = (int32_t)(((uint32_t)(uint16_t)c->r[DX] << 16) | (uint16_t)c->r[AX]);
                int16_t dv = (int16_t)rm_read(c, &m, 2);
                if (!dv || (num == INT32_MIN && dv == -1)) { div_fault(c); break; }
                int32_t q = num / dv, r = num % dv;
                if (q > 32767 || q < -32768) { div_fault(c); break; }
                set16(c, AX, (uint16_t)q); set16(c, DX, (uint16_t)r);
            } else {
                int16_t num = (int16_t)c->r[AX]; int8_t dv = (int8_t)rm_read(c, &m, 1);
                if (!dv) { div_fault(c); break; }
                int q = num / dv, r = num % dv;
                if (q > 127 || q < -128) { div_fault(c); break; }
                set16(c, AX, (uint16_t)(((uint8_t)r << 8) | (uint8_t)q));
            }
            break;
        }
        break;
    }
    case 0xF8: c->fl &= ~(uint32_t)F_CF; break;
    case 0xF9: c->fl |= F_CF; break;
    case 0xFA: c->fl &= ~(uint32_t)F_IF; break;
    case 0xFB: c->fl |= F_IF; c->inhibit_irq = 1; break;
    case 0xFC: c->fl &= ~(uint32_t)F_DF; break;
    case 0xFD: c->fl |= F_DF; break;
    case 0xFE:
        decode_modrm(c, &m);
        if (m.reg < 2) rm_write(c, &m, 1, inc_dec(c, rm_read(c, &m, 1), m.reg, 1));
        else unimpl(c, op, 0);
        break;
    case 0xFF:
        decode_modrm(c, &m);
        switch (m.reg) {
        case 0: case 1: rm_write(c, &m, osz, inc_dec(c, rm_read(c, &m, osz), m.reg, osz)); break;
        case 2: t = rm_read(c, &m, osz); pushv(c, c->ip, os32); c->ip = (uint16_t)t; break;
        case 3: {
            uint32_t off = rmem(c, m.seg, m.off, osz); uint16_t seg = rw(c, m.seg, m.off + (uint32_t)osz);
            pushv(c, c->s[CS], os32); pushv(c, c->ip, os32);
            c->s[CS] = seg; c->ip = (uint16_t)off; break;
        }
        case 4: c->ip = (uint16_t)rm_read(c, &m, osz); break;
        case 5: { uint32_t off = rmem(c, m.seg, m.off, osz); c->s[CS] = rw(c, m.seg, m.off + (uint32_t)osz); c->ip = (uint16_t)off; break; }
        case 6: t = rm_read(c, &m, osz); pushv(c, t, os32); break;
        default: unimpl(c, op, 0); break;
        }
        break;
    default:
        unimpl(c, op, 0);
        break;
    }
}

void cpu_step(CPU *c) { step(c); }

/* a 4096-bit filter of the hooks' addresses, so that most instructions
 * need one test instead of a look through all the hooks */
static void hook_filter(CPU *c) {
    memset(c->hook_bits, 0, sizeof c->hook_bits);
    int hn = c->hook_n ? c->hook_n : 8;
    for (int k = 0; k < hn; k++)
        if (c->hook_lin[k]) c->hook_bits[(c->hook_lin[k] >> 3) & 511] |= (uint8_t)(1 << (c->hook_lin[k] & 7));
}
int cpu_run(CPU *c, int n) {
    int i;
    if (c->addr_hook) hook_filter(c);
    for (i = 0; i < n && !c->halted; i++) {
        c->inhibit_irq = 0;
        if (c->watch_lin | c->ret_lin) {
            uint32_t lin = ((uint32_t)c->s[CS] << 4) + c->ip;
            if (lin == c->ret_lin && (c->ret_sp == 0xFFFF || (uint16_t)c->r[SP] == c->ret_sp)) { c->ret_lin = 0; if (c->ret_hook) c->ret_hook(c->host, c); }
            if (lin == c->watch_lin) {
                c->watch_hits++;
                if (c->watch_hook) c->watch_hook(c->host, c);
            }
        }
        if (c->addr_hook) {
            uint32_t lin = ((uint32_t)c->s[CS] << 4) + c->ip;
            if (c->hook_bits[(lin >> 3) & 511] >> (lin & 7) & 1) {
                int hn = c->hook_n ? c->hook_n : 8;
                for (int k = 0; k < hn; k++)
                    if (lin == c->hook_lin[k]) { c->addr_hook(c->host, c, k); hook_filter(c); break; }
                if (c->halted) break;   /* the hook makes the program wait here */
            }
        }
        if (c->bp_cs && c->s[CS] == c->bp_cs && (c->bp_map[c->ip >> 3] >> (c->ip & 7) & 1)) c->bp_hook(c->host, c);
        step(c);
        c->icount++;
        if (c->inhibit_irq) { i--; continue; }
        if (c->stop) { c->stop = 0; i++; break; }
        if (c->irq_pending && (c->fl & F_IF)) { i++; break; }
    }
    return i;
}
