/* Lucasfilm WW2 Air Combat core - emulated PC hardware and timing. GPL-3.0-or-later. */
#include "machine.h"
#include "hle.h"
#include "game.h"
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <math.h>
#include <time.h>

#define PIT_HZ 1193182.0
#define VGA_FRAME_US 14268.0   /* 70.086 Hz */
#define VGA_RETRACE_US 1100.0

void machine_logf(Machine *m, int level, const char *fmt, ...) {
    if (level > m->log_level || !m->log) return;
    va_list ap;
    va_start(ap, fmt);
    fprintf(m->log, "[%9.3f] ", m->time_us / 1000.0);
    vfprintf(m->log, fmt, ap);
    va_end(ap);
    fflush(m->log);
}

/* current emulated time, accurate to the instruction inside a CPU slice */
static inline double now_us(Machine *m) {
    if (m->in_slice) return m->slice_t0 + (double)(m->cpu.icount - m->slice_ic0) / m->ips_run;
    return m->time_us;
}
static inline void io_delay(Machine *m, double us) {
    if (m->in_slice) {
        m->slice_t0 += us;
        if (now_us(m) >= m->slice_deadline) m->cpu.stop = 1;
    } else m->time_us += us;
}

/* ------------------------------------------------------------------ PIC */
/* tell the CPU whether an IRQ could be taken as soon as IF is set */
static void pic_update(Machine *m) {
    uint8_t pend = m->pic_irr & (uint8_t)~m->pic_imr;
    int ok = 0;
    for (int irq = 0; irq < 8; irq++) {
        if (m->pic_isr & (1 << irq)) break;
        if (pend & (1 << irq)) { ok = 1; break; }
    }
    m->cpu.irq_pending = ok || m->mouse_cb_pending;
}

static void pic_raise(Machine *m, int irq) { m->pic_irr |= (uint8_t)(1 << irq); pic_update(m); }

static void pic_eoi(Machine *m) {
    for (int i = 0; i < 8; i++)
        if (m->pic_isr & (1 << i)) { m->pic_isr &= (uint8_t)~(1 << i); break; }
    pic_update(m);
}

static void deliver_irq(Machine *m) {
    CPU *c = &m->cpu;
    uint8_t pend = m->pic_irr & (uint8_t)~m->pic_imr;
    if (!(c->fl & F_IF)) return;
    for (int irq = 0; irq < 8 && pend; irq++) {
        if (m->pic_isr & (1 << irq)) return; /* higher or equal priority in service */
        if (pend & (1 << irq)) {
            m->pic_irr &= (uint8_t)~(1 << irq);
            m->pic_isr |= (uint8_t)(1 << irq);
            pic_update(m);
            cpu_interrupt(c, (uint8_t)(8 + irq));
            return;
        }
    }
    /* the game's mouse event handler (INT 33h/0Ch): called like an
     * interrupt, through vector 74h (a ROM stub, see hle.c) */
    if (m->mouse_cb_pending && !m->mouse_cb_busy) {
        m->mouse_cb_busy = 1;
        cpu_interrupt(c, 0x74);
    }
}

/* a mouse event for the game's event handler, if it asked for this kind */
static void mouse_event(Machine *m, uint16_t cond) {
    if (!(m->mouse_cb_mask & cond) || !m->mouse_cb_seg) return;
    m->mouse_cb_cond |= cond;
    m->mouse_cb_pending = 1;
    pic_update(m);
}

/* ------------------------------------------------------------------ PIT */
static double pit_period_us(Machine *m, int ch) {
    uint32_t r = m->pit_reload[ch] ? m->pit_reload[ch] : 65536;
    return r * 1e6 / PIT_HZ;
}

static uint16_t pit_count(Machine *m, int ch) {
    uint32_t r = m->pit_reload[ch] ? m->pit_reload[ch] : 65536;
    double ticks = (now_us(m) - m->pit_start_us[ch]) * PIT_HZ / 1e6;
    uint32_t t = (uint32_t)fmod(ticks, (double)r);
    uint32_t v = r - t;
    if (m->pit_mode[ch] == 3) { v = (v * 2) % r; if (!v) v = r; }
    return (uint16_t)v;
}

static void opl_sync(Machine *m);
static void spk_to_opl(Machine *m, int pit);
static void joy_menu_tap(Machine *m);
static void pace_wait(Machine *m, double end);
void machine_joystick_menu(Machine *m, int on);
#ifndef JM_TAP
#define JM_TAP 2
#endif

static void pit_write(Machine *m, int port, uint8_t v) {
    if (port == 0x43) {
        int ch = v >> 6;
        if (ch == 3) return; /* read-back: ignore */
        int rw = (v >> 4) & 3;
        if (rw == 0) { m->pit_latch[ch] = pit_count(m, ch); m->pit_latched[ch] = 2; m->pit_rstate[ch] = 0; return; }
        m->pit_rw[ch] = (uint8_t)rw;
        m->pit_mode[ch] = (uint8_t)((v >> 1) & 7);
        if (m->pit_mode[ch] > 5) m->pit_mode[ch] -= 4;
        m->pit_wstate[ch] = 0; m->pit_rstate[ch] = 0;
        return;
    }
    int ch = port - 0x40;
    if (ch == 2) opl_sync(m); /* the sound so far still has the old pitch */
    switch (m->pit_rw[ch]) {
    case 1: m->pit_reload[ch] = v; break;
    case 2: m->pit_reload[ch] = (uint16_t)(v << 8); break;
    default:
        if (m->pit_wstate[ch] == 0) { m->pit_reload[ch] = (uint16_t)((m->pit_reload[ch] & 0xFF00) | v); m->pit_wstate[ch] = 1; return; }
        m->pit_reload[ch] = (uint16_t)((m->pit_reload[ch] & 0x00FF) | (v << 8)); m->pit_wstate[ch] = 0;
        break;
    }
    m->pit_start_us[ch] = now_us(m);
    if (ch == 2) spk_to_opl(m, 1);
    if (ch == 0) {
        m->next_irq0_us = now_us(m) + pit_period_us(m, 0);
        machine_logf(m, 1, "PIT ch0 reload=%u (%.2f Hz)\n", m->pit_reload[0], 1e6 / pit_period_us(m, 0));
    }
}

static uint8_t pit_read(Machine *m, int ch) {
    uint16_t v = m->pit_latched[ch] ? m->pit_latch[ch] : pit_count(m, ch);
    uint8_t r;
    int rw = m->pit_rw[ch] ? m->pit_rw[ch] : 3;
    if (rw == 1) r = (uint8_t)v;
    else if (rw == 2) r = (uint8_t)(v >> 8);
    else {
        r = m->pit_rstate[ch] ? (uint8_t)(v >> 8) : (uint8_t)v;
        m->pit_rstate[ch] ^= 1;
    }
    if (m->pit_latched[ch]) m->pit_latched[ch]--;
    return r;
}

/* ------------------------------------------------------------------ Tandy sound */
/* SN76496 as in the Tandy 1000 (3.579545 MHz): three square waves and a
 * noise generator, 4-bit attenuation in 2 dB steps. Run at clock/16 and
 * averaged per output sample. */
#define SN_CLOCK (3579545.0 / 16.0)
static void sn_reset(Machine *m) {
    for (int i = 0; i < 4; i++) { m->sn_vol[i] = 15; m->sn_cnt[i] = 1; m->sn_out[i] = 1; }
    for (int i = 0; i < 3; i++) m->sn_tone[i] = 0;
    m->sn_noise = 0; m->sn_latch = 0; m->sn_lfsr = 0x8000; m->sn_acc = 0; m->sn_hx = m->sn_hy = 0;
}

static void sn_write(Machine *m, uint8_t v) {
    if (v & 0x80) {
        m->sn_latch = (v >> 4) & 7;
        int ch = m->sn_latch >> 1;
        if (m->sn_latch & 1) m->sn_vol[ch] = v & 15;
        else if (ch < 3) m->sn_tone[ch] = (uint16_t)((m->sn_tone[ch] & 0x3F0) | (v & 15));
        else { m->sn_noise = v & 7; m->sn_lfsr = 0x8000; }
    } else {
        int ch = m->sn_latch >> 1;
        if (m->sn_latch & 1) m->sn_vol[ch] = v & 15;
        else if (ch < 3) m->sn_tone[ch] = (uint16_t)((m->sn_tone[ch] & 15) | (v & 0x3F) << 4);
        else { m->sn_noise = v & 7; m->sn_lfsr = 0x8000; }
    }
}

static int sn_sample(Machine *m) {
    static const int amp[16] = {6000, 4766, 3786, 3007, 2389, 1897, 1507, 1197, 951, 755, 600, 477, 379, 301, 239, 0};
    m->sn_acc += SN_CLOCK / m->audio_rate;
    int steps = (int)m->sn_acc, sum = 0;
    m->sn_acc -= steps;
    if (steps < 1) steps = 1;
    for (int k = 0; k < steps; k++) {
        for (int c = 0; c < 3; c++)
            if (--m->sn_cnt[c] <= 0) { m->sn_cnt[c] = m->sn_tone[c] ? m->sn_tone[c] : 1024; m->sn_out[c] ^= 1; }
        if (--m->sn_cnt[3] <= 0) {
            int r = m->sn_noise & 3;
            m->sn_cnt[3] = r == 3 ? (m->sn_tone[2] ? m->sn_tone[2] : 1024) : 0x10 << r;
            m->sn_out[3] ^= 1;
            if (m->sn_out[3]) {            /* the shift register steps on every second edge */
                uint32_t fb = m->sn_noise & 4 ? ((m->sn_lfsr >> 2) ^ (m->sn_lfsr >> 3)) & 1 : m->sn_lfsr & 1;
                m->sn_lfsr = (m->sn_lfsr >> 1) | fb << 15;
            }
        }
        for (int c = 0; c < 3; c++)       /* a period of 0 or 1 is a steady level */
            sum += (m->sn_tone[c] > 1 ? (m->sn_out[c] ? 1 : -1) : 1) * amp[m->sn_vol[c]];
        sum += ((m->sn_lfsr & 1) ? 1 : -1) * amp[m->sn_vol[3]];
    }
    /* the output is AC coupled, as on the real machine: a steady level
     * (period 1, used for low notes switched by the volume) carries no DC */
    double x = (double)sum / steps;
    m->sn_hy = x - m->sn_hx + (1.0 - 6.283185307 * 10.0 / m->audio_rate) * m->sn_hy;
    m->sn_hx = x;
    return (int)m->sn_hy;
}

/* ------------------------------------------------------------------ OPL */
static void opl_sync(Machine *m) {
    if (m->audio_rate <= 0) return;
    double target = now_us(m) * m->audio_rate / 1e6;
    while (m->audio_gen_pos < target) {
        int16_t s[2];
        if (GAME.audio_tick && m->audio_gen_pos >= m->tick_next) {
            /* game code that runs once per millisecond of sound (FM effects) */
            m->in_tick = 1; GAME.audio_tick(m); m->in_tick = 0;
            m->tick_next = m->audio_gen_pos + m->audio_rate / (GAME.audio_tick_hz > 0 ? GAME.audio_tick_hz : 1000.0);
        }
        OPL3_GenerateResampled(&m->opl, s);
        uint32_t used = m->audio_wpos - m->audio_rpos;
        if (used >= AUDIO_RING) m->audio_rpos++; /* overrun: drop oldest */
        uint32_t i = (m->audio_wpos % AUDIO_RING) * 2;
        /* PC speaker: PIT channel 2 square wave. The phase is accumulated,
         * so a new count only changes the pitch from here on (games such as
         * Battlehawks change it 237 times a second for the engine sound;
         * a phase computed from the absolute time jumped at every change and
         * buzzed). Each sample is the average of 8 sub-samples, which takes
         * the edge off the aliasing of the hard square wave. */
        double f = PIT_HZ / (m->pit_reload[2] ? m->pit_reload[2] : 65536);
        double step = f / m->audio_rate / 8.0;
        int hi = 0;
        for (int k = 0; k < 8; k++) {
            m->spk_phase += step;
            if (m->spk_phase >= 1.0) m->spk_phase -= floor(m->spk_phase);
            hi += m->spk_phase < 0.5;
        }
        int spk = m->spk_on && m->spk_mode != 1 ? (hi * 2 - 8) * 3000 / 8 : 0;
        if (m->spk_mode == 1) {   /* noise effects in AdLib mode: 1.2 kHz low-pass, +6 dB */
            double x = m->spk_on && m->spk_noise ? (hi * 2 - 8) * 3000 / 8 * 2.0 : 0;
            m->spk_lp += (x - m->spk_lp) * (1.0 - exp(-6.283185307 * 1200.0 / m->audio_rate));
            spk = (int)m->spk_lp;
        }
        if (m->spk_mode == 2) spk += sn_sample(m);
        int l = s[0] + spk, r = s[1] + spk;
        if (l > 32767) l = 32767; if (l < -32768) l = -32768;
        if (r > 32767) r = 32767; if (r < -32768) r = -32768;
        m->audio_ring[i] = (int16_t)l; m->audio_ring[i + 1] = (int16_t)r;
        m->audio_wpos++;
        m->audio_gen_pos += 1.0;
    }
}

int machine_audio_pull(Machine *m, int16_t *out, int frames) {
    int n = 0;
    while (n < frames && m->audio_rpos != m->audio_wpos) {
        uint32_t i = (m->audio_rpos % AUDIO_RING) * 2;
        out[n * 2] = m->audio_ring[i]; out[n * 2 + 1] = m->audio_ring[i + 1];
        m->audio_rpos++; n++;
    }
    return n;
}

static uint8_t opl_status(Machine *m) {
    uint8_t st = 0;
    if ((m->opl_ctrl & 1) && !(m->opl_ctrl & 0x40)) {
        double p = (256 - m->opl_timer1) * 80.0;
        if (now_us(m) - m->opl_t1_start >= p) st |= 0x40;
    }
    if ((m->opl_ctrl & 2) && !(m->opl_ctrl & 0x20)) {
        double p = (256 - m->opl_timer2) * 320.0;
        if (now_us(m) - m->opl_t2_start >= p) st |= 0x20;
    }
    if (st) st |= 0x80;
    return st | 0x06;  /* low bits as on a real OPL2 */
}

void machine_audio_sync(Machine *m) { if (!m->in_tick) opl_sync(m); }

void machine_opl_write(Machine *m, int reg, uint8_t v) {
    if (!m->in_tick) opl_sync(m);
    OPL3_WriteReg(&m->opl, (uint16_t)reg, v);
}

static void opl_write_data(Machine *m, uint8_t v) {
    uint8_t r = m->opl_index;
    if (r == 2) m->opl_timer1 = v;
    else if (r == 3) m->opl_timer2 = v;
    else if (r == 4) {
        if (v & 0x80) { m->opl_ctrl &= 0x03; m->opl_t1_start = m->opl_t2_start = now_us(m); return; }
        if ((v & 1) && !(m->opl_ctrl & 1)) m->opl_t1_start = now_us(m);
        if ((v & 2) && !(m->opl_ctrl & 2)) m->opl_t2_start = now_us(m);
        m->opl_ctrl = v;
        return;
    }
    opl_sync(m);
    OPL3_WriteReg(&m->opl, r, v);
}

/* ------------------------------------------------------------------ VGA */
static uint8_t vga_rd(void *h, uint32_t a);
static void vga_wr(void *h, uint32_t a, uint8_t v);

static void vga_update_mapping(Machine *m) {
    int unchained = !(m->seq[4] & 0x08);
    int graphics = m->vmode == 0x13 || m->vmode == 0x0D || m->vmode == 0x12 || m->vmode == 0x10 || m->vmode == 0x0E;
    int planar = graphics && (unchained || m->vmode != 0x13);
    if (planar != m->planar) {
        machine_logf(m, 1, "VGA planar mode %s (mode %02X seq4=%02X)\n", planar ? "ON" : "off", m->vmode, m->seq[4]);
        if (planar && m->vmode == 0x13) {
            /* convert chained content to planes */
            for (uint32_t i = 0; i < 65536; i++)
                m->vram[(i & 3) * 65536 + (i >> 2)] = m->mem[0xA0000 + i];
        }
        m->planar = planar;
    }
    m->cpu.vga_hooked = planar;
}

static uint8_t vga_rd(void *h, uint32_t a) {
    Machine *m = h;
    uint32_t off = a - 0xA0000;
    for (int p = 0; p < 4; p++) m->latch[p] = m->vram[p * 65536 + off];
    if (m->gc[5] & 0x08) { /* read mode 1: color compare */
        uint8_t res = 0xFF;
        for (int p = 0; p < 4; p++) {
            if (!(m->gc[7] & (1 << p))) continue;
            uint8_t cc = (m->gc[2] & (1 << p)) ? 0xFF : 0x00;
            res &= (uint8_t)~(m->latch[p] ^ cc);
        }
        return res;
    }
    return m->latch[m->gc[4] & 3];
}

static void vga_wr(void *h, uint32_t a, uint8_t v) {
    Machine *m = h;
    uint32_t off = a - 0xA0000;
    uint8_t mask = m->seq[2] & 0x0F;
    int wmode = m->gc[5] & 3;
    int rot = m->gc[3] & 7, func = (m->gc[3] >> 3) & 3;
    uint8_t bm = m->gc[8];
    if (wmode == 0 || wmode == 3) v = (uint8_t)((v >> rot) | (v << (8 - rot)));
    if (wmode == 3) { bm &= v; }
    for (int p = 0; p < 4; p++) {
        if (!(mask & (1 << p))) continue;
        uint8_t d;
        if (wmode == 1) { m->vram[p * 65536 + off] = m->latch[p]; continue; }
        if (wmode == 0) d = (m->gc[1] & (1 << p)) ? ((m->gc[0] & (1 << p)) ? 0xFF : 0) : v;
        else if (wmode == 2) d = (v & (1 << p)) ? 0xFF : 0;
        else d = (m->gc[0] & (1 << p)) ? 0xFF : 0;
        switch (func) {
        case 1: d &= m->latch[p]; break;
        case 2: d |= m->latch[p]; break;
        case 3: d ^= m->latch[p]; break;
        }
        d = (uint8_t)((d & bm) | (m->latch[p] & ~bm));
        m->vram[p * 65536 + off] = d;
    }
}

static void vga_dac_update(Machine *m, int i) {
    uint8_t r = m->dac[i][0] & 63, g = m->dac[i][1] & 63, b = m->dac[i][2] & 63;
    m->palette_rgba[i] = 0xFF000000u | ((uint32_t)((b << 2) | (b >> 4)) << 16) |
                         ((uint32_t)((g << 2) | (g >> 4)) << 8) | (uint32_t)((r << 2) | (r >> 4));
}

void vga_set_dac(Machine *m, int i, uint8_t r, uint8_t g, uint8_t b) {
    m->dac[i][0] = r; m->dac[i][1] = g; m->dac[i][2] = b;
    vga_dac_update(m, i);
}

static void vga_out(Machine *m, uint16_t port, uint8_t v) {
    switch (port) {
    case 0x3C0:
        if (!m->attr_flip) m->attr_idx = v;
        else m->attr[m->attr_idx & 0x1F] = v;
        m->attr_flip ^= 1;
        break;
    case 0x3C2: m->misc = v; break;
    case 0x3C4: m->seq_idx = v & 7; break;
    case 0x3C5:
        m->seq[m->seq_idx] = v;
        if (m->seq_idx == 4) vga_update_mapping(m);
        break;
    case 0x3C6: m->dac_mask = v; break;
    case 0x3C7: m->dac_ridx = v; m->dac_rcomp = 0; m->dac_state = 0; break;
    case 0x3C8: m->stat_dac++; m->dac_widx = v; m->dac_wcomp = 0; m->dac_state = 3; break;
    case 0x3C9:
        m->dac[m->dac_widx][m->dac_wcomp] = v & 63;
        if (++m->dac_wcomp == 3) { vga_dac_update(m, m->dac_widx); m->dac_wcomp = 0; m->dac_widx++; }
        break;
    case 0x3CE: m->gc_idx = v & 15; break;
    case 0x3CF: m->gc[m->gc_idx] = v; break;
    case 0x3D4: case 0x3B4: m->crtc_idx = v & 31; break;
    case 0x3D5: case 0x3B5: m->crtc[m->crtc_idx] = v; break;
    default: break;
    }
}

static uint8_t vga_in(Machine *m, uint16_t port) {
    switch (port) {
    case 0x3C0: return m->attr_idx;
    case 0x3C1: return m->attr[m->attr_idx & 0x1F];
    case 0x3C2: return 0x10;
    case 0x3C4: return m->seq_idx;
    case 0x3C5: return m->seq[m->seq_idx];
    case 0x3C6: return m->dac_mask;
    case 0x3C7: return m->dac_state;
    case 0x3C8: return m->dac_widx;
    case 0x3C9: {
        uint8_t v = m->dac[m->dac_ridx][m->dac_rcomp];
        if (++m->dac_rcomp == 3) { m->dac_rcomp = 0; m->dac_ridx++; }
        return v;
    }
    case 0x3CC: return m->misc;
    case 0x3CE: return m->gc_idx;
    case 0x3CF: return m->gc[m->gc_idx];
    case 0x3D4: return m->crtc_idx;
    case 0x3D5: return m->crtc[m->crtc_idx];
    case 0x3DA: case 0x3BA: {
        m->stat_3da++;
        m->attr_flip = 0;
        /* the vertical retrace comes at the monitor's refresh rate (70 Hz on
         * VGA), or at m->retrace_hz: a game that waits for it once per frame
         * then runs at that frame rate when the emulated CPU is fast enough */
        double frame = m->retrace_hz > 0 && !(m->phase_ips > 0) ? 1e6 / m->retrace_hz : VGA_FRAME_US;
        double now = now_us(m);
        double t = fmod(now, frame);
        uint8_t r = 0;
        int in_retrace = t >= frame - VGA_RETRACE_US;
        if (in_retrace) r |= 0x09;
        if (in_retrace && !m->saw_retrace) m->retrace_count++;
        m->saw_retrace = in_retrace;
        /* retrace_idle: a tight loop reading this port waits for the retrace
         * to begin or end. Instead of emulating every turn of the loop, let
         * the CPU sleep until the next change (the game sees the same). */
        if (m->retrace_idle) {
            if (m->cpu.icount - m->last_3da_ic < 64) m->poll_3da_run++; else m->poll_3da_run = 0;
            m->last_3da_ic = m->cpu.icount;
            if (m->poll_3da_run >= 16 && m->in_slice) {
                double wake = in_retrace ? now + (frame - t) : now + (frame - VGA_RETRACE_US - t);
                if (wake - now > 20.0) {
                    m->idle_until = wake;
                    m->idle_skipped_us += (uint64_t)(wake - now);
                    m->cpu.halted = 1;   /* ends the CPU slice after this IN */
                    m->poll_3da_run = 0;
                }
            }
        }
        if (!in_retrace) {
            /* horizontal blanking toggles at 31.5 kHz */
            double h = fmod(now, 31.78);
            if (h > 25.4) r |= 0x01;
        }
        return r;
    }
    default: return 0xFF;
    }
}

/* ------------------------------------------------------------------ ports */
/* the automatic joystick calibration is still going on */
static int joy_cal_active(const Machine *m) {
    return m->joy_autocal && m->joy_cal_step < 3 * (m->joy_autocal >= 2 ? 4 : 3);
}

static uint8_t port_in(void *h, uint16_t port) {
    Machine *m = h;
    switch (port) {
    case 0x20: return m->pic_irr;
    case 0x21: return m->pic_imr;
    case 0x40: case 0x41: case 0x42: return pit_read(m, port - 0x40);
    case 0x60: return m->kb_data;
    case 0x61: {
        /* bit 4 toggles with refresh, bit 5 = timer 2 output */
        uint8_t v = m->port61 & 0x0F;
        if (fmod(now_us(m), 30.0) < 15.0) v |= 0x10;
        if (m->port61 & 1) {
            double per = pit_period_us(m, 2);
            if (fmod(now_us(m) - m->pit_start_us[2], per) < per / 2) v |= 0x20;
        }
        return v;
    }
    case 0x64: return 0x14;
    case 0x201: {
        m->joy_reads++;
        io_delay(m, 1.0); /* an ISA I/O read takes about a microsecond */
        uint8_t v = 0xF0;
        int cal = joy_cal_active(m);
        uint8_t btn = cal ? (uint8_t)m->joy_cal_btn : m->joy_buttons;
        for (int b = 0; b < 4; b++) if (btn & (1 << b)) v &= (uint8_t)~(0x10 << b);
        /* The one-shot timers are modelled in port reads rather than time, so
         * the game's counting loops give the same result at any CPU speed
         * (about 500 reads at centre, like a 386 on an ISA bus). */
        uint64_t reads = m->joy_reads - m->joy_reads_at_trigger;
        for (int a = 0; a < 4; a++) {
            float pos = m->joy_axis[a];
            if (cal && a == 0) pos = m->joy_cal_x;
            if (cal && a == 1) pos = m->joy_cal_y;
            if (m->joy_menu_taps && a < 2) pos = m->jm_axis[a];
            if (pos < -1) pos = -1;
            if (pos > 1) pos = 1;
            if (a >= 2 && m->joy_axis[a] < -1.5f) continue; /* absent axis */
            uint64_t len = 20 + (uint64_t)((pos + 1.0f) * 500.0f);
            if (reads < len) v |= (uint8_t)(1 << a);
        }
        return v;
    }
    case 0x388: case 0x228: case 0x220: case 0x222: return opl_status(m);
    case 0x389: case 0x229: case 0x221: case 0x223: return 0xFF;
    case 0x226: case 0x22A: case 0x22C: case 0x22E: return 0xFF; /* no SB DSP */
    case 0x70: case 0x71: return 0;
    }
    if (port >= 0x3B0 && port <= 0x3DF) return vga_in(m, port);
    machine_logf(m, 2, "IN  %04X\n", port);
    return 0xFF;
}

/* Menus on the joystick port (Battlehawks): the game moves the selection at
 * every poll while the stick is deflected, every 10-15 ms, far too fast to
 * stop on the option you want. In menus a deflection is therefore shown as
 * a tap of a few polls, repeated like a held key: after 450 ms, then every
 * 180 ms. In flight the stick is passed on unchanged. */
static void joy_menu_tap(Machine *m) {
    int d[2];
    for (int a = 0; a < 2; a++) d[a] = m->joy_axis[a] > 0.5f ? 1 : (m->joy_axis[a] < -0.5f ? -1 : 0);
    double now = now_us(m);
    if (d[0] != m->jm_dir[0] || d[1] != m->jm_dir[1]) {
        m->jm_dir[0] = d[0]; m->jm_dir[1] = d[1];
        m->jm_left = d[0] || d[1] ? JM_TAP : 0;
        m->jm_next_us = now + 450000.0;
    } else if ((d[0] || d[1]) && now >= m->jm_next_us) {
        m->jm_left = JM_TAP;
        m->jm_next_us = now + 180000.0;
    }
    for (int a = 0; a < 2; a++) m->jm_axis[a] = m->jm_left > 0 ? (float)d[a] : 0.0f;
    if (m->jm_left > 0) m->jm_left--;
}

static void port_out(void *h, uint16_t port, uint8_t v) {
    Machine *m = h;
    switch (port) {
    case 0x20:
        if (v & 0x10) { m->pic_icw_step = 1; m->pic_isr = 0; return; }
        if (v == 0x20) pic_eoi(m);
        else if ((v & 0xE0) == 0x60) { m->pic_isr &= (uint8_t)~(1 << (v & 7)); pic_update(m); }
        return;
    case 0x21:
        if (m->pic_icw_step) { if (++m->pic_icw_step > 3) m->pic_icw_step = 0; return; }
        m->pic_imr = v; pic_update(m); return;
    case 0x40: case 0x41: case 0x42: case 0x43: pit_write(m, port, v); return;
    case 0x61:
        opl_sync(m);
        m->port61 = v;
        m->spk_on = (v & 3) == 3;
        spk_to_opl(m, 0);
        return;
    case 0x3D8: m->cga_mode = v; return;
    case 0x3D9: m->cga_color = v; return;
    case 0x201:
        m->joy_trigger_us = now_us(m); m->joy_triggers++; m->joy_reads_at_trigger = m->joy_reads;
        if (m->joy_triggers == 1) { m->joy_cal_t = m->time_us; m->joy_cal_trig = 1; }
        { int t = GAME.menu_joystick && !machine_in_3d(m) && !joy_cal_active(m); machine_joystick_menu(m, t); }
        if (m->joy_menu_taps) joy_menu_tap(m);
        return;
    case 0x388: case 0x228: case 0x220: case 0x222: m->opl_index = v;
        return;
    case 0x389: case 0x229: case 0x221: case 0x223: opl_write_data(m, v); return;
    case 0xC0: opl_sync(m); sn_write(m, v); return;
    case 0x80: case 0xA0: case 0xA1: return;
    }
    if (port >= 0x3B0 && port <= 0x3DF) { vga_out(m, port, v); return; }
    if (port <= 0x0F || (port >= 0x81 && port <= 0x8F)) return; /* DMA */
    machine_logf(m, 2, "OUT %04X,%02X\n", port, v);
}

/* ------------------------------------------------------------------ input */
static void kbq_put(Machine *m, int scancode, int ext, int down);

void machine_key(Machine *m, int scancode, int ext, int down) {
    int code = scancode | (ext ? 0x100 : 0);
    int once = 0;
    for (int i = 0; i < 4; i++) if (m->key_once[i] && m->key_once[i] == code) once = 1;
    if (!down && m->ko_held == code) {
        m->ko_held = 0;
        if (once) return;   /* the release is sent by service_events */
        /* left the list while held: an ordinary release as well (harmless twice) */
    } else if (once) {
        /* a key that acts once per press (Machine.key_once) */
        if (!down) { /* pressed before it was a key-once key: an ordinary release */ }
        else {
            if (m->ko_held == code) return;   /* still held: no repeat */
            m->ko_held = code;
            if (m->ko_state && m->ko_code == code) return;   /* the last press is not done yet */
            if (m->ko_state) kbq_put(m, m->ko_code & 0xFF, (m->ko_code & 0x100) != 0, 0);   /* another key-once key */
            m->ko_code = code; m->ko_state = 1;
            kbq_put(m, scancode, ext, 1);
            return;
        }
    }
    int modifier = scancode == 0x2A || scancode == 0x36 || scancode == 0x1D || scancode == 0x38 || scancode == 0x3A || scancode == 0x45 || scancode == 0x46;
    if (down && !modifier) { m->typ_code = code; m->typ_next_us = m->time_us + m->typ_delay_us; }
    else if (!down && code == m->typ_code) m->typ_code = 0;
    kbq_put(m, scancode, ext, down);
}

static void kbq_put(Machine *m, int scancode, int ext, int down) {
    int n = 0;
    uint8_t codes[2];
    if (ext) codes[n++] = 0xE0;
    codes[n++] = (uint8_t)(scancode | (down ? 0 : 0x80));
    for (int i = 0; i < n; i++) {
        if (((m->kbq_tail + 1) & 255) == m->kbq_head) return;
        m->kbq[m->kbq_tail] = codes[i];
        m->kbq_tail = (m->kbq_tail + 1) & 255;
    }
}

/* The games keep their own cursor and only use the driver's position deltas, so
 * the driver position is not clamped to the screen: clamping would make the
 * two drift apart at the edges. */
static void mouse_clip(Machine *m) {
    if (m->mouse_x < -30000) m->mouse_x = -30000;
    if (m->mouse_x > 30000) m->mouse_x = 30000;
    if (m->mouse_y < -30000) m->mouse_y = -30000;
    if (m->mouse_y > 30000) m->mouse_y = 30000;
}
void machine_mouse_move(Machine *m, int dx, int dy) {
    m->mouse_x += dx; m->mouse_y += dy;
    m->mouse_mickey_x += dx * 2; m->mouse_mickey_y += dy * 2;
    mouse_clip(m);
    if (dx || dy) mouse_event(m, 1);
}
void machine_mouse_abs(Machine *m, double fx, double fy) {
    int nx = m->mouse_minx + (int)(fx * (m->mouse_maxx - m->mouse_minx + 1));
    int ny = m->mouse_miny + (int)(fy * (m->mouse_maxy - m->mouse_miny + 1));
    m->mouse_mickey_x += (nx - m->mouse_x) * 2; m->mouse_mickey_y += (ny - m->mouse_y) * 2;
    int moved = nx != m->mouse_x || ny != m->mouse_y;
    m->mouse_x = nx; m->mouse_y = ny;
    mouse_clip(m);
    if (moved) mouse_event(m, 1);
}
int machine_mouse_visible(Machine *m) {
    if (!m->mouse_click_once) return m->mouse_phys;
    for (int b = 0; b < 3; b++) {
        int bit = 1 << b;
        if (!(m->mouse_shown_btn & bit)) continue;
        if (!m->mouse_seen[b]) { m->mouse_seen[b] = 1; m->mouse_seen_ic[b] = m->cpu.icount; m->mouse_seen_frame[b] = m->retrace_count; m->mouse_seen_dos[b] = m->dos_calls; continue; }
        /* hide the press once the game has acted on it: at the next frame
         * (menu loops wait for the retrace once per frame), when it goes to
         * DOS after seeing the click (to list or load files for the next
         * menu), or after about a frame's worth of instructions at the
         * speed of an old PC */
        if (m->retrace_count != m->mouse_seen_frame[b] || m->dos_calls != m->mouse_seen_dos[b] ||
            m->cpu.icount - m->mouse_seen_ic[b] >= 40000) m->mouse_shown_btn &= ~bit;
    }
    return m->mouse_shown_btn;
}
void machine_mouse_buttons(Machine *m, int buttons) {
    for (int b = 0; b < 3; b++) {
        int bit = 1 << b;
        if ((buttons & bit) && !(m->mouse_phys & bit)) { m->mouse_shown_btn |= bit; m->mouse_seen[b] = 0; }
        if (!(buttons & bit)) m->mouse_shown_btn &= ~bit;
    }
    m->mouse_phys = buttons;
    uint16_t cond = 0;
    for (int b = 0; b < 3; b++) {
        int was = (m->mouse_buttons >> b) & 1, now = (buttons >> b) & 1;
        if (!was && now) { m->mouse_press_cnt[b]++; m->mouse_press_x[b] = m->mouse_x; m->mouse_press_y[b] = m->mouse_y; cond |= (uint16_t)(2 << (b * 2)); }
        if (was && !now) { m->mouse_rel_cnt[b]++; m->mouse_rel_x[b] = m->mouse_x; m->mouse_rel_y[b] = m->mouse_y; cond |= (uint16_t)(4 << (b * 2)); }
    }
    m->mouse_buttons = buttons;
    if (cond) mouse_event(m, cond);
}
void machine_joystick_menu(Machine *m, int on) {
    if (on && !m->joy_menu_taps) { m->jm_dir[0] = m->jm_dir[1] = 0; m->jm_left = 0; m->jm_axis[0] = m->jm_axis[1] = 0; }
    m->joy_menu_taps = on;
}

void machine_joystick(Machine *m, float x, float y, float x2, float y2, int buttons) {
    m->joy_axis[0] = x; m->joy_axis[1] = y; m->joy_axis[2] = x2; m->joy_axis[3] = y2;
    m->joy_buttons = (uint8_t)buttons;
}

/* ------------------------------------------------------------------ render */
static const uint8_t font8x8[256][8] = {
#include "font8x8.inc"
};

int machine_render(Machine *m, uint32_t *rgba, int *w, int *h) {
    if (GAME.overlay && GAME.overlay(m, rgba, w, h)) return 1;
    if (m->vmode == 0x13) {
        *w = 320; *h = 200;
        if (!m->planar) {
            const uint8_t *src = m->mem + 0xA0000;
            for (int i = 0; i < 64000; i++) rgba[i] = m->palette_rgba[src[i] & m->dac_mask];
        } else {
            uint32_t start = ((uint32_t)m->crtc[0x0C] << 8) | m->crtc[0x0D];
            uint32_t stride = (uint32_t)m->crtc[0x13] * 2;
            if (!stride) stride = 80;
            int lines = (m->crtc[9] & 0x1F) ? 200 : 400;
            *h = lines;
            for (int y = 0; y < lines; y++)
                for (int x = 0; x < 320; x++) {
                    uint32_t off = (start + y * stride + (x >> 2)) & 0xFFFF;
                    rgba[y * 320 + x] = m->palette_rgba[m->vram[(x & 3) * 65536 + off] & m->dac_mask];
                }
        }
        if (m->post_fx && GAME.post_render && machine_in_3d(m)) GAME.post_render(m, rgba, *w, *h);
        return 1;
    }
    if (m->vmode == 0x04 || m->vmode == 0x05) {
        /* CGA 320x200x4: two interleaved banks at B800:0000 / B800:2000 */
        static const uint8_t cgapal[16][3] = {
            {0,0,0},{0,0,170},{0,170,0},{0,170,170},{170,0,0},{170,0,170},{170,85,0},{170,170,170},
            {85,85,85},{85,85,255},{85,255,85},{85,255,255},{255,85,85},{255,85,255},{255,255,85},{255,255,255}};
        int sel = m->cga_color, hi = (sel & 0x10) ? 8 : 0, map[4];
        map[0] = sel & 15;
        if (m->vmode == 0x05 || (m->cga_mode & 0x04)) { map[1] = 3 + hi; map[2] = 4 + hi; map[3] = 7 + hi; }
        else if (sel & 0x20) { map[1] = 3 + hi; map[2] = 5 + hi; map[3] = 7 + hi; }
        else { map[1] = 2 + hi; map[2] = 4 + hi; map[3] = 6 + hi; }
        uint32_t pc[4];
        for (int i = 0; i < 4; i++) pc[i] = 0xFF000000u | ((uint32_t)cgapal[map[i]][2] << 16) | ((uint32_t)cgapal[map[i]][1] << 8) | cgapal[map[i]][0];
        *w = 320; *h = 200;
        for (int y = 0; y < 200; y++) {
            const uint8_t *row = m->mem + 0xB8000 + (y & 1) * 0x2000 + (y >> 1) * 80;
            for (int x = 0; x < 320; x++) rgba[y * 320 + x] = pc[(row[x >> 2] >> (6 - 2 * (x & 3))) & 3];
        }
        return 1;
    }
    if (m->vmode == 0x0D || m->vmode == 0x0E || m->vmode == 0x10 || m->vmode == 0x12) {
        int W = m->vmode == 0x0D ? 320 : 640;
        int H = m->vmode == 0x12 ? 480 : (m->vmode == 0x10 ? 350 : 200);
        *w = W; *h = H;
        uint32_t start = ((uint32_t)m->crtc[0x0C] << 8) | m->crtc[0x0D];
        uint32_t stride = W / 8;
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                uint32_t off = (start + y * stride + (x >> 3)) & 0xFFFF;
                int bit = 7 - (x & 7), ci = 0;
                for (int p = 0; p < 4; p++) ci |= ((m->vram[p * 65536 + off] >> bit) & 1) << p;
                if (GAME.palette) rgba[y * W + x] = (uint32_t)ci;   /* colour numbers first */
                else rgba[y * W + x] = m->palette_rgba[m->attr[ci & 15] & 0x3F];
            }
        if (GAME.palette) {
            /* the game profile sees the colour numbers (to recognise the
             * screen) and may change the 16 colours before they are applied */
            uint32_t pal[16];
            for (int i = 0; i < 16; i++) pal[i] = m->palette_rgba[m->attr[i] & 0x3F];
            GAME.palette(m, pal, rgba, W, H);
            for (int i = 0; i < W * H; i++) rgba[i] = pal[rgba[i] & 15];
        }
        if (m->post_fx && GAME.post_render && machine_in_3d(m)) GAME.post_render(m, rgba, *w, *h);
        return 1;
    }
    /* text mode 80x25 rendered with 8x8 font -> 640x200 */
    *w = 640; *h = 200;
    static const uint8_t ega[16][3] = {
        {0,0,0},{0,0,42},{0,42,0},{0,42,42},{42,0,0},{42,0,42},{42,21,0},{42,42,42},
        {21,21,21},{21,21,63},{21,63,21},{21,63,63},{63,21,21},{63,21,63},{63,63,21},{63,63,63}};
    for (int row = 0; row < 25; row++)
        for (int col = 0; col < 80; col++) {
            uint8_t ch = m->mem[0xB8000 + (row * 80 + col) * 2];
            uint8_t at = m->mem[0xB8000 + (row * 80 + col) * 2 + 1];
            for (int yy = 0; yy < 8; yy++) {
                uint8_t bits = font8x8[ch][yy];
                for (int xx = 0; xx < 8; xx++) {
                    int ci = (bits & (0x80 >> xx)) ? (at & 15) : (at >> 4) & 7;
                    uint32_t col32 = 0xFF000000u | ((uint32_t)(ega[ci][2] * 4) << 16) | ((uint32_t)(ega[ci][1] * 4) << 8) | (uint32_t)(ega[ci][0] * 4);
                    rgba[(row * 8 + yy) * 640 + col * 8 + xx] = col32;
                }
            }
        }
    return 1;
}

const uint8_t *machine_font8x8(void) { return &font8x8[0][0]; }

int machine_mouse_active(Machine *m) { return m->time_us - m->mouse_last_poll_us < 300000.0; }

/* ------------------------------------------------------------------ run */
/* The game asks to centre the stick, then upper-left, then lower-right (and
 * with joy_autocal=2 the centre once more), each confirmed with the fire
 * button. Answer that automatically, paced by the game's own joystick
 * polling. */
static void joy_autocal_update(Machine *m) {
    static const float tx[4] = {0, -1, 1, 0}, ty[4] = {0, -1, 1, 0};
    if (!joy_cal_active(m) || !m->joy_triggers) return;
    if (m->su_i < m->su_n) return; /* start-up keys first */
    int target = m->joy_cal_step / 3, phase = m->joy_cal_step % 3;
    double el = m->time_us - m->joy_cal_t;
    uint64_t polls = m->joy_triggers - m->joy_cal_trig;
    m->joy_cal_x = tx[target]; m->joy_cal_y = ty[target];
    int advance = 0;
    if (phase == 0) { m->joy_cal_btn = 0; advance = polls >= 8 && el > 300000; }
    else if (phase == 1) { m->joy_cal_btn = 1; advance = polls >= 4 && el > 150000; }
    else { m->joy_cal_btn = 0; advance = polls >= 8 && el > 400000; }
    if (advance) {
        m->joy_cal_step++; m->joy_cal_t = m->time_us; m->joy_cal_trig = m->joy_triggers;
        if (!joy_cal_active(m)) machine_logf(m, 0, "joystick calibration answered automatically\n");
    }
}

static void service_events(Machine *m) {
    joy_autocal_update(m);
    /* typematic: repeat the held key at the BIOS rate (default 10.9/s after
     * 500 ms) instead of the host's, so keyboard flying feels as in 1991 */
    if (m->typ_code && m->time_us >= m->typ_next_us) {
        int queued = (m->kbq_tail - m->kbq_head) & 255;
        if (queued < 4) kbq_put(m, m->typ_code & 0xFF, (m->typ_code & 0x100) != 0, 1);
        m->typ_next_us += 1e6 / m->typ_rate_hz;
        if (m->typ_next_us < m->time_us) m->typ_next_us = m->time_us + 1e6 / m->typ_rate_hz;
    }
    while (m->time_us >= m->next_irq0_us) {
        if (m->pic_irr & 1) { m->lost_ticks++; machine_logf(m, 2, "lost timer tick at %04X:%04X\n", m->cpu.s[CS], m->cpu.ip); }
        m->ticks_raised++;
        pic_raise(m, 0);
        m->next_irq0_us += pit_period_us(m, 0);
    }
    if (m->kbq_head != m->kbq_tail && m->time_us >= m->kb_next_us &&
        !(m->pic_irr & 2) && !(m->pic_isr & 2)) {
        m->kb_data = m->kbq[m->kbq_head];
        m->kbq_head = (m->kbq_head + 1) & 255;
        pic_raise(m, 1);
        m->kb_next_us = m->time_us + 1000.0;
        /* a key-once press reached the game: it is released after the next retrace */
        if (m->ko_state == 1 && m->kb_data == (m->ko_code & 0xFF)) { m->ko_state = 2; m->ko_rc = m->retrace_count; m->ko_release_at = m->time_us; }
    }
    /* (or after 200 ms, for a program that does not wait for the retrace) */
    if (m->ko_state == 2 && (m->retrace_count != m->ko_rc || m->time_us - m->ko_release_at > 200000.0)) {
        m->ko_state = 3;
        m->ko_release_at = m->time_us + (m->key_once_delay_us > 0 ? m->key_once_delay_us : 8000.0);
    }
    if (m->ko_state == 3 && m->time_us >= m->ko_release_at) {
        kbq_put(m, m->ko_code & 0xFF, (m->ko_code & 0x100) != 0, 0);
        m->ko_state = 0;
    }
}

int machine_sig_match(const uint8_t *p, const uint8_t *sig, const uint8_t *any, size_t n) {
    for (size_t i = 0; i < n; i++) if ((!any || !any[i]) && p[i] != sig[i]) return 0;
    return 1;
}

void machine_queue_keys(Machine *m, const uint8_t *codes, double delay_ms) {
    m->su_n = 0;
    while (m->su_n < (int)sizeof m->su_codes && codes[m->su_n]) { m->su_codes[m->su_n] = codes[m->su_n]; m->su_n++; }
    m->su_i = 0; m->su_down = 0;
    m->su_next_us = m->time_us + delay_ms * 1000.0;
}

/* keys typed for the player at start-up (GAME.startup_keys) */
static void service_startup_keys(Machine *m) {
    if (m->su_i >= m->su_n || m->time_us < m->su_next_us) return;
    machine_key(m, m->su_codes[m->su_i], 0, !m->su_down);
    if (!m->su_down) { m->su_down = 1; m->su_next_us = m->time_us + 80000.0; }
    else {
        m->su_down = 0; m->su_i++; m->su_next_us = m->time_us + 300000.0;
        /* the joystick calibration the keys lead to is answered from here on */
        if (m->su_i >= m->su_n) { m->joy_cal_step = 0; m->joy_cal_t = m->time_us; m->joy_cal_trig = m->joy_triggers; }
    }
}

void machine_run(Machine *m, double us) {
    /* The end is counted from where the previous call should have ended, not
     * from where it did: a CPU slice can run a little past its end, and
     * without this those overshoots added up (about 3% at 3 MIPS), so the
     * emulation ran ahead of real time. At most 50 ms is made up. */
    if (m->run_target_us < m->time_us - 50000.0) m->run_target_us = m->time_us - 50000.0;
    m->run_target_us += us;
    double end = m->run_target_us;
    CPU *c = &m->cpu;
    int in3d = m->pace_fps > 0 && machine_in_3d(m);
    m->ips_run = m->phase_ips > 0 ? m->phase_ips : m->ips * (in3d ? m->pace_boost : 1.0);
    if (!in3d) m->pace_stall = 0;
    while (m->time_us < end && !m->exited) {
        service_startup_keys(m);
        service_events(m);
        if (m->pace_stall) { pace_wait(m, end); continue; }
        deliver_irq(m);
        double next = end;
        if (m->next_irq0_us < next) next = m->next_irq0_us;
        if (m->kbq_head != m->kbq_tail && m->kb_next_us < next && m->kb_next_us > m->time_us) next = m->kb_next_us;
        if (!c->halted) m->idle_until = 0; /* woken early by an interrupt */
        if (c->halted && m->idle_until > 0) {
            /* sleeping through a retrace wait loop (retrace_idle): wake at
             * idle_until, or earlier for an interrupt (deliver_irq) */
            double w = m->idle_until < next ? m->idle_until : next;
            if (w > m->time_us) m->time_us = w;
            if (m->time_us >= m->idle_until) { m->idle_until = 0; c->halted = 0; }
            continue;
        }
        if (c->halted) {
            if (!(c->fl & F_IF)) { machine_logf(m, 0, "CPU halted with interrupts disabled at %04X:%04X\n", c->s[CS], c->ip); m->exited = 1; break; }
            m->time_us = next > m->time_us ? next : m->time_us + 1;
            continue;
        }
        double span = next - m->time_us;
        int n = (int)(span * m->ips_run);
        if (n < 16) n = 16;
        if (n > 4000) n = 4000;
        m->slice_t0 = m->time_us; m->slice_ic0 = c->icount; m->in_slice = 1;
        m->slice_deadline = next;
        cpu_run(c, n);
        m->time_us = now_us(m);
        m->in_slice = 0;
        if (c->fault) { c->fault = 0; }
    }
    opl_sync(m);
    /* about once per emulated second the game profile looks for its routines
     * (e.g. the frame-present routine, which sets cpu.watch_lin) */
    if (m->time_us - m->sig_scan_us > 1e6) {
        m->sig_scan_us = m->time_us;
        if (m->hires && GAME.view && GAME.view->scan) GAME.view->scan(m->hires, m, machine_in_3d(m));
        if (GAME.scan) GAME.scan(m);
    }
}

/* games that wait for the retrace once per frame: the retraces they saw */
uint64_t machine_frames(Machine *m) { return GAME.frame_by_retrace ? m->retrace_count : m->cpu.watch_hits; }

static void pace_hold(Machine *m, CPU *c);

/* an indirect call (FF /2 near, FF /3 far) that ends just before a */
static int call_ind(const uint8_t *mem, uint32_t a, int reg) {
    for (int len = 2; len <= 4; len++) {
        uint8_t op = mem[a - len], mr = mem[a - len + 1];
        if (op != 0xFF || (mr >> 3 & 7) != reg) continue;
        int mod = mr >> 6, rm = mr & 7;
        int n = mod == 1 ? 3 : mod == 2 ? 4 : mod == 0 && rm == 6 ? 4 : 2;
        if (n == len && !(reg == 3 && mod == 3)) return 1;
    }
    return 0;
}

static void on_present(void *host, CPU *c) {
    Machine *m = host;
    if (m->hires && GAME.view->present) GAME.view->present(m->hires, m, c);
    m->present_ds = c->s[DS];
    if (GAME.frame_shown) GAME.frame_shown(m);
    int pace = m->pace_fps > 0 && machine_in_3d(m), view = m->hires && GAME.view->present_done;
    if (!pace && !view) return;
    /* the routine has put the frame on the screen at the instruction after
     * its call (near or far, read from the stack): hold the game there, and
     * tell the high-resolution view */
    uint32_t sp = ((uint32_t)c->s[SS] << 4) + CPU_W(c, SP);
    uint16_t ip = m->mem[sp] | m->mem[sp + 1] << 8, cs = m->mem[sp + 2] | m->mem[sp + 3] << 8;
    uint32_t near = ((uint32_t)c->s[CS] << 4) + ip, far = ((uint32_t)cs << 4) + ip;
    /* a direct call must lead here; an indirect one (call [mem]) is taken as is */
    int far_ok = far >= 5 && far < 0xA0000 && m->mem[far - 5] == 0x9A &&
        (m->mem[far - 4] | m->mem[far - 3] << 8) == c->ip && (m->mem[far - 2] | m->mem[far - 1] << 8) == c->s[CS];
    int near_ok = near >= 3 && m->mem[near - 3] == 0xE8 && (uint16_t)(ip + (m->mem[near - 2] | m->mem[near - 1] << 8)) == c->ip;
    if (far_ok) c->ret_lin = far;
    else if (near_ok) c->ret_lin = near;
    else if (far >= 4 && far < 0xA0000 && call_ind(m->mem, far, 3)) c->ret_lin = far;   /* call far [mem] */
    else if (near >= 4 && call_ind(m->mem, near, 2)) c->ret_lin = near;               /* call near [mem] */
    else { if (pace) pace_hold(m, c); return; } /* unknown caller: hold here */
    c->ret_sp = 0xFFFF;
}

static void on_present_done(void *host, CPU *c) {
    Machine *m = host;
    if (m->hires && GAME.view->present_done) GAME.view->present_done(m->hires, m, c);
    if (m->pace_fps > 0 && machine_in_3d(m)) pace_hold(m, c);
}

static void pace_hold(Machine *m, CPU *c) {
    double now = now_us(m), iv = 1e6 / m->pace_fps;
    if (m->pace_next_us < now - iv) { m->pace_next_us = now; m->pace_late++; } /* too far behind: no catching up */
    if (now < m->pace_next_us) {   /* early: hold the game after this instruction */
        m->pace_until = m->pace_next_us;
        m->pace_stall = 1; m->pace_lin = 0;
        c->stop = 1;
    }
    m->pace_next_us += iv;
}

/* The game waits for its next frame. Interrupts are still served (the
 * sound driver runs on the timer): the CPU runs the handler until it has
 * returned to where the game was held. */
static void pace_wait(Machine *m, double end) {
    CPU *c = &m->cpu;
    if (!m->pace_lin) { m->pace_lin = ((uint32_t)c->s[CS] << 4) + c->ip; m->pace_sp = CPU_W(c, SP); m->pace_waits++; }
    if (m->time_us >= m->pace_until) { m->pace_stall = 0; return; }
    if ((m->pic_irr & (uint8_t)~m->pic_imr) && (c->fl & F_IF)) {
        deliver_irq(m);
        m->slice_t0 = m->time_us; m->slice_ic0 = c->icount; m->in_slice = 1;
        m->slice_deadline = 1e300;
        for (int n = 0; n < 2000000 && !m->exited; n++) {
            if (((uint32_t)c->s[CS] << 4) + c->ip == m->pace_lin && CPU_W(c, SP) == m->pace_sp) break;
            if (c->halted) break;
            deliver_irq(m);
            cpu_run(c, 1);
        }
        m->time_us = now_us(m);
        m->in_slice = 0;
        if (c->halted) m->pace_stall = 0;
        return;
    }
    double next = end;
    if (m->pace_until < next) next = m->pace_until;
    if (m->next_irq0_us < next) next = m->next_irq0_us;
    if (m->kbq_head != m->kbq_tail && m->kb_next_us < next && m->kb_next_us > m->time_us) next = m->kb_next_us;
    m->time_us = next > m->time_us ? next : m->time_us + 1;
}

void machine_set_retrace(Machine *m, double hz, int idle) {
    m->retrace_hz = hz > 0 ? hz : 0;
    m->retrace_idle = idle;
}

void machine_set_frame_rate(Machine *m, double fps) {
    m->pace_fps = fps;
    m->pace_stall = 0;
    m->pace_next_us = 0;
}


static void on_data_write(void *host, CPU *c, uint32_t a) {
    Machine *m = host;
    if (m->hires && GAME.view->data_write) GAME.view->data_write(m->hires, m, c, a);
}

static void on_addr_hook(void *host, CPU *c, int k) {
    (void)c;
    GAME.addr_hook((Machine *)host, k);
}

static void on_breakpoint(void *host, CPU *c) {
    Machine *m = host;
    if (m->hires && GAME.view->breakpoint) GAME.view->breakpoint(m->hires, m, c);
}

int machine_has_hires(void) { return GAME.view != NULL; }

void machine_set_hires(Machine *m, int on) {
    if (!GAME.view) return;
    if (on && !m->hires) {
        m->hires = GAME.view->create();
        if (m->hires && GAME.view->scan) GAME.view->scan(m->hires, m, 0);
    } else if (!on && m->hires) {
        if (GAME.view->detach) GAME.view->detach(m->hires, m);
        GAME.view->destroy(m->hires);
        m->hires = NULL;
    }
}

void machine_set_hires_sources(Machine *m, int on) { m->hires_sources = on; }

int machine_render_hires(Machine *m, int n, uint32_t *out) {
    return m->hires && GAME.view->compose ? GAME.view->compose(m->hires, m, n, out) : 0;
}

const char *machine_hires_state(Machine *m) {
    return m->hires && GAME.view->state ? GAME.view->state(m->hires) : "";
}

void machine_hires_debug(Machine *m, FILE *out) {
    if (m->hires && GAME.view->debug) GAME.view->debug(m->hires, m, out);
}

int machine_in_3d(Machine *m) {
    if (m->cpu.watch_hits != m->frames_seen) { m->frames_seen = m->cpu.watch_hits; m->last_frame_us = m->time_us; }
    return m->frames_seen > 0 && m->time_us - m->last_frame_us < 500000.0;
}

int machine_throttle(Machine *m) {
    return GAME.throttle ? GAME.throttle(m) : -1;
}

/* ------------------------------------------------------------------ create */
static const uint8_t vga_default_16[16][3] = {
    {0,0,0},{0,0,42},{0,42,0},{0,42,42},{42,0,0},{42,0,42},{42,21,0},{42,42,42},
    {21,21,21},{21,21,63},{21,63,21},{21,63,63},{63,21,21},{63,21,63},{63,63,21},{63,63,63}};

void vga_set_mode(Machine *m, int mode, int clear) {
    m->vmode = mode & 0x7F;
    m->cga_color = (m->vmode == 4 || m->vmode == 5) ? 0x30 : 0;
    m->cga_mode = 0;
    if (clear && m->vmode < 7) memset(m->mem + 0xB8000, 0, 0x4000);
    memset(m->seq, 0, sizeof m->seq);
    memset(m->gc, 0, sizeof m->gc);
    m->seq[2] = 0x0F;
    m->seq[4] = (m->vmode == 0x13) ? 0x0E : 0x06;
    m->gc[5] = (m->vmode == 0x13) ? 0x40 : 0x00;
    m->gc[6] = 0x05;
    m->gc[7] = 0x0F;
    m->gc[8] = 0xFF;
    memset(m->crtc, 0, sizeof m->crtc);
    m->crtc[0x13] = 0x28;
    m->crtc[0x09] = (m->vmode == 0x13 || m->vmode == 0x0D) ? 0x41 : 0x4F;
    m->crtc[0x14] = 0x40; m->crtc[0x17] = 0xA3;
    for (int i = 0; i < 16; i++) m->attr[i] = (uint8_t)(i < 8 ? i : i + 0x30);
    if (m->vmode == 0x0D || m->vmode == 0x0E) for (int i = 0; i < 16; i++) m->attr[i] = (uint8_t)(i < 8 ? i : i + 8);
    m->attr[0x10] = (m->vmode == 0x13) ? 0x41 : 0x01;
    m->dac_mask = 0xFF;
    /* default palette */
    for (int i = 0; i < 16; i++) vga_set_dac(m, i, vga_default_16[i][0], vga_default_16[i][1], vga_default_16[i][2]);
    if (m->vmode == 0x0D || m->vmode == 0x0E || m->vmode == 0x10 || m->vmode == 0x12 || m->vmode < 4)
        for (int i = 0; i < 16; i++) { int j = i < 8 ? i : i + 8; (void)j; }
    for (int i = 16; i < 32; i++) { uint8_t g = (uint8_t)((i - 16) * 63 / 15); vga_set_dac(m, i, g, g, g); }
    for (int i = 32; i < 256; i++) {
        int k = (i - 32) % 24, grp = (i - 32) / 24;
        double hue = k / 24.0 * 6.0;
        double rr = fabs(fmod(hue + 0.0, 6.0) - 3.0) - 1.0, gg = 2.0 - fabs(fmod(hue + 4.0, 6.0) - 2.0), bb = 2.0 - fabs(fmod(hue + 2.0, 6.0) - 2.0);
        (void)gg; (void)bb;
        double r = fmin(fmax(rr, 0), 1), g = fmin(fmax(2.0 - fabs(fmod(hue, 6.0) - 2.0), 0), 1), b = fmin(fmax(2.0 - fabs(fmod(hue, 6.0) - 4.0), 0), 1);
        double inten = grp < 3 ? 1.0 : (grp < 6 ? 0.45 : 0.25), sat = (grp % 3 == 0) ? 1.0 : (grp % 3 == 1 ? 0.5 : 0.25);
        if (i >= 248) { vga_set_dac(m, i, 0, 0, 0); continue; }
        vga_set_dac(m, i, (uint8_t)(63 * inten * (1 - sat + sat * r)), (uint8_t)(63 * inten * (1 - sat + sat * g)), (uint8_t)(63 * inten * (1 - sat + sat * b)));
    }
    if (m->vmode == 0x0D || m->vmode == 0x0E) {
        /* 200-line EGA modes: as the VGA BIOS, DAC 0-63 hold the 16 CGA colours,
         * bit 4 of the attribute value being the intensity (attr 0-7, 10h-17h) */
        for (int i = 0; i < 64; i++) {
            const uint8_t *c = vga_default_16[(i & 7) | ((i & 0x10) ? 8 : 0)];
            vga_set_dac(m, i, c[0], c[1], c[2]);
        }
    }
    if (m->vmode == 0x10 || m->vmode == 0x12 || m->vmode < 4) {
        /* 16-colour modes map attribute values straight into DAC 0-63 (EGA style) */
        for (int i = 0; i < 64; i++) {
            int r = ((i >> 2) & 1) * 42 + ((i >> 5) & 1) * 21, g = ((i >> 1) & 1) * 42 + ((i >> 4) & 1) * 21, b = (i & 1) * 42 + ((i >> 3) & 1) * 21;
            vga_set_dac(m, i, (uint8_t)r, (uint8_t)g, (uint8_t)b);
        }
        for (int i = 0; i < 16; i++) m->attr[i] = (uint8_t)(i < 8 ? (i == 6 ? 0x14 : i) : i + 0x30);
    }
    if (clear) {
        if (m->vmode == 0x13 || m->vmode >= 0x0D) { memset(m->mem + 0xA0000, 0, 0x10000); memset(m->vram, 0, 4 * 65536); }
        else if (m->vmode >= 4 && m->vmode <= 6) memset(m->mem + 0xB8000, 0, 0x4000); /* CGA graphics: black */
        else for (int i = 0; i < 80 * 25; i++) { m->mem[0xB8000 + i * 2] = ' '; m->mem[0xB8000 + i * 2 + 1] = 7; }
    }
    m->planar = -1;
    vga_update_mapping(m);
    m->mem[0x449] = (uint8_t)m->vmode;
    machine_logf(m, 1, "set video mode %02X\n", mode);
}

double machine_clock(Machine *m) { return m->clock_base + now_us(m) / 1e6; }

Machine *machine_create(const char *gamedir, const char *exe, const char *args) {
    Machine *m = calloc(1, sizeof *m);
    m->clock_base = (double)time(NULL);
    m->hires_hold = 1;
    if (getenv("LWAC_CLOCK")) m->clock_base = atof(getenv("LWAC_CLOCK"));
    m->mem = calloc(1, MEM_SIZE);
    m->vram = calloc(4, 65536);
    snprintf(m->gamedir, sizeof m->gamedir, "%s", gamedir);
    m->log = stderr;
    m->log_level = 0;
    m->ips = m->ips_run = 20.0;
    m->pace_boost = 3.0;
    m->audio_rate = 0;
    m->cpu.mem = m->mem;
    m->cpu.host = m;
    m->cpu.in8 = port_in;
    m->cpu.out8 = port_out;
    m->cpu.vga_rd = vga_rd;
    m->cpu.vga_wr = vga_wr;
    cpu_reset(&m->cpu);
#ifndef CORE_CPU386
    m->cpu.model = GAME.cpu_model;
#endif
    m->cpu.watch_hook = on_present;
    m->cpu.bp_hook = on_breakpoint;
    m->cpu.ret_hook = on_present_done;
    m->cpu.sh_hook = on_data_write;
    if (GAME.addr_hook) m->cpu.addr_hook = on_addr_hook;
    m->pic_imr = 0xB8; /* timer, keyboard, cascade, mouse unmasked */
    m->pit_rw[0] = 3; m->pit_mode[0] = 3;
    m->next_irq0_us = pit_period_us(m, 0);
    m->joy_axis[2] = m->joy_axis[3] = -2.0f; /* second stick absent */
    m->joy_autocal = GAME.joy_autocal;
    m->typ_rate_hz = 30.0;
    m->typ_delay_us = 250000.0;
    m->mouse_present = 1;
    m->mouse_maxx = 639; m->mouse_maxy = 199;
    m->mouse_x = 320; m->mouse_y = 100;
    OPL3_Reset(&m->opl, 44100);
    sn_reset(m);
    hle_init(m);
    vga_set_mode(m, 3, 1);
    if (GAME.dos_setup) GAME.dos_setup(m);
    if (hle_load_program(m, exe, args) != 0) {
        machine_destroy(m);
        return NULL;
    }
    return m;
}

/* Speaker sounds on AdLib (speaker=adlib), FM channel 9. The PIT channel 2
 * count is followed while the speaker is on, without a new attack per
 * change. Battlehawks plays its sounds from a small sequencer: each sound
 * starts with count 0 and pauses with count 1. Two kinds:
 * - tones: the engine (about 33 Hz, smooth vibrato), beeps. FM with
 *   feedback 4 and a strong modulator below 80 Hz (most energy at
 *   100-500 Hz, 6 dB(A) above the speaker square wave); from 80 Hz up a
 *   modulator 18 dB weaker, or beeps get shrill.
 * - noise: gunfire and explosions jump to a random count every tick
 *   (130-320 Hz for guns, 18 Hz-18 kHz for explosions). As FM every jump
 *   was a new, bright little tone: guns quacked, explosions whistled. A
 *   sound with a jump of more than 12% among its first changes is noise for
 *   the rest of it, and plays as the speaker square wave through a 1.2 kHz
 *   low-pass: the original rasp and rumble, without the shrill top.
 * The kind is decided at the second count of a sound (4 ms later). */
static void spk_key_off(Machine *m) {
    if (m->spk_opl_on) { OPL3_WriteReg(&m->opl, 0xB8, (uint8_t)((m->spk_opl_fb >> 8) & 0x1F)); m->spk_opl_on = 0; }
}

static void spk_to_opl(Machine *m, int pit) {
    if (m->spk_mode != 1 || m->audio_rate <= 0) return;
    if (GAME.speaker_to_opl) { GAME.speaker_to_opl(m, pit); return; }
    if (!m->spk_opl_ready) {
        static const uint8_t regs[][2] = {
            {0x32, 0x21}, {0x72, 0xF0}, {0x92, 0x0F}, {0xF2, 0x00}, /* operator 1: sustain, mult 1 */
            {0x35, 0x21}, {0x75, 0xF0}, {0x95, 0x0F}, {0xF5, 0x00}, /* operator 2 */
            {0xC8, 0x08},                           /* feedback 4, FM */
        };
        for (size_t i = 0; i < sizeof regs / sizeof regs[0]; i++) OPL3_WriteReg(&m->opl, regs[i][0], regs[i][1]);
        m->spk_opl_ready = 1; m->spk_opl_on = 0; m->spk_opl_fb = -1; m->spk_opl_band = -1; m->spk_opl_tb = -1;
        m->spk_opl_wait = 0; m->spk_opl_count = 0; m->spk_opl_jumps = 0; m->spk_noise = 0;
    }
    unsigned cnt = m->pit_reload[2];
    if (cnt == 0) {                    /* a new sound starts */
        spk_key_off(m);
        m->spk_opl_band = -1; m->spk_opl_wait = 0; m->spk_opl_count = 0; m->spk_opl_jumps = 0; m->spk_noise = 0;
        return;
    }
    if (cnt == 1 || !m->spk_on) { spk_key_off(m); return; }
    if (pit) {
        if (m->spk_opl_count > 1)
            m->spk_opl_jumps = (m->spk_opl_jumps << 1 | (fabs(log((double)cnt / m->spk_opl_count)) > 0.12)) & 15;
        m->spk_opl_count = cnt;
    }
    if (m->spk_opl_band < 0) {         /* first count of a sound: wait for the next */
        if (!m->spk_opl_wait) { m->spk_opl_wait = 1; return; }
        if (!pit) return;
    }
    double f = PIT_HZ / cnt;
    int band = m->spk_opl_jumps || m->spk_opl_band == 2 ? 2 : f >= 80.0;
    m->spk_opl_band = band;
    m->spk_noise = band == 2;
    if (band == 2 || f < 20.0 || f > 6000.0) { spk_key_off(m); return; }
    if (band != m->spk_opl_tb) {
        OPL3_WriteReg(&m->opl, 0x52, band ? 0x18 : 0x08); /* modulator level (0 = strongest, 0.75 dB per step) */
        OPL3_WriteReg(&m->opl, 0x55, 0x00);               /* carrier at full level */
        m->spk_opl_tb = band;
    }
    int block = 0;
    double fn = f * 1048576.0 / 49716.0;      /* F-number at block 0 */
    while (fn >= 1023.5 && block < 7) { fn /= 2; block++; }
    int fnum = (int)(fn + 0.5); if (fnum > 1023) fnum = 1023; if (fnum < 1) fnum = 1;
    int fb = block << 10 | fnum;
    if (fb == m->spk_opl_fb && m->spk_opl_on) return;
    OPL3_WriteReg(&m->opl, 0xA8, (uint8_t)(fnum & 0xFF));
    OPL3_WriteReg(&m->opl, 0xB8, (uint8_t)(0x20 | block << 2 | fnum >> 8));
    m->spk_opl_fb = fb; m->spk_opl_on = 1;
}

void machine_set_speaker_mode(Machine *m, int mode) {
    opl_sync(m);
    if (m->spk_opl_on) { OPL3_WriteReg(&m->opl, 0xB8, 0); m->spk_opl_on = 0; }
    m->spk_mode = mode;
    m->spk_noise = 0;
    spk_to_opl(m, 0);
}

void machine_set_audio_rate(Machine *m, int rate) {
    m->audio_rate = rate;
    m->spk_opl_ready = 0;
    OPL3_Reset(&m->opl, (uint32_t)rate);
    m->audio_gen_pos = m->time_us * rate / 1e6;
}

void machine_destroy(Machine *m) {
    if (!m) return;
    hle_destroy(m);
    if (m->hires) GAME.view->destroy(m->hires);
    free(m->vram);
    free(m->mem);
    free(m);
}
