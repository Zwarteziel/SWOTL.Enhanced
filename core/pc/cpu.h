/* ZWZ.DOS.Enhanced.Core - the processor, for the rest of the core: one
 * interface for two interpreters, chosen per game when it is built.
 *   pc/cpu86.c   8086 / 80186 / 80286 in real mode (CPU.model: CPU_8086 for
 *                the quirks of the 8088/8086 of an XT, CPU_286 otherwise)
 *   pc/cpu386.c  80386 in real mode: 32-bit registers, FS/GS, the 0Fh
 *                instructions, a small x87 subset (build with -DCORE_CPU386;
 *                core.sh: CORE_CPU=386)
 * Code outside the interpreters reads and writes registers with CPU_W,
 * CPU_BL and CPU_BH, which work with both register files.
 * GPL-3.0-or-later. */
#ifndef ZWZ_CPU_H
#define ZWZ_CPU_H
#include <stdint.h>

enum { EAX, ECX, EDX, EBX, ESP, EBP, ESI, EDI };
enum { AX = EAX, CX = ECX, DX = EDX, BX = EBX, SP = ESP, BP = EBP, SI = ESI, DI = EDI };
enum { ES, CS, SS, DS, FS, GS };   /* FS and GS: 386 only */
enum { CPU_286 = 0, CPU_8086, CPU_386 };   /* CPU.model */

#define F_CF 0x0001
#define F_PF 0x0004
#define F_AF 0x0010
#define F_ZF 0x0040
#define F_SF 0x0080
#define F_TF 0x0100
#define F_IF 0x0200
#define F_DF 0x0400
#define F_OF 0x0800

/* 1 MB + HMA */
#define MEM_SIZE (0x110000 + 16)
#define CPU_HOOKS 48

typedef struct CPU CPU;

struct CPU {
#ifdef CORE_CPU386
    union { uint32_t r[8]; uint16_t w[16]; uint8_t b[32]; };
    uint16_t s[6];
    uint16_t ip;
    uint32_t fl;
    uint32_t cr0;
    double fpr[8]; int ftop; uint16_t fsw, fcw, ftw;   /* x87 (only what games use; see cpu386.c) */
#else
    uint16_t r[8];
    uint16_t s[4];
    uint16_t ip, fl;
#endif
    int model;                  /* CPU_286 / CPU_8086 (cpu86.c); CPU_386 (cpu386.c) */
    uint8_t *mem;               /* MEM_SIZE bytes */
    void *host;

    uint8_t (*in8)(void *host, uint16_t port);
    void (*out8)(void *host, uint16_t port, uint8_t v);
    /* HLE trap: opcode F1 nn. */
    void (*hle)(void *host, CPU *c, uint8_t num);
    /* Optional memory hooks for the VGA window (A0000-AFFFF) when planar. */
    int vga_hooked;
    uint8_t (*vga_rd)(void *host, uint32_t addr);
    void (*vga_wr)(void *host, uint32_t addr, uint8_t v);
    /* EMS page frame: the four 16 KB windows at E0000-EFFFF, mapped to these
     * buffers (NULL = ordinary memory there) */
    uint8_t *ems_win[4];

    uint64_t icount;            /* instructions executed */
    int halted;
    int inhibit_irq;            /* one-instruction interrupt shadow */
    uint16_t op_cs, op_ip;      /* address of current instruction */
    int a20;                    /* 0 = wrap at 1MB */
    int rom_writable;           /* tests only */
    int fault;                  /* set on unimplemented opcode */
    int stop;                   /* host asks cpu_run to return early */
    int irq_pending;            /* host: a deliverable IRQ is waiting */
    uint32_t vram_blits, vram_bytes; /* debug: rep string ops into A000 */
    uint64_t vram_writes;       /* bytes written to the VGA window */
    uint32_t watch_lin;         /* linear address to count executions of */
    uint64_t watch_hits;
    void (*watch_hook)(void *host, CPU *c); /* called before that instruction */
    /* address hooks: addr_hook(host, c, k) is called before the instruction
     * at linear address hook_lin[k] (0 = unused, k < hook_n; hook_n 0 = 8);
     * it may change registers and ip (or halt the CPU), and the CPU then
     * goes on from there. Checked only while addr_hook is set. hook_lin
     * may be changed between cpu_run calls and by the hooks themselves;
     * a change from elsewhere (an interrupt handler) needs c->stop = 1 to
     * be seen at once. */
    uint32_t hook_lin[CPU_HOOKS];
    int hook_n;
    uint8_t hook_bits[512];     /* cpu_run: the hooks' addresses (bits 0-11) as a filter */
    void (*addr_hook)(void *host, CPU *c, int k);
    /* one-shot: ret_hook is called when execution reaches linear address
     * ret_lin with SP == ret_sp (the return from a call); 0 = off */
    uint32_t ret_lin; uint16_t ret_sp;
    void (*ret_hook)(void *host, CPU *c);
    /* breakpoints: bp_hook is called before any instruction in segment bp_cs
     * whose offset has its bit set in bp_map (8 KB). bp_cs = 0: none. */
    uint16_t bp_cs;
    const uint8_t *bp_map;
    void (*bp_hook)(void *host, CPU *c);
    /* write tracking: a write to linear address wt_lo + i (i < wt_len) sets
     * wt_map[i] = 1. wt_len = 0: off. */
    uint32_t wt_lo, wt_len;
    uint8_t *wt_map;
    /* with wt_tag set, a tracked write also stores the 16-bit value at
     * linear address wt_tag_src in wt_tag[i] (the renderer's scanline) */
    uint16_t *wt_tag;
    uint32_t wt_tag_src;
    /* who wrote what: a write to linear address wo_lo + i (i < wo_len)
     * stores in wo_ip[i] the host's tag wo_tag if it is not 0 (the host
     * sets it when the game enters and leaves its drawing routines), else
     * the offset of the writing instruction if it is in segment wo_cs,
     * else 0xFFFF. E.g. to tell which routine drew each pixel of a frame.
     * Independent of wt_*. 8086/286 interpreter only. */
    uint32_t wo_lo, wo_len;
    uint16_t *wo_ip;
    uint16_t wo_cs, wo_tag;
    /* data flow: rd_last is the linear address of the last data read; a
     * write to linear address sh_lo + i (i < sh_len) calls sh_hook, which
     * can tell from rd_last where the value came from. sh_len = 0: off. */
    uint32_t rd_last;
    uint32_t sh_lo, sh_len;
    void (*sh_hook)(void *host, CPU *c, uint32_t a);
    /* the usual case without the call: with sh_tag set (a value per word of
     * the region) a word written takes the tag of the word read last, 0 if
     * that was outside the region. The tags of the four words from word
     * sh_fixed on are the host's: the game's writes leave them. */
    uint32_t *sh_tag; uint32_t sh_fixed;
};

/* the 16-bit and 8-bit registers, readable and writable (lvalues) */
#ifdef CORE_CPU386
#define CPU_W(c, i)  ((c)->w[(i) * 2])
#define CPU_BL(c, i) ((c)->b[(i) * 4])
#define CPU_BH(c, i) ((c)->b[(i) * 4 + 1])
#else
#define CPU_W(c, i)  ((c)->r[i])
#define CPU_BL(c, i) (((uint8_t *)&(c)->r[i])[0])
#define CPU_BH(c, i) (((uint8_t *)&(c)->r[i])[1])
#endif

void cpu_reset(CPU *c);
/* Execute up to n instructions; returns number executed. */
int cpu_run(CPU *c, int n);
/* Execute exactly one instruction, without interrupts or hooks (used to run a
 * game routine on the side; the caller saves and restores the state). */
void cpu_step(CPU *c);
/* Raise a software/hardware interrupt now (pushes flags, cs, ip). */
void cpu_interrupt(CPU *c, uint8_t num);

#ifdef CORE_CPU386
static inline uint32_t cpu_lin(CPU *c, uint16_t seg, uint32_t off) {
    uint32_t a = ((uint32_t)seg << 4) + off;
    if (!c->a20) a &= 0xFFFFF;
    else if (a >= 0x110000) a &= 0xFFFFF;
    return a;
}
#else
/* the offset wraps within the segment, as on an 8086/286 */
static inline uint32_t cpu_lin(CPU *c, uint16_t seg, uint16_t off) {
    uint32_t a = ((uint32_t)seg << 4) + off;
    if (!c->a20) a &= 0xFFFFF;
    return a;
}
#endif
uint8_t  mem_rb(CPU *c, uint32_t a);
uint16_t mem_rw(CPU *c, uint32_t a);
void     mem_wb(CPU *c, uint32_t a, uint8_t v);
void     mem_ww(CPU *c, uint32_t a, uint16_t v);
void cpu_push(CPU *c, uint16_t v);
uint16_t cpu_pop(CPU *c);

#endif
