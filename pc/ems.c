/* ZWZ.DOS.Enhanced.Core - expanded memory (LIM EMS 4.0) on the host, from
 * BloodNet Enhanced. Switched on with machine_enable_ems. The four 16K
 * windows of the page frame at E000h point straight into the expanded
 * memory (CPU.ems_win, see cpu86.c and cpu386.c), as on real hardware. GPL-3.0-or-later. */
#include "machine.h"
#include "hle.h"
#include <stdlib.h>
#include <string.h>

#define PAGE 16384u
#define CPU_W_SET(c, r, v) (CPU_W(c, r) = (uint16_t)(v))
#define CPU_BL_SET(c, r, v) (CPU_BL(c, r) = (uint8_t)(v))
#define CPU_BH_SET(c, r, v) (CPU_BH(c, r) = (uint8_t)(v))
#define FRAME_LIN ((uint32_t)EMS_FRAME << 4)

void ems_init(Machine *m) {
    for (int i = 0; i < EMS_PAGES; i++) m->ems_owner[i] = -1;
    for (int p = 0; p < 4; p++) m->ems_map[p] = -1;
    m->ems_handle_used[0] = 1;   /* handle 0: the operating system's, 0 pages */
}

static int free_pages(Machine *m) {
    int n = 0;
    for (int i = 0; i < EMS_PAGES; i++) if (m->ems_owner[i] < 0) n++;
    return n;
}

static void map_page(Machine *m, int p, int phys) {
    m->ems_map[p] = phys;
    m->cpu.ems_win[p] = phys >= 0 ? m->ems + (size_t)phys * PAGE : NULL;
}

static int handle_ok(Machine *m, int h) { return h >= 0 && h < EMS_HANDLES && m->ems_handle_used[h]; }

static int realloc_handle(Machine *m, int h, int pages) {
    int old = m->ems_handle_pages[h];
    if (pages > old) {
        if (pages - old > free_pages(m)) return 0x88;
        m->ems_handle_map[h] = realloc(m->ems_handle_map[h], (size_t)(pages ? pages : 1) * sizeof(int));
        int k = old;
        for (int i = 0; i < EMS_PAGES && k < pages; i++)
            if (m->ems_owner[i] < 0) { m->ems_owner[i] = h; memset(m->ems + (size_t)i * PAGE, 0, PAGE); m->ems_handle_map[h][k++] = i; }
    } else {
        for (int k = pages; k < old; k++) {
            int phys = m->ems_handle_map[h][k];
            m->ems_owner[phys] = -1;
            for (int p = 0; p < 4; p++) if (m->ems_map[p] == phys) map_page(m, p, -1);
        }
    }
    m->ems_handle_pages[h] = pages;
    return 0;
}

/* a byte pointer into a handle's memory */
static uint8_t *ems_ptr(Machine *m, int h, int lpage, uint32_t off) {
    return m->ems + (size_t)m->ems_handle_map[h][lpage] * PAGE + off;
}

void ems_int67(Machine *m) {
    CPU *c = &m->cpu;
    uint8_t ah = CPU_BH(c, AX), al = CPU_BL(c, AX);
    uint16_t dx = CPU_W(c, DX), bx = CPU_W(c, BX);
    uint8_t status = 0;
    machine_logf(m, 2, "int67 AX=%04X BX=%04X DX=%04X\n", CPU_W(c, AX), bx, dx);
    switch (ah) {
    case 0x40: break;
    case 0x41: CPU_W_SET(c, BX, EMS_FRAME); break;
    case 0x42: CPU_W_SET(c, BX, (uint16_t)free_pages(m)); CPU_W_SET(c, DX, EMS_PAGES); break;
    case 0x43: case 0x5A: {
        if (ah == 0x5A && al > 1) { status = 0x8F; break; }
        if (bx > free_pages(m)) { status = bx > EMS_PAGES ? 0x87 : 0x88; break; }
        if (ah == 0x43 && bx == 0) { status = 0x89; break; }
        int h = -1;
        for (int i = 1; i < EMS_HANDLES; i++) if (!m->ems_handle_used[i]) { h = i; break; }
        if (h < 0) { status = 0x85; break; }
        m->ems_handle_used[h] = 1; m->ems_handle_pages[h] = 0; m->ems_handle_map[h] = NULL;
        memset(m->ems_handle_name[h], 0, 8);
        realloc_handle(m, h, bx);
        CPU_W_SET(c, DX, (uint16_t)h);
        machine_logf(m, 1, "EMS allocate %u pages -> handle %d\n", bx, h);
        break;
    }
    case 0x44: {
        if (!handle_ok(m, dx)) { status = 0x83; break; }
        if (al > 3) { status = 0x8B; break; }
        if (bx == 0xFFFF) { map_page(m, al, -1); break; }
        if (bx >= m->ems_handle_pages[dx]) { status = 0x8A; break; }
        map_page(m, al, m->ems_handle_map[dx][bx]);
        break;
    }
    case 0x45:
        if (!handle_ok(m, dx)) { status = 0x83; break; }
        machine_logf(m, 1, "EMS free handle %d\n", dx);
        realloc_handle(m, dx, 0);
        if (dx) { m->ems_handle_used[dx] = 0; free(m->ems_handle_map[dx]); m->ems_handle_map[dx] = NULL; }
        break;
    case 0x46: CPU_BL_SET(c, AX, 0x40); break;
    case 0x47:
        if (!handle_ok(m, dx)) { status = 0x83; break; }
        memcpy(m->ems_saved[dx], m->ems_map, sizeof m->ems_map); m->ems_saved_valid[dx] = 1;
        break;
    case 0x48:
        if (!handle_ok(m, dx)) { status = 0x83; break; }
        if (!m->ems_saved_valid[dx]) { status = 0x8E; break; }
        for (int p = 0; p < 4; p++) map_page(m, p, m->ems_saved[dx][p]);
        m->ems_saved_valid[dx] = 0;
        break;
    case 0x4B: { int n = 0; for (int i = 0; i < EMS_HANDLES; i++) n += m->ems_handle_used[i]; CPU_W_SET(c, BX, (uint16_t)n); break; }
    case 0x4C: if (!handle_ok(m, dx)) { status = 0x83; break; } CPU_W_SET(c, BX, (uint16_t)m->ems_handle_pages[dx]); break;
    case 0x4D: {
        int n = 0;
        for (int i = 0; i < EMS_HANDLES; i++) if (m->ems_handle_used[i]) {
            uint32_t a = cpu_lin(c, c->s[ES], (uint16_t)(CPU_W(c, DI) + n * 4));
            mem_ww(c, a, (uint16_t)i); mem_ww(c, a + 2, (uint16_t)m->ems_handle_pages[i]); n++;
        }
        CPU_W_SET(c, BX, (uint16_t)n);
        break;
    }
    case 0x4E: { /* get / set page map: 4 entries of int */
        uint16_t si = CPU_W(c, SI), di = CPU_W(c, DI);
        if (al == 0 || al == 2) for (int p = 0; p < 4; p++) mem_ww(c, cpu_lin(c, c->s[ES], (uint16_t)(di + p * 2)), (uint16_t)m->ems_map[p]);
        if (al == 1 || al == 2) for (int p = 0; p < 4; p++) map_page(m, p, (int16_t)mem_rw(c, cpu_lin(c, c->s[DS], (uint16_t)(si + p * 2))));
        if (al == 3) CPU_BL_SET(c, AX, 8);
        if (al > 3) status = 0x8F;
        break;
    }
    case 0x4F: { /* partial page map */
        if (al == 2) { CPU_BL_SET(c, AX, (uint8_t)(2 + CPU_W(c, BX) * 4)); break; }
        uint16_t si = CPU_W(c, SI), di = CPU_W(c, DI);
        if (al == 0) {
            uint16_t n = mem_rw(c, cpu_lin(c, c->s[DS], si));
            mem_ww(c, cpu_lin(c, c->s[ES], di), n);
            for (int i = 0; i < n && i < 4; i++) {
                uint16_t seg = mem_rw(c, cpu_lin(c, c->s[DS], (uint16_t)(si + 2 + i * 2)));
                int p = (seg - EMS_FRAME) / 0x400;
                mem_ww(c, cpu_lin(c, c->s[ES], (uint16_t)(di + 2 + i * 4)), seg);
                mem_ww(c, cpu_lin(c, c->s[ES], (uint16_t)(di + 4 + i * 4)), (uint16_t)(p >= 0 && p < 4 ? m->ems_map[p] : -1));
            }
        } else if (al == 1) {
            uint16_t n = mem_rw(c, cpu_lin(c, c->s[DS], si));
            for (int i = 0; i < n && i < 4; i++) {
                uint16_t seg = mem_rw(c, cpu_lin(c, c->s[DS], (uint16_t)(si + 2 + i * 4)));
                int phys = (int16_t)mem_rw(c, cpu_lin(c, c->s[DS], (uint16_t)(si + 4 + i * 4)));
                int p = (seg - EMS_FRAME) / 0x400;
                if (p >= 0 && p < 4) map_page(m, p, phys);
            }
        } else status = 0x8F;
        break;
    }
    case 0x50: { /* map multiple: AL 0 = by page number, 1 = by segment */
        if (!handle_ok(m, dx)) { status = 0x83; break; }
        uint16_t si = CPU_W(c, SI);
        for (int i = 0; i < CPU_W(c, CX); i++) {
            uint16_t lp = mem_rw(c, cpu_lin(c, c->s[DS], (uint16_t)(si + i * 4)));
            uint16_t pp = mem_rw(c, cpu_lin(c, c->s[DS], (uint16_t)(si + i * 4 + 2)));
            int p = al ? (pp - EMS_FRAME) / 0x400 : pp;
            if (p < 0 || p > 3) { status = 0x8B; break; }
            if (lp == 0xFFFF) map_page(m, p, -1);
            else if (lp >= m->ems_handle_pages[dx]) { status = 0x8A; break; }
            else map_page(m, p, m->ems_handle_map[dx][lp]);
        }
        break;
    }
    case 0x51:
        if (!handle_ok(m, dx)) { status = 0x83; break; }
        status = (uint8_t)realloc_handle(m, dx, bx);
        CPU_W_SET(c, BX, (uint16_t)m->ems_handle_pages[dx]);
        break;
    case 0x52: if (al == 0) CPU_BL_SET(c, AX, 0); else if (al == 2) CPU_BL_SET(c, AX, 0); break;
    case 0x53:
        if (!handle_ok(m, dx)) { status = 0x83; break; }
        if (al == 0) for (int i = 0; i < 8; i++) mem_wb(c, cpu_lin(c, c->s[ES], (uint16_t)(CPU_W(c, DI) + i)), (uint8_t)m->ems_handle_name[dx][i]);
        else if (al == 1) for (int i = 0; i < 8; i++) m->ems_handle_name[dx][i] = (char)mem_rb(c, cpu_lin(c, c->s[DS], (uint16_t)(CPU_W(c, SI) + i)));
        else status = 0x8F;
        break;
    case 0x54:
        if (al == 2) { int n = 0; for (int i = 0; i < EMS_HANDLES; i++) n += m->ems_handle_used[i]; CPU_W_SET(c, BX, EMS_HANDLES); (void)n; }
        else if (al == 1) {
            char nm[8]; for (int i = 0; i < 8; i++) nm[i] = (char)mem_rb(c, cpu_lin(c, c->s[DS], (uint16_t)(CPU_W(c, SI) + i)));
            status = 0xA0;
            for (int h = 0; h < EMS_HANDLES; h++) if (m->ems_handle_used[h] && !memcmp(m->ems_handle_name[h], nm, 8)) { CPU_W_SET(c, DX, (uint16_t)h); status = 0; break; }
        } else status = 0x8F;
        break;
    case 0x57: { /* move / exchange memory region */
        uint16_t si = CPU_W(c, SI), ds = c->s[DS];
        uint32_t len = (uint32_t)mem_rw(c, cpu_lin(c, ds, si)) | ((uint32_t)mem_rw(c, cpu_lin(c, ds, (uint16_t)(si + 2))) << 16);
        int st = mem_rb(c, cpu_lin(c, ds, (uint16_t)(si + 4)));
        uint16_t sh = mem_rw(c, cpu_lin(c, ds, (uint16_t)(si + 5))), so = mem_rw(c, cpu_lin(c, ds, (uint16_t)(si + 7))), ss = mem_rw(c, cpu_lin(c, ds, (uint16_t)(si + 9)));
        int dt = mem_rb(c, cpu_lin(c, ds, (uint16_t)(si + 11)));
        uint16_t dh = mem_rw(c, cpu_lin(c, ds, (uint16_t)(si + 12))), dof = mem_rw(c, cpu_lin(c, ds, (uint16_t)(si + 14))), dsg = mem_rw(c, cpu_lin(c, ds, (uint16_t)(si + 16)));
        if (len > 0x100000) { status = 0x96; break; }
        if ((st && !handle_ok(m, sh)) || (dt && !handle_ok(m, dh))) { status = 0x83; break; }
        for (uint32_t i = 0; i < len; i++) {
            uint8_t *sp, *dp;
            if (st) { uint32_t o = so + i; int lp = ss + (int)(o / PAGE); if (lp >= m->ems_handle_pages[sh]) { status = 0x93; break; } sp = ems_ptr(m, sh, lp, o % PAGE); }
            else { uint32_t a = (((uint32_t)ss << 4) + so + i) & 0xFFFFF; sp = (a >= FRAME_LIN && a < FRAME_LIN + 0x10000 && m->cpu.ems_win[(a >> 14) & 3]) ? m->cpu.ems_win[(a >> 14) & 3] + (a & 0x3FFF) : m->mem + a; }
            if (dt) { uint32_t o = dof + i; int lp = dsg + (int)(o / PAGE); if (lp >= m->ems_handle_pages[dh]) { status = 0x93; break; } dp = ems_ptr(m, dh, lp, o % PAGE); }
            else { uint32_t a = (((uint32_t)dsg << 4) + dof + i) & 0xFFFFF; dp = (a >= FRAME_LIN && a < FRAME_LIN + 0x10000 && m->cpu.ems_win[(a >> 14) & 3]) ? m->cpu.ems_win[(a >> 14) & 3] + (a & 0x3FFF) : m->mem + a; }
            if (al == 0) *dp = *sp;
            else { uint8_t t = *dp; *dp = *sp; *sp = t; }
        }
        break;
    }
    case 0x58:
        if (al == 0) {
            for (int p = 0; p < 4; p++) {
                uint32_t a = cpu_lin(c, c->s[ES], (uint16_t)(CPU_W(c, DI) + p * 4));
                mem_ww(c, a, (uint16_t)(EMS_FRAME + p * 0x400)); mem_ww(c, a + 2, (uint16_t)p);
            }
            CPU_W_SET(c, CX, 4);
        } else if (al == 1) CPU_W_SET(c, CX, 4);
        else status = 0x8F;
        break;
    case 0x59:
        if (al == 1) { CPU_W_SET(c, BX, (uint16_t)free_pages(m)); CPU_W_SET(c, DX, EMS_PAGES); }
        else status = 0xA4;
        break;
    case 0x5B: status = 0xA4; break;
    case 0x5D: status = 0xA4; break;
    default:
        machine_logf(m, 0, "int67 AH=%02X unhandled\n", ah);
        status = 0x84;
        break;
    }
    CPU_BH_SET(c, AX, status);
    if (status) machine_logf(m, 1, "int67 AH=%02X -> error %02X\n", ah, status);
}
