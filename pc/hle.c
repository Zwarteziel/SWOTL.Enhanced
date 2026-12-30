/* ZWZ.DOS.Enhanced.Core - BIOS and DOS services implemented on the host:
 * BIOS, DOS with drives, EXEC and resident programs, the mouse driver (with
 * event handlers), MSCDEX for a CD image and the EMS manager (ems.c).
 * DOS drives, EXEC and MSCDEX come from Shadow Sorcerer and BloodNet
 * Enhanced. GPL-3.0-or-later. */
#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L
#include "hle.h"
#include "game.h"
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <time.h>
#include <dirent.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#include <io.h>
#define mkdir_host(p) _mkdir(p)
#define strcasecmp _stricmp
#else
#include <unistd.h>
#include <strings.h>
#define mkdir_host(p) mkdir(p, 0755)
#endif

#define STUB_TICK  0x0400
#define STUB_KBD   0x0410
#define STUB_EOI   0x0420
#define STUB_IRET  0x0430
#define STUB_MOUSE 0x0500   /* mouse event handler caller (vector 74h) */
#define MOUSE_PTR  0x0540   /* far pointer to the game's handler */
#define FONT_OFF   0xFA6E

/* First memory block (GameInfo.mcb_first). The environment takes 0x20
 * paragraphs (GameInfo.env_paras), so with 0x019F the program PSP lands at
 * 0x01C1 and the load segment at 0x01D1. The load segment ends up in the
 * overlay fixups of the Lucasfilm games. Some copies of SWOTL have a
 * modified NOTCAMP.OVL whose start-up code only behaves correctly at certain
 * load segments: with the old value 0x0132 the "CHOOSE A SIDE" screen was
 * skipped and the menu text showed stray '_' marks. At 0x01D1 these copies
 * work as in DOSBox; unmodified copies work at any load segment. */
#define MCB_FIRST_DEFAULT 0x019F
#define MCB_FIRST (GAME.mcb_first ? GAME.mcb_first : MCB_FIRST_DEFAULT)
#define MEM_TOP   0xA000

/* ----------------------------------------------------------- helpers */
/* reads see the EMS page frame windows; nothing else is redirected (no VGA latches) */
static inline uint8_t rd8(Machine *m, uint16_t s, uint16_t o) {
    uint32_t a = cpu_lin(&m->cpu, s, o);
    if (a >= 0xE0000 && a < 0xF0000 && m->cpu.ems_win[(a >> 14) & 3]) return m->cpu.ems_win[(a >> 14) & 3][a & 0x3FFF];
    return m->mem[a];
}
static inline uint16_t rd16(Machine *m, uint16_t s, uint16_t o) { return (uint16_t)(rd8(m, s, o) | (rd8(m, s, (uint16_t)(o + 1)) << 8)); }
static inline void wr8(Machine *m, uint16_t s, uint16_t o, uint8_t v) { mem_wb(&m->cpu, cpu_lin(&m->cpu, s, o), v); }
static inline void wr16(Machine *m, uint16_t s, uint16_t o, uint16_t v) { wr8(m, s, o, (uint8_t)v); wr8(m, s, (uint16_t)(o + 1), (uint8_t)(v >> 8)); }
static void rom_w16(Machine *m, uint32_t lin, uint16_t v) { m->mem[lin] = (uint8_t)v; m->mem[lin + 1] = (uint8_t)(v >> 8); }

#define R(x) CPU_W(c, x)
#define AL  CPU_BL(c, AX)
#define AHr CPU_BH(c, AX)
#define BLr CPU_BL(c, BX)
#define BHr CPU_BH(c, BX)
#define CLr CPU_BL(c, CX)
#define CHr CPU_BH(c, CX)
#define DLr CPU_BL(c, DX)
#define DHr CPU_BH(c, DX)
static inline void setAL(CPU *c, uint8_t v) { CPU_BL(c, AX) = v; }
static inline void setAH(CPU *c, uint8_t v) { CPU_BH(c, AX) = v; }
static inline void setBL(CPU *c, uint8_t v) { CPU_BL(c, BX) = v; }
static inline void setBH(CPU *c, uint8_t v) { CPU_BH(c, BX) = v; }
static inline void setCL(CPU *c, uint8_t v) { CPU_BL(c, CX) = v; }
static inline void setCH(CPU *c, uint8_t v) { CPU_BH(c, CX) = v; }
static inline void setDL(CPU *c, uint8_t v) { CPU_BL(c, DX) = v; }
static inline void setDH(CPU *c, uint8_t v) { CPU_BH(c, DX) = v; }

/* flags saved on the stack by INT: SS:SP -> IP, CS, FLAGS */
static void stack_flag(Machine *m, uint16_t flag, int on) {
    CPU *c = &m->cpu;
    uint16_t f = rd16(m, c->s[SS], (uint16_t)(CPU_W(c, SP) + 4));
    f = on ? (f | flag) : (f & (uint16_t)~flag);
    wr16(m, c->s[SS], (uint16_t)(CPU_W(c, SP) + 4), f);
}
static void set_cf(Machine *m, int on) { stack_flag(m, F_CF, on); }
static void dos_error(Machine *m, uint16_t err) { CPU_W(&m->cpu, AX) = err; m->last_error = err; set_cf(m, 1); }
/* re-execute the trap later (blocking call); enable interrupts like the BIOS would */
static void block_retry(Machine *m) {
    CPU *c = &m->cpu;
    c->ip -= 2;
    c->fl |= F_IF;
    c->halted = 1;
}

static void read_asciiz(Machine *m, uint16_t s, uint16_t o, char *out, size_t n) {
    size_t i = 0;
    for (; i + 1 < n; i++) {
        char ch = (char)rd8(m, s, (uint16_t)(o + i));
        if (!ch) break;
        out[i] = ch;
    }
    out[i] = 0;
}

/* ----------------------------------------------------------- paths and drives */
static int match_part(const char *p, const char *n, int len) {
    int pi = 0, ni = 0;
    for (int k = 0; k < len; k++) {
        char pc = p[pi], nc = n[ni];
        if (pc == '*') return 1;
        if (!pc) return nc == 0;
        if (pc == '?') { pi++; if (nc) ni++; continue; }
        if (toupper((unsigned char)pc) != toupper((unsigned char)nc)) return 0;
        pi++; ni++;
    }
    return n[ni] == 0;
}
static int dos_match(const char *pat, const char *name) {
    char pn[16], pe[8], nn[64], ne[64];
    const char *d = strchr(pat, '.');
    if (d) { snprintf(pn, sizeof pn, "%.*s", (int)(d - pat), pat); snprintf(pe, sizeof pe, "%s", d + 1); }
    else { snprintf(pn, sizeof pn, "%s", pat); pe[0] = 0; }
    const char *e = strrchr(name, '.');
    if (e && e != name) { snprintf(nn, sizeof nn, "%.*s", (int)(e - name), name); snprintf(ne, sizeof ne, "%s", e + 1); }
    else { snprintf(nn, sizeof nn, "%s", name); ne[0] = 0; }
    if (strlen(nn) > 8 || strlen(ne) > 3) return 0;
    if (!d && !strcmp(pn, "*")) return 1;
    return match_part(pn, nn, 8) && match_part(pe, ne, 3);
}

static int drive_ok(Machine *m, int d) { return d == 2 || (d == m->cd_drive && m->have_iso); }

/* DOS path -> drive and canonical path (upper case, '\\' separated, no
 * leading '\\'). Returns 0, or a DOS error code. */
static int dos_canon(Machine *m, const char *in, int *drive, char *out, size_t n) {
    int d = m->cur_drive;
    const char *p = in;
    while (*p == ' ') p++;
    if (p[0] && p[1] == ':') {
        if (!isalpha((unsigned char)p[0])) return 15;
        d = toupper((unsigned char)p[0]) - 'A'; p += 2;
    }
    if (!drive_ok(m, d)) return 15;
    char tmp[300];
    if (*p == '\\' || *p == '/') snprintf(tmp, sizeof tmp, "%s", p + 1);
    else if (m->cwd[d][0]) snprintf(tmp, sizeof tmp, "%s\\%s", m->cwd[d], p);
    else snprintf(tmp, sizeof tmp, "%s", p);
    char comps[16][64]; int nc = 0;
    char *tok = tmp;
    for (;;) {
        char *q = tok;
        while (*q && *q != '\\' && *q != '/') q++;
        char save = *q; *q = 0;
        if (*tok && strcmp(tok, ".")) {
            if (!strcmp(tok, "..")) { if (nc) nc--; }
            else if (nc < 16) {
                int k = 0;
                for (const char *s = tok; *s && k < 63; s++) if (*s != ' ') comps[nc][k++] = (char)toupper((unsigned char)*s);
                comps[nc][k] = 0;
                if (k) nc++;
            }
        }
        if (!save) break;
        tok = q + 1;
    }
    out[0] = 0;
    for (int i = 0; i < nc; i++) {
        size_t l = strlen(out);
        snprintf(out + l, n - l, "%s%s", i ? "\\" : "", comps[i]);
    }
    *drive = d;
    return 0;
}

/* canonical path under a host folder -> host path; components are matched
 * without regard to case. *exists = the last component exists. -1 = a
 * folder on the way is missing (mk: make the missing folders). */
static int dos_host_path_in(const char *base, const char *canon, char *out, size_t outsz, int *exists, int mk) {
    snprintf(out, outsz, "%s", base);
    if (exists) *exists = 1;
    const char *p = canon;
    while (*p) {
        char comp[64]; int k = 0;
        while (*p && *p != '\\' && k < 63) comp[k++] = *p++;
        comp[k] = 0;
        int last = !*p;
        if (*p == '\\') p++;
        char found[256] = "";
        DIR *dir = opendir(out);
        if (dir) {
            struct dirent *de;
            while ((de = readdir(dir))) if (!strcasecmp(de->d_name, comp)) { snprintf(found, sizeof found, "%s", de->d_name); break; }
            closedir(dir);
        }
        size_t l = strlen(out);
        if (!found[0]) {
            if (exists) *exists = 0;
            snprintf(out + l, outsz - l, "/%s", comp);
            if (!last) {
                if (!mk || mkdir_host(out)) return -1;
                if (exists) *exists = 1;
            }
        } else snprintf(out + l, outsz - l, "/%s", found);
    }
    return 0;
}

/* Drive C: is the game folder, with an optional overlay folder on top (GOG
 * mounts its cloud_saves folder that way): files are looked up in the
 * overlay first, and everything written goes there. */
static int dos_host_path(Machine *m, const char *canon, char *out, size_t outsz, int *exists) {
    if (m->overlay[0]) {
        int ex = 0;
        if (!dos_host_path_in(m->overlay, canon, out, outsz, &ex, 0) && ex) { if (exists) *exists = 1; return 0; }
        int r = dos_host_path_in(m->gamedir, canon, out, outsz, exists, 0);
        if (r) {   /* a folder only in the overlay */
            char o[1400]; int ex2 = 0;
            if (!dos_host_path_in(m->overlay, canon, o, sizeof o, &ex2, 0)) { snprintf(out, outsz, "%s", o); if (exists) *exists = ex2; return 0; }
        }
        return r;
    }
    return dos_host_path_in(m->gamedir, canon, out, outsz, exists, 0);
}
/* where a file is written: in the overlay (its folders are made as needed) */
static int dos_host_path_w(Machine *m, const char *canon, char *out, size_t outsz, int *exists) {
    if (!m->overlay[0]) return dos_host_path_in(m->gamedir, canon, out, outsz, exists, 0);
    return dos_host_path_in(m->overlay, canon, out, outsz, exists, 1);
}
static int in_overlay(Machine *m, const char *host) { return m->overlay[0] && !strncmp(host, m->overlay, strlen(m->overlay)); }

int host_resolve(Machine *m, const char *dospath, char *out, size_t outsz, int *exists) {
    int drive; char canon[260];
    if (dos_canon(m, dospath, &drive, canon, sizeof canon) || drive != 2) return -1;
    return dos_host_path(m, canon, out, outsz, exists);
}

static int copy_file(const char *from, const char *to) {
    FILE *a = fopen(from, "rb"); if (!a) return -1;
    FILE *b = fopen(to, "wb"); if (!b) { fclose(a); return -1; }
    static char buf[65536]; size_t n; int err = 0;
    while ((n = fread(buf, 1, sizeof buf, a)) > 0) if (fwrite(buf, 1, n, b) != n) { err = 1; break; }
    fclose(a); if (fclose(b)) err = 1;
    return err ? -1 : 0;
}

/* ----------------------------------------------------------- files */
/* the first write to a file of the game folder opened for writing: copy it to the overlay */
static int file_cow(Machine *m, DosFile *f) {
    if (!f->cow) return 0;
    int drive; char canon[260], from[1400], to[1400]; int ex;
    if (dos_canon(m, f->name, &drive, canon, sizeof canon)) return -1;
    if (dos_host_path_in(m->gamedir, canon, from, sizeof from, &ex, 0) || dos_host_path_w(m, canon, to, sizeof to, &ex)) return -1;
    long pos = ftell(f->f);
    if (copy_file(from, to)) return -1;
    FILE *n = fopen(to, "r+b");
    if (!n) return -1;
    fclose(f->f); f->f = n; fseek(f->f, pos, SEEK_SET);
    f->cow = 0;
    machine_logf(m, 1, "copied %s to the overlay\n", f->name);
    return 0;
}

static int is_device(Machine *m, const char *canon) {
    const char *b = strrchr(canon, '\\'); b = b ? b + 1 : canon;
    return !strcmp(b, "NUL") || !strcmp(b, "CON") || (m->ems_on && !strcmp(b, "EMMXXXX0")) || (m->have_iso && !strcmp(b, "MSCD001"));
}

static int file_alloc(Machine *m) {
    for (int i = 5; i < MAX_FILES; i++) if (!m->files[i].used) return i;
    return -1;
}

/* open (mode 0 read, 1 write, 2 read/write) or create; returns the handle or -(DOS error) */
static int file_open(Machine *m, const char *path, int mode, int create, int excl) {
    int drive; char canon[260];
    if (dos_canon(m, path, &drive, canon, sizeof canon)) return -3;
    int h = file_alloc(m);
    if (h < 0) return -4;
    DosFile *f = &m->files[h];
    memset(f, 0, sizeof *f);
    f->iso_entry = -1;
    snprintf(f->dosname, sizeof f->dosname, "%s", path);
    if (is_device(m, canon)) {
        f->used = 1; f->device = 1; f->refs = 1; f->owner = m->psp_seg;
        snprintf(f->name, sizeof f->name, "%s", canon);
        machine_logf(m, 1, "open device '%s' -> %d\n", canon, h);
        return h;
    }
    if (drive == m->cd_drive) {
        if (create || mode != 0) return -5;
        int ent = iso_find(&m->iso, canon);
        if (ent < 0 || m->iso.e[ent].isdir) { machine_logf(m, 1, "open '%s' (CD) -> not found\n", path); return -2; }
        f->used = 1; f->iso_entry = ent; f->refs = 1; f->owner = m->psp_seg;
        snprintf(f->name, sizeof f->name, "%c:\\%s", 'A' + drive, canon);
        machine_logf(m, 1, "open '%s' (CD) -> handle %d\n", path, h);
        return h;
    }
    char host[1400]; int exists;
    if (dos_host_path(m, canon, host, sizeof host, &exists)) return -3;
#ifdef CORE_DIAG_TIMING
    machine_logf(m, 0, "diag: open %s\n", canon);
#endif
    FILE *fp; int cow = 0;
    if (!create) {
        if (!exists) { machine_logf(m, 1, "open '%s' -> not found\n", path); return -2; }
        if (mode != 0 && m->overlay[0] && !in_overlay(m, host)) {
            fp = fopen(host, "rb"); cow = 1;         /* copied to the overlay when written */
        } else {
            fp = fopen(host, mode == 0 ? "rb" : "r+b");
            if (!fp && mode != 0) fp = fopen(host, "rb");
        }
    } else {
        if (excl && exists) return -80;
        if (dos_host_path_w(m, canon, host, sizeof host, NULL)) return -3;
        fp = fopen(host, "w+b");
    }
    if (!fp) return create ? -5 : -2;
    f->used = 1; f->f = fp; f->refs = 1; f->owner = m->psp_seg; f->cow = cow;
    snprintf(f->name, sizeof f->name, "%c:\\%s", 'A' + drive, canon);
    machine_logf(m, 1, "%s '%s' -> handle %d\n", create ? "create" : "open", path, h);
    return h;
}

static void file_close(Machine *m, int h) {
    DosFile *f = &m->files[h];
    if (!f->used) return;
    if (--f->refs <= 0) {
        if (f->f) fclose(f->f);
        if (GAME.file_event && !f->device) GAME.file_event(m, FILE_CLOSED, f->dosname, f->nread, f->nwritten);
        memset(f, 0, sizeof *f);
    }
}

/* handles 0-4 are the standard devices */
static DosFile *file_get(Machine *m, int h) {
    if (h < 0 || h >= MAX_FILES || !m->files[h].used) return NULL;
    return &m->files[h];
}

/* ----------------------------------------------------------- memory (MCB) */
static void mcb_set(Machine *m, uint16_t seg, char type, uint16_t owner, uint16_t size) {
    wr8(m, seg, 0, (uint8_t)type); wr16(m, seg, 1, owner); wr16(m, seg, 3, size);
}
static void mcb_coalesce(Machine *m) {
    uint16_t seg = MCB_FIRST;
    for (int guard = 0; guard < 4096; guard++) {
        char type = (char)rd8(m, seg, 0);
        uint16_t owner = rd16(m, seg, 1), size = rd16(m, seg, 3);
        if (type == 'Z') break;
        if (type != 'M') { machine_logf(m, 0, "MCB chain broken at %04X\n", seg); break; }
        uint16_t next = (uint16_t)(seg + size + 1);
        if (!owner && rd16(m, next, 1) == 0 && (rd8(m, next, 0) == 'M' || rd8(m, next, 0) == 'Z')) {
            char ntype = (char)rd8(m, next, 0);
            mcb_set(m, seg, ntype, 0, (uint16_t)(size + rd16(m, next, 3) + 1));
            continue;
        }
        seg = next;
    }
}
static uint16_t mcb_alloc(Machine *m, uint16_t paras, uint16_t owner, uint16_t *largest) {
    mcb_coalesce(m);
    uint16_t seg = MCB_FIRST;
    *largest = 0;
    for (int guard = 0; guard < 4096; guard++) {
        char type = (char)rd8(m, seg, 0);
        uint16_t own = rd16(m, seg, 1), size = rd16(m, seg, 3);
        if (!own) {
            if (size > *largest) *largest = size;
            if (size >= paras) {
                if (size > paras) {
                    uint16_t nseg = (uint16_t)(seg + paras + 1);
                    mcb_set(m, nseg, type, 0, (uint16_t)(size - paras - 1));
                    mcb_set(m, seg, 'M', owner, paras);
                } else mcb_set(m, seg, type, owner, size);
                return (uint16_t)(seg + 1);
            }
        }
        if (type == 'Z') break;
        seg = (uint16_t)(seg + size + 1);
    }
    return 0;
}
static int mcb_free(Machine *m, uint16_t seg) {
    uint16_t mcb = (uint16_t)(seg - 1);
    char t = (char)rd8(m, mcb, 0);
    if (t != 'M' && t != 'Z') return -1;
    wr16(m, mcb, 1, 0);
    mcb_coalesce(m);
    return 0;
}
static void mcb_free_owner(Machine *m, uint16_t owner) {
    uint16_t seg = MCB_FIRST;
    for (int guard = 0; guard < 4096; guard++) {
        char type = (char)rd8(m, seg, 0);
        uint16_t own = rd16(m, seg, 1), size = rd16(m, seg, 3);
        if (own == owner) wr16(m, seg, 1, 0);
        if (type == 'Z') break;
        seg = (uint16_t)(seg + size + 1);
    }
    mcb_coalesce(m);
}
static int mcb_resize(Machine *m, uint16_t seg, uint16_t paras, uint16_t *maxp) {
    uint16_t mcb = (uint16_t)(seg - 1);
    char t = (char)rd8(m, mcb, 0);
    if (t != 'M' && t != 'Z') return 9;
    mcb_coalesce(m);
    uint16_t size = rd16(m, mcb, 3), owner = rd16(m, mcb, 1);
    if (paras <= size) {
        if (paras < size) {
            uint16_t nseg = (uint16_t)(mcb + paras + 1);
            mcb_set(m, nseg, t, 0, (uint16_t)(size - paras - 1));
            mcb_set(m, mcb, 'M', owner, paras);
            mcb_coalesce(m);
        }
        return 0;
    }
    uint16_t avail = size;
    if (t == 'M') {
        uint16_t next = (uint16_t)(mcb + size + 1);
        if (rd16(m, next, 1) == 0) avail = (uint16_t)(size + rd16(m, next, 3) + 1);
    }
    if (paras > avail) { *maxp = avail; return 8; }
    uint16_t next = (uint16_t)(mcb + size + 1);
    char ntype = t == 'M' ? (char)rd8(m, next, 0) : 'Z';
    uint16_t total = avail;
    if (total - paras >= 1) {
        mcb_set(m, mcb, 'M', owner, paras);
        mcb_set(m, (uint16_t)(mcb + paras + 1), ntype, 0, (uint16_t)(total - paras - 1));
    } else mcb_set(m, mcb, ntype, owner, total);
    return 0;
}

/* ----------------------------------------------------------- keyboard */
static const char kb_norm[0x3A] = {
    0, 27, '1','2','3','4','5','6','7','8','9','0','-','=', 8, 9,
    'q','w','e','r','t','y','u','i','o','p','[',']', 13, 0,
    'a','s','d','f','g','h','j','k','l',';','\'','`', 0, '\\',
    'z','x','c','v','b','n','m',',','.','/', 0, '*', 0, ' '};
static const char kb_shift[0x3A] = {
    0, 27, '!','@','#','$','%','^','&','*','(',')','_','+', 8, 0,
    'Q','W','E','R','T','Y','U','I','O','P','{','}', 13, 0,
    'A','S','D','F','G','H','J','K','L',':','"','~', 0, '|',
    'Z','X','C','V','B','N','M','<','>','?', 0, '*', 0, ' '};

static int prefix_e0;

static void kb_push(Machine *m, uint16_t code) {
    uint16_t head = rd16(m, 0x40, 0x1A), tail = rd16(m, 0x40, 0x1C);
    uint16_t nt = (uint16_t)(tail + 2);
    if (nt >= 0x3E) nt = 0x1E;
    if (nt == head) return;
    wr16(m, 0x40, tail, code);
    wr16(m, 0x40, 0x1C, nt);
}

static void bios_kbd_irq(Machine *m) {
    uint8_t sc = m->kb_data;
    if (sc == 0xE0) { prefix_e0 = 1; return; }
    int ext = prefix_e0; prefix_e0 = 0;
    int brk = sc & 0x80; uint8_t k = sc & 0x7F;
    uint8_t fl = rd8(m, 0x40, 0x17);
    uint8_t bit = 0;
    switch (k) {
    case 0x2A: if (!ext) bit = 0x02; break;
    case 0x36: bit = 0x01; break;
    case 0x1D: bit = 0x04; break;
    case 0x38: bit = 0x08; break;
    }
    if (bit) { fl = brk ? (uint8_t)(fl & ~bit) : (uint8_t)(fl | bit); wr8(m, 0x40, 0x17, fl); return; }
    if (k == 0x3A || k == 0x45 || k == 0x46) {
        if (!brk) { uint8_t t = k == 0x3A ? 0x40 : (k == 0x45 ? 0x20 : 0x10); wr8(m, 0x40, 0x17, fl ^ t); }
        return;
    }
    if (brk) return;
    int shift = fl & 3, ctrl = fl & 4, alt = fl & 8, caps = fl & 0x40;
    uint8_t ascii = 0, scan = k;
    if (k >= 0x3B && k <= 0x44) { /* F1-F10 */
        if (alt) scan = (uint8_t)(k - 0x3B + 0x68);
        else if (ctrl) scan = (uint8_t)(k - 0x3B + 0x5E);
        else if (shift) scan = (uint8_t)(k - 0x3B + 0x54);
    } else if (k == 0x57 || k == 0x58) {
        scan = (uint8_t)(k == 0x57 ? 0x85 : 0x86);
    } else if (k >= 0x47 && k <= 0x53) {
        if (ext || !(fl & 0x20)) {
            ascii = ext ? 0xE0 : 0;
            if (k == 0x4A) ascii = '-';
            else if (k == 0x4E) ascii = '+';
            if (ext) ascii = 0;
        } else {
            static const char np[] = "789-456+1230.";
            ascii = (uint8_t)np[k - 0x47];
        }
    } else if (k < 0x3A) {
        if (alt) {
            ascii = 0;
            if (k >= 0x02 && k <= 0x0D) scan = (uint8_t)(k - 0x02 + 0x78);
        } else if (ctrl) {
            char ch = kb_norm[k];
            if (ch >= 'a' && ch <= 'z') ascii = (uint8_t)(ch - 'a' + 1);
            else if (k == 0x1C) ascii = 10;
            else if (k == 0x0E) ascii = 127;
            else if (k == 0x01) ascii = 27;
            else return;
        } else {
            char ch = shift ? kb_shift[k] : kb_norm[k];
            if (caps && isalpha((unsigned char)ch)) ch = (char)(shift ? tolower((unsigned char)ch) : toupper((unsigned char)ch));
            ascii = (uint8_t)ch;
            if (ext && k == 0x35) ascii = '/';
            if (ext && k == 0x1C) ascii = 13;
        }
    } else return;
    kb_push(m, (uint16_t)((scan << 8) | ascii));
}

/* ----------------------------------------------------------- INT 10h */
static void put_char_gfx(Machine *m, uint8_t ch, uint8_t color) {
    int col = rd8(m, 0x40, 0x50), row = rd8(m, 0x40, 0x51);
    const uint8_t *font = machine_font8x8() + ch * 8;
    if (m->vmode == 0x13 && !m->planar) {
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 8; x++) {
                uint32_t a = 0xA0000 + (uint32_t)(row * 8 + y) * 320 + col * 8 + x;
                if (font[y] & (0x80 >> x)) m->mem[a] = color;
                else m->mem[a] = 0;
            }
    }
}

static void tty_out(Machine *m, uint8_t ch, uint8_t color) {
    int col = rd8(m, 0x40, 0x50), row = rd8(m, 0x40, 0x51);
    int cols = m->vmode == 0x13 ? 40 : 80, rows = 25;
    if (m->log_level >= 1) machine_logf(m, 1, "TTY '%c'\n", ch >= 32 ? ch : '.');
    if (ch == 13) col = 0;
    else if (ch == 10) row++;
    else if (ch == 8) { if (col) col--; }
    else if (ch == 7) {}
    else {
        if (m->vmode < 4 || m->vmode == 7) {
            m->mem[0xB8000 + (row * 80 + col) * 2] = ch;
        } else {
            wr8(m, 0x40, 0x50, (uint8_t)col); wr8(m, 0x40, 0x51, (uint8_t)row);
            put_char_gfx(m, ch, color ? color : 15);
        }
        col++;
        if (col >= cols) { col = 0; row++; }
    }
    if (row >= rows) {
        row = rows - 1;
        if (m->vmode < 4) {
            memmove(m->mem + 0xB8000, m->mem + 0xB8000 + 160, 160 * 24);
            for (int i = 0; i < 80; i++) { m->mem[0xB8000 + 24 * 160 + i * 2] = ' '; m->mem[0xB8000 + 24 * 160 + i * 2 + 1] = 7; }
        } else if (m->vmode == 0x13 && !m->planar) {
            memmove(m->mem + 0xA0000, m->mem + 0xA0000 + 320 * 8, 320 * 192);
            memset(m->mem + 0xA0000 + 320 * 192, 0, 320 * 8);
        }
    }
    wr8(m, 0x40, 0x50, (uint8_t)col); wr8(m, 0x40, 0x51, (uint8_t)row);
}

static void int10(Machine *m) {
    CPU *c = &m->cpu;
    switch (AHr) {
    case 0x00: vga_set_mode(m, AL, !(AL & 0x80)); break;
    case 0x01: break;
    case 0x02: wr8(m, 0x40, 0x50, DLr); wr8(m, 0x40, 0x51, DHr); break;
    case 0x03: setDL(c, rd8(m, 0x40, 0x50)); setDH(c, rd8(m, 0x40, 0x51)); CPU_W(c, CX) = 0x0607; break;
    case 0x05: {   /* select the display page: mode 0Dh has eight pages of 2000h bytes (Shadow Sorcerer) */
        uint16_t size = m->vmode == 0x0D ? 0x2000 : m->vmode == 0x0E ? 0x4000 : m->vmode == 0x10 ? 0x8000 : m->vmode < 4 ? 0x1000 : 0;
        if (AL < 8 && size) {
            uint16_t st = (uint16_t)(AL * size / (m->vmode < 4 ? 2 : 1));
            m->crtc[0x0C] = (uint8_t)(st >> 8); m->crtc[0x0D] = (uint8_t)st;
            wr8(m, 0x40, 0x62, AL); wr16(m, 0x40, 0x4E, (uint16_t)(AL * size));
        }
        break;
    }
    case 0x06: case 0x07: {
        if (m->vmode < 4) {
            int lines = AL, top = CHr, left = CLr, bot = DHr, right = DLr; uint8_t attr = BHr;
            if (bot > 24) bot = 24;
            if (right > 79) right = 79;
            if (!lines || lines > bot - top) lines = bot - top + 1;
            for (int n = 0; n < lines; n++) {
                if (AHr == 6) for (int r = top; r < bot; r++) for (int col = left; col <= right; col++) { m->mem[0xB8000 + (r * 80 + col) * 2] = m->mem[0xB8000 + ((r + 1) * 80 + col) * 2]; m->mem[0xB8000 + (r * 80 + col) * 2 + 1] = m->mem[0xB8000 + ((r + 1) * 80 + col) * 2 + 1]; }
                else for (int r = bot; r > top; r--) for (int col = left; col <= right; col++) { m->mem[0xB8000 + (r * 80 + col) * 2] = m->mem[0xB8000 + ((r - 1) * 80 + col) * 2]; m->mem[0xB8000 + (r * 80 + col) * 2 + 1] = m->mem[0xB8000 + ((r - 1) * 80 + col) * 2 + 1]; }
                int clr = AHr == 6 ? bot : top;
                for (int col = left; col <= right; col++) { m->mem[0xB8000 + (clr * 80 + col) * 2] = ' '; m->mem[0xB8000 + (clr * 80 + col) * 2 + 1] = attr; }
            }
        }
        break;
    }
    case 0x08: {
        int col = rd8(m, 0x40, 0x50), row = rd8(m, 0x40, 0x51);
        if (m->vmode < 4) CPU_W(c, AX) = rd16(m, 0xB800, (uint16_t)((row * 80 + col) * 2));
        else CPU_W(c, AX) = 0;
        break;
    }
    case 0x09: case 0x0A: {
        int col = rd8(m, 0x40, 0x50), row = rd8(m, 0x40, 0x51);
        for (int i = 0; i < R(CX); i++) {
            if (m->vmode < 4) {
                m->mem[0xB8000 + (row * 80 + col + i) * 2] = AL;
                if (AHr == 9) m->mem[0xB8000 + (row * 80 + col + i) * 2 + 1] = BLr;
            } else {
                wr8(m, 0x40, 0x50, (uint8_t)(col + i));
                put_char_gfx(m, AL, BLr);
            }
        }
        wr8(m, 0x40, 0x50, (uint8_t)col);
        break;
    }
    case 0x0B:   /* CGA palette: BH = 0 background/border, 1 palette */
        if (BHr == 0) m->cga_color = (uint8_t)((m->cga_color & 0xE0) | (BLr & 0x1F));
        else m->cga_color = (uint8_t)((m->cga_color & 0xDF) | ((BLr & 1) << 5));
        break;
    case 0x0C:
        if (m->vmode == 0x13 && !m->planar && R(CX) < 320 && R(DX) < 200) m->mem[0xA0000 + R(DX) * 320 + R(CX)] = AL;
        break;
    case 0x0D:
        if (m->vmode == 0x13 && !m->planar && R(CX) < 320 && R(DX) < 200) setAL(c, m->mem[0xA0000 + R(DX) * 320 + R(CX)]);
        break;
    case 0x0E: tty_out(m, AL, BLr); break;
    case 0x0F: setAL(c, (uint8_t)m->vmode); setAH(c, m->vmode == 0x13 ? 40 : 80); setBH(c, 0); break;
    case 0x10:
        switch (AL) {
        case 0x00: if (BLr < 16) m->attr[BLr] = BHr; break;
        case 0x01: m->attr[0x11] = BHr; break;
        case 0x02: for (int i = 0; i < 17; i++) m->attr[i] = rd8(m, c->s[ES], (uint16_t)(R(DX) + i)); break;
        case 0x03: break;
        case 0x07: setBH(c, m->attr[BLr & 31]); break;
        case 0x10: m->stat_dac++; vga_set_dac(m, BLr, DHr, CHr, CLr); break;
        case 0x12:
            m->stat_dac++;
            for (int i = 0; i < R(CX); i++) {
                uint16_t o = (uint16_t)(R(DX) + i * 3);
                vga_set_dac(m, (R(BX) + i) & 255, rd8(m, c->s[ES], o), rd8(m, c->s[ES], (uint16_t)(o + 1)), rd8(m, c->s[ES], (uint16_t)(o + 2)));
            }
            break;
        case 0x15: setDH(c, m->dac[BLr][0]); setCH(c, m->dac[BLr][1]); setCL(c, m->dac[BLr][2]); break;
        case 0x17:
            for (int i = 0; i < R(CX); i++) {
                uint16_t o = (uint16_t)(R(DX) + i * 3);
                int idx = (R(BX) + i) & 255;
                wr8(m, c->s[ES], o, m->dac[idx][0]); wr8(m, c->s[ES], (uint16_t)(o + 1), m->dac[idx][1]); wr8(m, c->s[ES], (uint16_t)(o + 2), m->dac[idx][2]);
            }
            break;
        case 0x1A: setBH(c, 0); setBL(c, 0); break;
        default: machine_logf(m, 1, "int10 AX=%04X unhandled\n", R(AX)); break;
        }
        break;
    case 0x11:
        if (AL == 0x30) {
            c->s[ES] = ROM_SEG; CPU_W(c, BP) = FONT_OFF; CPU_W(c, CX) = 8; setDL(c, 24);
        }
        break;
    case 0x12:
        if (BLr == 0x10) { setBH(c, 0); setBL(c, 3); CPU_W(c, CX) = 0x0009; }
        break;
    case 0x1A:
        if (AL == 0) { setAL(c, 0x1A); CPU_W(c, BX) = 0x0008; }
        break;
    case 0x1B: setAL(c, 0); break; /* functionality info: not supported */
    case 0x1C: setAL(c, 0); break;
    case 0x4F: R(AX) = 0x0100; break;   /* no VESA BIOS */
    default:
        machine_logf(m, 1, "int10 AH=%02X unhandled\n", AHr);
        break;
    }
}

/* ----------------------------------------------------------- INT 16h */
static void int16(Machine *m) {
    CPU *c = &m->cpu;
    uint16_t head = rd16(m, 0x40, 0x1A), tail = rd16(m, 0x40, 0x1C);
    switch (AHr) {
    case 0x00: case 0x10: {
        if (head == tail) { m->kb_wait_us = m->time_us; block_retry(m); return; }
        uint16_t k = rd16(m, 0x40, head);
        head = (uint16_t)(head + 2); if (head >= 0x3E) head = 0x1E;
        wr16(m, 0x40, 0x1A, head);
        if (AHr == 0x00 && (k & 0xFF) == 0xE0) k &= 0xFF00;
        CPU_W(c, AX) = k;
        break;
    }
    case 0x01: case 0x11:
        if (head == tail) { stack_flag(m, F_ZF, 1); /* let time pass for polling loops */ }
        else { uint16_t k = rd16(m, 0x40, head); if (AHr == 1 && (k & 0xFF) == 0xE0) k &= 0xFF00; CPU_W(c, AX) = k; stack_flag(m, F_ZF, 0); }
        break;
    case 0x02: case 0x12: setAL(c, rd8(m, 0x40, 0x17)); if (AHr == 0x12) setAH(c, 0); break;
    case 0x03: break;
    case 0x05: kb_push(m, R(CX)); setAL(c, 0); break;
    default: machine_logf(m, 1, "int16 AH=%02X unhandled\n", AHr); break;
    }
}

/* ----------------------------------------------------------- INT 33h */
/* localtime() for the emulated clock, worked out once per second: a program
 * that waits with Turbo C's sleep() asks DOS for the time tens of thousands
 * of times a second, and localtime() can be slow on Windows */
static const struct tm *clock_tm(time_t t) {
    static time_t last = (time_t)-1;
    static struct tm cached;
    if (t != last) { struct tm *lt = localtime(&t); if (lt) cached = *lt; last = t; }
    return &cached;
}

static void int33(Machine *m) {
    CPU *c = &m->cpu;
    static int cnt[64]; if (R(AX) < 64 && ++cnt[R(AX)] % 100000 == 1) machine_logf(m, 1, "int33 fn %02X count %d\n", R(AX), cnt[R(AX)]);
    if (R(AX) == 3 || R(AX) == 5 || R(AX) == 6 || R(AX) == 0x0B) m->mouse_last_poll_us = m->time_us;
    else machine_logf(m, 1, "int33 AX=%04X BX=%04X CX=%04X DX=%04X\n", R(AX), R(BX), R(CX), R(DX));
    switch (R(AX)) {
    case 0x00: case 0x21:
        R(AX) = 0xFFFF; R(BX) = 2;
        m->mouse_shown = 0; m->mouse_minx = 0; m->mouse_maxx = 639; m->mouse_miny = 0; m->mouse_maxy = 199;
        /* a real driver centres the pointer on every reset; mouse_keep_on_reset
         * keeps it where it is after the first (for games that reset the
         * driver after every menu choice) */
        if (!m->mouse_reset_done || !m->mouse_keep_on_reset) { m->mouse_x = 320; m->mouse_y = 100; }
        m->mouse_reset_done = 1;
        m->mouse_cb_mask = 0; m->mouse_cb_seg = m->mouse_cb_off = 0; m->mouse_cb_pending = 0; m->mouse_cb_cond = 0;
        break;
    case 0x01: m->mouse_shown++; if (m->mouse_shown > 1) m->mouse_shown = 1; break;
    case 0x02: m->mouse_shown--; break;
    case 0x03: R(BX) = (uint16_t)machine_mouse_visible(m); R(CX) = (uint16_t)m->mouse_x; R(DX) = (uint16_t)m->mouse_y; break;
    case 0x04: m->mouse_x = (int16_t)R(CX); m->mouse_y = (int16_t)R(DX); break;
    case 0x05: { int b = R(BX) & 3; R(AX) = (uint16_t)m->mouse_buttons; R(BX) = (uint16_t)m->mouse_press_cnt[b]; R(CX) = (uint16_t)m->mouse_press_x[b]; R(DX) = (uint16_t)m->mouse_press_y[b]; m->mouse_press_cnt[b] = 0; break; }
    case 0x06: { int b = R(BX) & 3; R(AX) = (uint16_t)m->mouse_buttons; R(BX) = (uint16_t)m->mouse_rel_cnt[b]; R(CX) = (uint16_t)m->mouse_rel_x[b]; R(DX) = (uint16_t)m->mouse_rel_y[b]; m->mouse_rel_cnt[b] = 0; break; }
    case 0x07: m->mouse_minx = (int16_t)R(CX); m->mouse_maxx = (int16_t)R(DX); if (m->mouse_minx > m->mouse_maxx) { int t = m->mouse_minx; m->mouse_minx = m->mouse_maxx; m->mouse_maxx = t; } break;
    case 0x08: m->mouse_miny = (int16_t)R(CX); m->mouse_maxy = (int16_t)R(DX); if (m->mouse_miny > m->mouse_maxy) { int t = m->mouse_miny; m->mouse_miny = m->mouse_maxy; m->mouse_maxy = t; } break;
    case 0x0B:
        R(CX) = (uint16_t)m->mouse_mickey_x; R(DX) = (uint16_t)m->mouse_mickey_y; m->mouse_mickey_x = m->mouse_mickey_y = 0;
        if (m->mouse_screen && m->mouse_resync == 2) {   /* now from the corner to the position */
            m->mouse_resync = 0;
            m->mouse_mickey_x = m->mouse_gx; m->mouse_mickey_y = m->mouse_gy;
            m->mouse_cb_cond |= 1; m->mouse_cb_pending = 1;
        }
        break;
    case 0x0C:   /* event handler: CX = mask, ES:DX = handler */
        m->mouse_cb_mask = R(CX); m->mouse_cb_seg = c->s[ES]; m->mouse_cb_off = R(DX);
        /* mouse_screen: the game's pointer is first driven to the corner, then to the position */
        if (m->mouse_screen && (R(CX) & 1)) { m->mouse_resync = 1; m->mouse_cb_cond |= 1; m->mouse_cb_pending = 1; }
        rom_w16(m, 0xF0000 + MOUSE_PTR, R(DX)); rom_w16(m, 0xF0000 + MOUSE_PTR + 2, c->s[ES]);
        machine_logf(m, 1, "mouse: event handler %04X:%04X mask %04X\n", c->s[ES], R(DX), R(CX));
        break;
    case 0x14: { /* exchange event handlers */
        uint16_t om = m->mouse_cb_mask, os = m->mouse_cb_seg, oo = m->mouse_cb_off;
        m->mouse_cb_mask = R(CX); m->mouse_cb_seg = c->s[ES]; m->mouse_cb_off = R(DX);
        rom_w16(m, 0xF0000 + MOUSE_PTR, R(DX)); rom_w16(m, 0xF0000 + MOUSE_PTR + 2, c->s[ES]);
        R(CX) = om; c->s[ES] = os; R(DX) = oo;
        break;
    }
    case 0x0F: case 0x13: case 0x1A: case 0x1D: break;
    case 0x15: R(BX) = 64; break;
    case 0x24: R(BX) = 0x0626; R(CX) = 0x0400; break;
    default: machine_logf(m, 1, "int33 AX=%04X unhandled\n", R(AX)); break;
    }
}

/* mouse event handler: the ROM stub calls HLE F0 (load the registers)
 * before the far call and F1 (done) after it */
static void mouse_cb_enter(Machine *m) {
    CPU *c = &m->cpu;
    uint16_t cond = m->mouse_cb_cond;
    m->mouse_cb_cond = 0; m->mouse_cb_pending = 0;
    R(AX) = cond; R(BX) = (uint16_t)m->mouse_buttons;
    R(CX) = (uint16_t)m->mouse_x; R(DX) = (uint16_t)m->mouse_y;
    R(SI) = (uint16_t)m->mouse_mickey_x; R(DI) = (uint16_t)m->mouse_mickey_y;
    if (m->mouse_screen) {
        /* BloodNet's mouse code (the same in all its programs, and in Shadow
         * Sorcerer) moves its own pointer by the mickeys and sometimes places
         * it itself. When that code is recognised, the mickeys are the
         * distance from the game's pointer to the Windows pointer, so the two
         * always stay together. */
        int16_t mx = (int16_t)m->mouse_mickey_x, my = (int16_t)m->mouse_mickey_y;
        uint32_t h = ((uint32_t)m->mouse_cb_seg << 4) + m->mouse_cb_off;
        const uint8_t *p = m->mem + h;
        if (h + 0x30 < 0xA0000 && p[0x08] == 0xB8 && p[0x0B] == 0x8E && p[0x0C] == 0xD8 && p[0x24] == 0x9A) {
            uint16_t ds = (uint16_t)(p[0x09] | (p[0x0A] << 8));
            uint32_t t = ((uint32_t)(p[0x27] | (p[0x28] << 8)) << 4) + (uint32_t)(p[0x25] | (p[0x26] << 8));
            const uint8_t *q = m->mem + t;
            if (t + 8 < 0xA0000 && q[0] == 0x03 && q[1] == 0x06 && q[4] == 0x03 && q[5] == 0x16) {
                uint16_t vy = (uint16_t)(q[2] | (q[3] << 8)), vx = (uint16_t)(q[6] | (q[7] << 8));
                int16_t gy = (int16_t)rd16(m, ds, vy), gx = (int16_t)rd16(m, ds, vx);
                mx = (int16_t)(m->mouse_gx - gx); my = (int16_t)(m->mouse_gy - gy);
                m->mouse_resync = 0;
            }
        }
        if (m->mouse_resync == 1) { mx = my = -2000; m->mouse_resync = 2; }
        R(SI) = (uint16_t)mx; R(DI) = (uint16_t)my;
    }
    if (GAME.mouse_cb_regs) GAME.mouse_cb_regs(m);
    machine_logf(m, 2, "mouse handler %04X:%04X cond %02X at %d,%d buttons %d\n", m->mouse_cb_seg, m->mouse_cb_off, cond, m->mouse_x, m->mouse_y, m->mouse_buttons);
}

/* ----------------------------------------------------------- find first/next */
static void fill_find(Machine *m, const char *name, uint32_t size, int isdir, uint16_t t, uint16_t d) {
    uint16_t s = m->dta_seg, o = m->dta_off;
    wr8(m, s, (uint16_t)(o + 0x15), isdir ? 0x10 : 0x20);
    wr16(m, s, (uint16_t)(o + 0x16), t);
    wr16(m, s, (uint16_t)(o + 0x18), d);
    wr16(m, s, (uint16_t)(o + 0x1A), (uint16_t)size);
    wr16(m, s, (uint16_t)(o + 0x1C), (uint16_t)(size >> 16));
    int i = 0;
    for (; name[i] && i < 12; i++) wr8(m, s, (uint16_t)(o + 0x1E + i), (uint8_t)toupper((unsigned char)name[i]));
    wr8(m, s, (uint16_t)(o + 0x1E + i), 0);
}

static int name_cmp(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

/* 0 = found, 18 = no more files, 3 = no such folder */
static int find_next(Machine *m) {
    if (m->find_drive == m->cd_drive && m->have_iso) {
        int dir = iso_find(&m->iso, m->find_dir);
        if (dir == -1) return 3;
        int k = 0;
        for (int i = 0; i < m->iso.n; i++) {
            const IsoEntry *e = &m->iso.e[i];
            if (e->parent != (dir == -2 ? -1 : dir)) continue;
            if (!dos_match(m->find_pattern, e->name)) continue;
            if (e->isdir && !(m->find_attr & 0x10)) continue;
            if (k++ < m->find_index) continue;
            m->find_index++;
            uint16_t d = (uint16_t)(((e->date[0] - 80) << 9) | (e->date[1] << 5) | e->date[2]);
            uint16_t t = (uint16_t)((e->date[3] << 11) | (e->date[4] << 5) | (e->date[5] / 2));
            fill_find(m, e->name, e->size, e->isdir, t, d);
            return 0;
        }
        return 18;
    }
    char host[1400], ohost[1400] = ""; int exists, oex = 0;
    if (m->overlay[0] && (dos_host_path_in(m->overlay, m->find_dir, ohost, sizeof ohost, &oex, 0) || !oex)) ohost[0] = 0;
    if (dos_host_path_in(m->gamedir, m->find_dir, host, sizeof host, &exists, 0) || !exists) {
        if (!ohost[0]) return 3;
        snprintf(host, sizeof host, "%s", ohost); ohost[0] = 0;
    }
    char *names[1024]; int n = 0;
    int opened = 0;
    for (int pass = 0; pass < 2; pass++) {   /* the overlay's files first, then the game folder's */
        const char *dp = pass == 0 ? ohost : host;
        if (!dp[0]) continue;
        DIR *dir = opendir(dp);
        if (!dir) continue;
        opened = 1;
        struct dirent *de;
        while ((de = readdir(dir)) && n < 1024) {
            if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
            if (!dos_match(m->find_pattern, de->d_name)) continue;
            int dup = 0;
            for (int i = 0; i < n && !dup; i++) dup = !strcasecmp(names[i], de->d_name);
            if (!dup) { size_t L = strlen(de->d_name) + 1; names[n] = malloc(L); memcpy(names[n], de->d_name, L); n++; }
        }
        closedir(dir);
    }
    if (!opened) return 18;
    qsort(names, (size_t)n, sizeof names[0], name_cmp);
    int rc = 18;
    while (m->find_index < n) {
        const char *nm = names[m->find_index++];
        char full[1700];
        struct stat st;
        snprintf(full, sizeof full, "%s/%s", ohost, nm);
        if (!ohost[0] || stat(full, &st)) {
            snprintf(full, sizeof full, "%s/%s", host, nm);
            if (stat(full, &st)) continue;
        }
        int isdir = S_ISDIR(st.st_mode);
        if (isdir && !(m->find_attr & 0x10)) continue;
        struct tm *tm = localtime(&st.st_mtime);
        uint16_t t = 0, d = 0x21;
        if (tm) { t = (uint16_t)((tm->tm_hour << 11) | (tm->tm_min << 5) | (tm->tm_sec / 2)); d = (uint16_t)(((tm->tm_year - 80) << 9) | ((tm->tm_mon + 1) << 5) | tm->tm_mday); }
        fill_find(m, nm, (uint32_t)st.st_size, isdir, t, d);
        rc = 0;
        break;
    }
    for (int i = 0; i < n; i++) free(names[i]);
    return rc;
}

/* INT 21h/11h and 12h: find a file with an FCB (DOS 1), also an extended one.
 * The result is an unopened FCB in the DTA: the drive, the name and the rest
 * of the directory entry. Knights of the Sky checks this way that the right
 * diskette is in the drive (every program of it, before a file is opened).
 * The find-first/next state of 4Eh/4Fh stays as it is; the place in a search
 * that 12h goes on with is kept in the FCB's reserved bytes, as DOS does. */
static int fcb_find(Machine *m, int next) {
    uint16_t s = m->cpu.s[DS], o = CPU_W(&m->cpu, DX), ds = m->dta_seg, dd = m->dta_off;
    int ext = rd8(m, s, o) == 0xFF;
    uint8_t attr = ext ? rd8(m, s, (uint16_t)(o + 6)) : 0;
    if (ext) o = (uint16_t)(o + 7);
    int drive = rd8(m, s, o); drive = drive ? drive - 1 : m->cur_drive;
    if (!drive_ok(m, drive) || attr == 0x08) return 18;   /* (no volume labels) */
    char pat[16]; int n = 0;
    for (int i = 1; i <= 11; i++) {
        uint8_t ch = rd8(m, s, (uint16_t)(o + i));
        if (i == 9) pat[n++] = '.';
        if (ch != ' ') pat[n++] = (char)toupper(ch);
    }
    if (pat[n - 1] == '.') n--;
    pat[n] = 0;
    char sp[sizeof m->find_pattern], sd[sizeof m->find_dir]; uint8_t dta[43];
    int sdr = m->find_drive, si = m->find_index; uint8_t sa = m->find_attr;
    memcpy(sp, m->find_pattern, sizeof sp); memcpy(sd, m->find_dir, sizeof sd);
    for (int i = 0; i < 43; i++) dta[i] = rd8(m, ds, (uint16_t)(dd + i));
    m->find_drive = drive;   /* the current directory of that drive */
    snprintf(m->find_dir, sizeof m->find_dir, "%s", m->cwd[drive]);
    snprintf(m->find_pattern, sizeof m->find_pattern, "%s", pat);
    m->find_attr = attr;
    m->find_index = next ? rd16(m, s, (uint16_t)(o + 0x18)) : 0;
    int rc = find_next(m);
    char name[14] = ""; uint8_t e[32] = {0};
    if (!rc) {
        for (int i = 0; i < 13; i++) name[i] = (char)rd8(m, ds, (uint16_t)(dd + 0x1E + i));
        memset(e, ' ', 11);
        for (int i = 0, k = 0; name[i]; i++) { if (name[i] == '.') k = 8; else if (k < 11) e[k++] = (uint8_t)name[i]; }
        e[11] = rd8(m, ds, (uint16_t)(dd + 0x15));
        for (int i = 0; i < 4; i++) e[0x16 + i] = rd8(m, ds, (uint16_t)(dd + 0x16 + i));   /* time, date */
        for (int i = 0; i < 4; i++) e[0x1C + i] = rd8(m, ds, (uint16_t)(dd + 0x1A + i));   /* size */
        wr16(m, s, (uint16_t)(o + 0x18), (uint16_t)m->find_index);
    }
    for (int i = 0; i < 43; i++) wr8(m, ds, (uint16_t)(dd + i), dta[i]);
    memcpy(m->find_pattern, sp, sizeof sp); memcpy(m->find_dir, sd, sizeof sd);
    m->find_drive = sdr; m->find_index = si; m->find_attr = sa;
    machine_logf(m, 2, "FCB find %c:%s -> %s\n", 'A' + drive, pat, rc ? "no" : name);
    if (rc) return rc;
    if (ext) { wr8(m, ds, dd, 0xFF); for (int i = 1; i < 6; i++) wr8(m, ds, (uint16_t)(dd + i), 0); wr8(m, ds, (uint16_t)(dd + 6), attr); dd = (uint16_t)(dd + 7); }
    wr8(m, ds, dd, (uint8_t)(drive + 1));
    for (int i = 0; i < 32; i++) wr8(m, ds, (uint16_t)(dd + 1 + i), e[i]);
    return 0;
}

/* DOS character input: extended keys (arrows, F-keys) are returned as a 0
 * followed by the scan code on the next call. Returns -1 if no key. */
static int dos_getch(Machine *m) {
    if (m->dos_ext_pending) { int sc = m->dos_ext_pending; m->dos_ext_pending = 0; return sc; }
    uint16_t head = rd16(m, 0x40, 0x1A), tail = rd16(m, 0x40, 0x1C);
    if (head == tail) return -1;
    uint16_t k = rd16(m, 0x40, head);
    head = (uint16_t)(head + 2); if (head >= 0x3E) head = 0x1E;
    wr16(m, 0x40, 0x1A, head);
    uint8_t ascii = (uint8_t)k;
    if (ascii == 0 || ascii == 0xE0) { m->dos_ext_pending = (uint8_t)(k >> 8); return 0; }
    return ascii;
}

/* ----------------------------------------------------------- programs */
static uint8_t *read_whole(Machine *m, const char *path, long *size, char *full, size_t fullsz) {
    int drive; char canon[260];
    if (dos_canon(m, path, &drive, canon, sizeof canon)) return NULL;
    snprintf(full, fullsz, "%c:\\%s", 'A' + drive, canon);
    if (drive == m->cd_drive) {
        int e = iso_find(&m->iso, canon);
        if (e < 0 || m->iso.e[e].isdir) return NULL;
        *size = (long)m->iso.e[e].size;
        uint8_t *d = malloc((size_t)*size + 1);
        iso_read(&m->iso, e, 0, d, (uint32_t)*size);
        return d;
    }
    char host[1400]; int exists;
    if (dos_host_path(m, canon, host, sizeof host, &exists) || !exists) { machine_logf(m, 0, "cannot open %s\n", host); return NULL; }
    FILE *f = fopen(host, "rb");
    if (!f) { machine_logf(m, 0, "cannot open %s\n", host); return NULL; }
    fseek(f, 0, SEEK_END); *size = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *d = malloc((size_t)*size + 1);
    if (fread(d, 1, (size_t)*size, f) != (size_t)*size) { fclose(f); free(d); return NULL; }
    fclose(f);
    return d;
}

/* an MZ image (with its relocations, relative to 'reloc') or a COM file at 'load' */
static uint32_t load_image(Machine *m, const uint8_t *data, long size, uint16_t load, uint16_t reloc,
                           uint16_t *cs, uint16_t *ip, uint16_t *ss, uint16_t *sp) {
    if (size > 2 && data[0] == 'M' && data[1] == 'Z') {
        const uint16_t *h = (const uint16_t *)data;
        uint32_t img = (uint32_t)(h[2] - 1) * 512 + (h[1] ? h[1] : 512);
        uint32_t hdr = (uint32_t)h[4] * 16;
        if (img > (uint32_t)size) img = (uint32_t)size;
        uint32_t len = img - hdr;
        memcpy(m->mem + (uint32_t)load * 16, data + hdr, len);
        for (int i = 0; i < h[3]; i++) {
            uint16_t ro = *(const uint16_t *)(data + h[12] + i * 4), rs = *(const uint16_t *)(data + h[12] + i * 4 + 2);
            uint32_t a = ((uint32_t)(rs + load) * 16 + ro) & 0xFFFFF;
            uint16_t v = (uint16_t)(m->mem[a] | (m->mem[a + 1] << 8));
            v += reloc;
            m->mem[a] = (uint8_t)v; m->mem[a + 1] = (uint8_t)(v >> 8);
        }
        if (ss) { *ss = (uint16_t)(h[7] + reloc); *sp = h[8]; *cs = (uint16_t)(h[11] + reloc); *ip = h[10]; }
        return len;
    }
    memcpy(m->mem + (uint32_t)load * 16, data, (size_t)size);
    return (uint32_t)size;
}

/* Make a process: environment, PSP, image, registers. parent_env = 0: the
 * first program (a fresh environment). Returns the PSP, or 0 with *err. */
static uint16_t create_process(Machine *m, const char *path, const uint8_t *cmdtail, int cmdlen, uint16_t parent_env, uint16_t parent_psp, int *err) {
    long size; char full[300];
    uint8_t *data = read_whole(m, path, &size, full, sizeof full);
    if (!data) { *err = 2; return 0; }
    /* environment: the parent's strings (or the standard ones), then the program name */
    char envbuf[2048]; int el = 0;
    if (parent_env) {
        for (int i = 0; i < 1800; i++) {
            envbuf[el++] = (char)rd8(m, parent_env, (uint16_t)i);
            if (i && !envbuf[el - 1] && !envbuf[el - 2]) break;
        }
    } else {
        char blaster[64];
        snprintf(blaster, sizeof blaster, "BLASTER=%s", GAME.blaster ? GAME.blaster : "A220 I7 D1 T3");
        const char *vars[] = {"COMSPEC=C:\\COMMAND.COM", "PATH=C:\\", blaster, NULL};
        for (int i = 0; vars[i]; i++) { int l = (int)strlen(vars[i]) + 1; memcpy(envbuf + el, vars[i], (size_t)l); el += l; }
        envbuf[el++] = 0;
    }
    envbuf[el++] = 1; envbuf[el++] = 0;
    memcpy(envbuf + el, full, strlen(full) + 1); el += (int)strlen(full) + 1;
    uint16_t env_paras = (uint16_t)((el + 15) / 16);
    if (!parent_env && GAME.env_paras >= 0) {
        uint16_t want = (uint16_t)(GAME.env_paras ? GAME.env_paras : 0x20);
        if (want > env_paras) env_paras = want;
    }
    uint16_t largest;
    uint16_t env = mcb_alloc(m, env_paras, 8, &largest);
    if (!env) { free(data); *err = 8; return 0; }
    for (int i = 0; i < el; i++) wr8(m, env, (uint16_t)i, (uint8_t)envbuf[i]);

    /* program block: what the EXE header asks for, at most the largest free block */
    int is_exe = size > 2 && data[0] == 'M' && data[1] == 'Z';
    uint32_t need = 0x10 + (uint32_t)((size + 15) / 16) + 0x10;
    uint32_t want = 0xFFFF;
    if (is_exe) {
        const uint16_t *h = (const uint16_t *)data;
        uint32_t img = (uint32_t)(h[2] - 1) * 512 + (h[1] ? h[1] : 512);
        uint32_t paras = (img - (uint32_t)h[4] * 16 + 15) / 16;
        need = 0x10 + paras + h[5];
        want = h[6] == 0xFFFF ? 0xFFFF : 0x10 + paras + h[6];
        if (want < need) want = need;
    }
    mcb_alloc(m, 0xFFFF, 0, &largest);
    if (largest < need) { mcb_free(m, env); free(data); *err = 8; return 0; }
    uint16_t paras = (uint16_t)(want < largest ? want : largest);
    uint16_t psp = mcb_alloc(m, paras, 0xFFFF, &largest);
    wr16(m, (uint16_t)(psp - 1), 1, psp);   /* owner = itself */
    wr16(m, (uint16_t)(env - 1), 1, psp);
    /* MCB name (DOS 4+) */
    const char *b = strrchr(full, '\\'); b = b ? b + 1 : full;
    int bl = (int)strcspn(b, ".");
    for (int i = 0; i < 8; i++) wr8(m, (uint16_t)(psp - 1), (uint16_t)(8 + i), (uint8_t)(i < bl ? b[i] : 0));
    uint16_t blk = rd16(m, (uint16_t)(psp - 1), 3);

    /* PSP */
    for (int i = 0; i < 256; i++) wr8(m, psp, (uint16_t)i, 0);
    wr8(m, psp, 0, 0xCD); wr8(m, psp, 1, 0x20);
    wr16(m, psp, 2, (uint16_t)(psp + blk));
    wr8(m, psp, 5, 0x9A); /* far call to DOS (not used) */
    wr16(m, psp, 0x0A, rd16(m, 0, 0x22 * 4)); wr16(m, psp, 0x0C, rd16(m, 0, 0x22 * 4 + 2));
    wr16(m, psp, 0x0E, rd16(m, 0, 0x23 * 4)); wr16(m, psp, 0x10, rd16(m, 0, 0x23 * 4 + 2));
    wr16(m, psp, 0x12, rd16(m, 0, 0x24 * 4)); wr16(m, psp, 0x14, rd16(m, 0, 0x24 * 4 + 2));
    wr16(m, psp, 0x16, parent_psp ? parent_psp : psp);
    for (int i = 0; i < 20; i++) wr8(m, psp, (uint16_t)(0x18 + i), (uint8_t)(i < 5 ? (i < 3 ? 1 : i - 1) : 0xFF));
    wr16(m, psp, 0x2C, env);
    wr16(m, psp, 0x32, 20); wr16(m, psp, 0x34, 0x18); wr16(m, psp, 0x36, psp);
    wr8(m, psp, 0x50, 0xCD); wr8(m, psp, 0x51, 0x21); wr8(m, psp, 0x52, 0xCB);
    if (cmdlen > 126) cmdlen = 126;
    wr8(m, psp, 0x80, (uint8_t)cmdlen);
    for (int i = 0; i < cmdlen; i++) wr8(m, psp, (uint16_t)(0x81 + i), cmdtail[i]);
    wr8(m, psp, (uint16_t)(0x81 + cmdlen), 0x0D);
    /* the two default FCBs at 5Ch and 6Ch, filled from the first two words of
     * the command tail as COMMAND.COM does (Shadow Sorcerer's SHADOW.COM
     * reads its options there) */
    {
        int pos = 0;
        for (int fcb = 0; fcb < 2; fcb++) {
            uint16_t base = (uint16_t)(fcb ? 0x6C : 0x5C);
            for (int i = 1; i < 12; i++) wr8(m, psp, (uint16_t)(base + i), ' ');
            while (pos < cmdlen && (cmdtail[pos] == ' ' || cmdtail[pos] == '\t' || cmdtail[pos] == ',' || cmdtail[pos] == ';')) pos++;
            if (pos + 1 < cmdlen && cmdtail[pos + 1] == ':') { wr8(m, psp, base, (uint8_t)(toupper(cmdtail[pos]) - 'A' + 1)); pos += 2; }
            int i = 0, ext = 0;
            while (pos < cmdlen && cmdtail[pos] != ' ' && cmdtail[pos] != '\t' && cmdtail[pos] != ',' && cmdtail[pos] != ';' && cmdtail[pos] != '/') {
                uint8_t ch = (uint8_t)toupper(cmdtail[pos++]);
                if (ch == '.') { ext = 1; i = 0; continue; }
                if (!ext && i < 8) wr8(m, psp, (uint16_t)(base + 1 + i++), ch);
                else if (ext && i < 3) wr8(m, psp, (uint16_t)(base + 9 + i++), ch);
            }
        }
    }

    CPU *c = &m->cpu;
    if (is_exe) {
        uint16_t load = (uint16_t)(psp + 0x10), cs, ip, ss, sp;
        uint32_t len = load_image(m, data, size, load, load, &cs, &ip, &ss, &sp);
        c->s[SS] = ss; CPU_W(c, SP) = sp; c->s[CS] = cs; c->ip = ip;
        machine_logf(m, 0, "loaded %s: %u bytes at %04X, entry %04X:%04X, PSP %04X, block %04X paras\n", full, len, load, cs, ip, psp, blk);
    } else {
        memcpy(m->mem + (uint32_t)psp * 16 + 0x100, data, (size_t)size);
        c->s[CS] = c->s[SS] = psp; c->ip = 0x100; CPU_W(c, SP) = 0xFFFE;
        wr16(m, psp, 0xFFFE, 0);
        machine_logf(m, 0, "loaded %s: PSP %04X (COM), block %04X paras\n", full, psp, blk);
    }
    free(data);
    if (GAME.program_loaded) { GAME.program_loaded(m, b, (uint16_t)(psp + 0x10)); m->cpu.stop = 1; }   /* its hooks from the next instruction on */
    c->s[DS] = c->s[ES] = psp;
    CPU_W(c, AX) = 0; CPU_W(c, BX) = 0; CPU_W(c, CX) = 0xFF; CPU_W(c, DX) = psp;
    CPU_W(c, BP) = 0x091C; CPU_W(c, SI) = c->ip; CPU_W(c, DI) = CPU_W(c, SP);
    m->psp_seg = psp; m->env_seg = env;
    m->dta_seg = psp; m->dta_off = 0x80;
    *err = 0;
    return psp;
}

/* end the current program; keep_paras > 0: stay resident with that many paragraphs */
static void terminate(Machine *m, int code, int keep_paras) {
    CPU *c = &m->cpu;
    uint16_t psp = m->psp_seg;
    if (!m->nprocs) {
        m->exited = 1; m->exit_code = code;
        machine_logf(m, 0, "program exited with code %d%s\n", code, keep_paras ? " (resident)" : "");
        c->halted = 1; c->fl &= ~F_IF;
        return;
    }
    machine_logf(m, 0, "program (PSP %04X) exited with code %d%s\n", psp, code, keep_paras ? " (resident)" : "");
    Proc *p = &m->procs[--m->nprocs];
    /* restore the vectors 22h-24h from the child's PSP */
    for (int v = 0; v < 3; v++) {
        wr16(m, 0, (uint16_t)((0x22 + v) * 4), rd16(m, psp, (uint16_t)(0x0A + v * 4)));
        wr16(m, 0, (uint16_t)((0x22 + v) * 4 + 2), rd16(m, psp, (uint16_t)(0x0C + v * 4)));
    }
    if (keep_paras) {
        uint16_t maxp; mcb_resize(m, psp, (uint16_t)keep_paras, &maxp);
    } else {
        for (int h = 5; h < MAX_FILES; h++) if (m->files[h].used && m->files[h].owner == psp) { m->files[h].refs = 1; file_close(m, h); }
        mcb_free_owner(m, psp);
    }
    m->psp_seg = p->psp; m->env_seg = rd16(m, p->psp, 0x2C);
    m->dta_seg = p->psp; m->dta_off = 0x80;
    m->child_exit = (uint16_t)((keep_paras ? 0x0300 : 0) | (code & 0xFF));
    /* back into the parent's INT 21h call (the IRET of the ROM stub), with
     * its registers */
    for (int i = 0; i < 8; i++) if (i != SP) CPU_W(c, i) = p->regs[i];
    c->s[DS] = p->ds; c->s[ES] = p->es;
    c->s[SS] = p->ret_ss; CPU_W(c, SP) = p->ret_sp;
    c->s[CS] = ROM_SEG; c->ip = (uint16_t)(0x21 * 4 + 2);
    set_cf(m, 0);
}

static void dos_exec(Machine *m) {
    CPU *c = &m->cpu;
    char path[260];
    read_asciiz(m, c->s[DS], R(DX), path, sizeof path);
    uint16_t pb_s = c->s[ES], pb_o = R(BX);
    machine_logf(m, 0, "EXEC '%s' AL=%d\n", path, AL);
    if (AL == 3) { /* load an overlay: segment and relocation factor in the parameter block */
        long size; char full[300];
        uint8_t *data = read_whole(m, path, &size, full, sizeof full);
        if (!data) { dos_error(m, 2); return; }
        load_image(m, data, size, rd16(m, pb_s, pb_o), rd16(m, pb_s, (uint16_t)(pb_o + 2)), NULL, NULL, NULL, NULL);
        free(data);
        return;
    }
    if (AL != 0) { dos_error(m, 1); return; }
    if (m->nprocs >= MAX_PROCS) { dos_error(m, 8); return; }
    uint16_t env = rd16(m, pb_s, pb_o);
    uint16_t ct_o = rd16(m, pb_s, (uint16_t)(pb_o + 2)), ct_s = rd16(m, pb_s, (uint16_t)(pb_o + 4));
    uint8_t tail[128]; int tl = rd8(m, ct_s, ct_o);
    if (tl > 126) tl = 126;
    for (int i = 0; i < tl; i++) tail[i] = rd8(m, ct_s, (uint16_t)(ct_o + 1 + i));
    if (!env) env = rd16(m, m->psp_seg, 0x2C);
    machine_logf(m, 1, "EXEC tail '%.*s'\n", tl, (const char *)tail);
    Proc *p = &m->procs[m->nprocs];
    p->psp = m->psp_seg; p->ret_ss = c->s[SS]; p->ret_sp = CPU_W(c, SP);
    for (int i = 0; i < 8; i++) p->regs[i] = CPU_W(c, i);
    p->ds = c->s[DS]; p->es = c->s[ES];
    uint16_t sreg[8], sseg[sizeof c->s / sizeof c->s[0]], sip = c->ip; uint32_t sfl = c->fl;
    for (int i = 0; i < 8; i++) sreg[i] = CPU_W(c, i);
    memcpy(sseg, c->s, sizeof sseg);
    uint16_t sdta_s = m->dta_seg, sdta_o = m->dta_off, senv = m->env_seg;
    int err;
    uint16_t psp = create_process(m, path, tail, tl, env, m->psp_seg, &err);
    if (!psp) {
        for (int i = 0; i < 8; i++) CPU_W(c, i) = sreg[i];
        memcpy(c->s, sseg, sizeof sseg); c->ip = sip; c->fl = sfl;
        m->dta_seg = sdta_s; m->dta_off = sdta_o; m->env_seg = senv;
        machine_logf(m, 0, "EXEC '%s' failed: error %d\n", path, err);
        dos_error(m, (uint16_t)err);
        return;
    }
    m->nprocs++;
    c->fl = 0x0202;
}

static int drive_arg(Machine *m, uint8_t dl) { return dl ? dl - 1 : m->cur_drive; }

/* ----------------------------------------------------------- INT 21h */
static void int21(Machine *m) {
    CPU *c = &m->cpu;
    uint8_t ah = AHr;
    if (ah != 0x2C && ah != 0x2A && ah != 0x0B && ah != 0x06) m->dos_calls++;
    machine_logf(m, 3, "int21 AX=%04X BX=%04X CX=%04X DX=%04X DS=%04X ES=%04X\n", R(AX), R(BX), R(CX), R(DX), c->s[DS], c->s[ES]);
    char path[260];
    set_cf(m, 0);
    switch (ah) {
    case 0x01: case 0x07: case 0x08: {
        int ch = dos_getch(m);
        if (ch < 0) { m->kb_wait_us = m->time_us; block_retry(m); return; }
        setAL(c, (uint8_t)ch);
        break;
    }
    case 0x02: tty_out(m, DLr, 7); break;
    case 0x06:
        if (DLr == 0xFF) {
            int ch = dos_getch(m);
            if (ch < 0) { setAL(c, 0); stack_flag(m, F_ZF, 1); }
            else { setAL(c, (uint8_t)ch); stack_flag(m, F_ZF, 0); }
        } else tty_out(m, DLr, 7);
        break;
    case 0x09: {
        for (uint16_t o = R(DX);; o++) {
            uint8_t ch = rd8(m, c->s[DS], o);
            if (ch == '$') break;
            tty_out(m, ch, 7);
            if (m->log_level < 1) fputc(ch, stderr);
        }
        break;
    }
    case 0x0B: {
        uint16_t head = rd16(m, 0x40, 0x1A), tail = rd16(m, 0x40, 0x1C);
        setAL(c, (head == tail && !m->dos_ext_pending) ? 0 : 0xFF);
        break;
    }
    case 0x0C: {
        wr16(m, 0x40, 0x1A, rd16(m, 0x40, 0x1C));
        m->dos_ext_pending = 0;
        uint8_t f = AL;
        if (f == 1 || f == 6 || f == 7 || f == 8 || f == 0x0A) { setAH(c, f); int21(m); }
        break;
    }
    case 0x0D: break;
    case 0x11: case 0x12: setAL(c, fcb_find(m, ah == 0x12) ? 0xFF : 0); break;
    case 0x0E: if (drive_ok(m, DLr)) m->cur_drive = DLr; setAL(c, 26); break;
    case 0x19: setAL(c, (uint8_t)m->cur_drive); break;
    case 0x1B: case 0x1C: /* allocation info: 4 sectors/cluster, 512 bytes, plenty of clusters */
        setAL(c, 4); R(CX) = 512; R(DX) = 0xFFF0;
        c->s[DS] = ROM_SEG; R(BX) = 0x0440; /* media id byte in ROM */
        break;
    case 0x1A: m->dta_seg = c->s[DS]; m->dta_off = R(DX); break;
    case 0x25: wr16(m, 0, (uint16_t)(AL * 4), R(DX)); wr16(m, 0, (uint16_t)(AL * 4 + 2), c->s[DS]);
        machine_logf(m, 1, "set vector %02X -> %04X:%04X\n", AL, c->s[DS], R(DX));
        break;
    case 0x2A: {
        time_t t = (time_t)machine_clock(m); const struct tm *tm = clock_tm(t);
        R(CX) = (uint16_t)(tm->tm_year + 1900); setDH(c, (uint8_t)(tm->tm_mon + 1)); setDL(c, (uint8_t)tm->tm_mday); setAL(c, (uint8_t)tm->tm_wday);
        break;
    }
    case 0x2B: case 0x2D: setAL(c, 0); break;
    case 0x2C: {
        /* the time of day follows the emulated clock (started at the real time
         * of day), so that a program that times itself with it sees the seconds
         * and the hundredths move together, as on a real PC */
        double now = machine_clock(m);
        time_t t = (time_t)now; const struct tm *tm = clock_tm(t);
        setCH(c, (uint8_t)tm->tm_hour); setCL(c, (uint8_t)tm->tm_min); setDH(c, (uint8_t)tm->tm_sec);
        setDL(c, (uint8_t)((uint64_t)((now - (double)t) * 100.0) % 100));
        break;
    }
    case 0x2F: c->s[ES] = m->dta_seg; R(BX) = m->dta_off; break;
    case 0x30: R(AX) = 0x0005; R(BX) = 0; R(CX) = 0; break;   /* DOS 5.0 */
    case 0x31: terminate(m, AL, R(DX) < 6 ? 6 : R(DX)); break;
    case 0x33: if (AL == 0 || AL == 2) setDL(c, 0); else if (AL == 5) setDL(c, 3); else if (AL == 6) { R(BX) = 0x0005; R(DX) = 0; } break;
    case 0x35: R(BX) = rd16(m, 0, (uint16_t)(AL * 4)); c->s[ES] = rd16(m, 0, (uint16_t)(AL * 4 + 2)); break;
    case 0x36: {
        int d = drive_arg(m, DLr);
        if (!drive_ok(m, d)) R(AX) = 0xFFFF;
        else if (d == m->cd_drive) { R(AX) = 1; R(BX) = 0; R(CX) = 2048; R(DX) = 0xFFFF; }
        else { R(AX) = 32; R(BX) = 0x4000; R(CX) = 512; R(DX) = 0xFFFF; }
        break;
    }
    case 0x37: if (AL == 0) setDL(c, '/'); break;
    case 0x38: {
        /* country info: US defaults */
        uint8_t info[34] = {0};
        info[2] = '$'; info[4] = ','; info[6] = '.'; info[8] = '-'; info[10] = ':'; info[15] = 2;
        for (int i = 0; i < 34; i++) wr8(m, c->s[DS], (uint16_t)(R(DX) + i), info[i]);
        R(BX) = 1;
        break;
    }
    case 0x39: case 0x3A: case 0x3B: {
        read_asciiz(m, c->s[DS], R(DX), path, sizeof path);
        int drive; char canon[260];
        if (dos_canon(m, path, &drive, canon, sizeof canon)) { dos_error(m, 3); break; }
        if (drive == m->cd_drive) {
            if (ah != 0x3B) { dos_error(m, 5); break; }
            int e = iso_find(&m->iso, canon);
            if (e == -1 || (e >= 0 && !m->iso.e[e].isdir)) { dos_error(m, 3); break; }
            snprintf(m->cwd[drive], sizeof m->cwd[drive], "%s", canon);
            break;
        }
        char host[1400]; int exists;
        if (ah == 0x39) {
            if (dos_host_path(m, canon, host, sizeof host, &exists) == 0 && exists) { dos_error(m, 5); break; }
            if (dos_host_path_w(m, canon, host, sizeof host, &exists)) { dos_error(m, 3); break; }
            if (mkdir_host(host)) dos_error(m, 5);
            break;
        }
        if (dos_host_path(m, canon, host, sizeof host, &exists)) { dos_error(m, 3); break; }
        if (ah == 0x3A) { dos_error(m, 5); break; }
        struct stat st;
        if (canon[0] && (!exists || stat(host, &st) || !S_ISDIR(st.st_mode))) { dos_error(m, 3); break; }
        snprintf(m->cwd[drive], sizeof m->cwd[drive], "%s", canon);
        machine_logf(m, 1, "chdir %c:\\%s\n", 'A' + drive, canon);
        break;
    }
    case 0x3C: case 0x3D: case 0x5B: {
        read_asciiz(m, c->s[DS], R(DX), path, sizeof path);
        int h = file_open(m, path, ah == 0x3D ? (AL & 7) : 2, ah != 0x3D, ah == 0x5B);
        if (h < 0) { dos_error(m, (uint16_t)-h); break; }
        R(AX) = (uint16_t)h;
        if (GAME.file_event) GAME.file_event(m, ah == 0x3D ? FILE_OPENED : FILE_CREATED, path, 0, 0);
        break;
    }
    case 0x6C: { /* extended open/create */
        read_asciiz(m, c->s[DS], R(SI), path, sizeof path);
        int action = R(DX);
        int h = file_open(m, path, BLr & 7, 0, 0);
        int how = 1;
        if (h >= 0) {
            if ((action & 0x0F) == 0) { file_close(m, h); dos_error(m, 80); break; }
            if ((action & 0x0F) == 2) { file_close(m, h); h = file_open(m, path, 2, 1, 0); how = 3; }
        } else if (h == -2 && (action & 0xF0) == 0x10) { h = file_open(m, path, 2, 1, 0); how = 2; }
        if (h < 0) { dos_error(m, (uint16_t)-h); break; }
        R(AX) = (uint16_t)h; R(CX) = (uint16_t)how;
        if (GAME.file_event) GAME.file_event(m, how == 1 ? FILE_OPENED : FILE_CREATED, path, 0, 0);
        break;
    }
    case 0x3E: {
        int h = R(BX);
        if (h < 5) break;
        if (!file_get(m, h)) { dos_error(m, 6); break; }
        file_close(m, h);
        break;
    }
    case 0x3F: {
        int h = R(BX);
        uint16_t n = R(CX);
        if (h == 0) { /* stdin: return nothing */ R(AX) = 0; break; }
        DosFile *f = file_get(m, h);
        if (!f) { dos_error(m, 6); break; }
        if (f->device) { R(AX) = 0; break; }
        static uint8_t buf[65536];
        uint32_t got;
        if (f->iso_entry >= 0) { got = iso_read(&m->iso, f->iso_entry, f->pos, buf, n); f->pos += got; }
        else got = (uint32_t)fread(buf, 1, n, f->f);
        for (uint32_t i = 0; i < got; i++) wr8(m, c->s[DS], (uint16_t)(R(DX) + i), buf[i]);
        machine_logf(m, 2, "read h%d %u -> %u\n", h, n, (unsigned)got);
        R(AX) = (uint16_t)got;
        f->nread += got;
        if (GAME.file_event) GAME.file_event(m, FILE_READ, f->dosname, n, (unsigned)got);
        break;
    }
    case 0x40: {
        int h = R(BX);
        uint16_t n = R(CX);
        if (h == 1 || h == 2) {
            for (uint16_t i = 0; i < n; i++) { uint8_t ch = rd8(m, c->s[DS], (uint16_t)(R(DX) + i)); tty_out(m, ch, 7); fputc(ch, stderr); }
            R(AX) = n; break;
        }
        if (h < 5) { R(AX) = n; break; }
        DosFile *f = file_get(m, h);
        if (!f) { dos_error(m, 6); break; }
        if (f->device) { R(AX) = n; break; }
        if (f->iso_entry >= 0) { dos_error(m, 5); break; }
        if (f->cow && file_cow(m, f)) { dos_error(m, 5); break; }
        if (n == 0) {
            /* truncate at current position */
            long pos = ftell(f->f);
            fflush(f->f);
#ifdef _WIN32
            _chsize(_fileno(f->f), pos);
#else
            if (ftruncate(fileno(f->f), pos)) {}
#endif
            R(AX) = 0; break;
        }
        static uint8_t buf[65536];
        for (uint16_t i = 0; i < n; i++) buf[i] = rd8(m, c->s[DS], (uint16_t)(R(DX) + i));
        size_t put = fwrite(buf, 1, n, f->f);
        fflush(f->f);
        R(AX) = (uint16_t)put;
        f->nwritten += (uint32_t)put;
        if (GAME.file_event) GAME.file_event(m, FILE_WRITTEN, f->dosname, n, (unsigned)put);
        break;
    }
    case 0x41: {
        read_asciiz(m, c->s[DS], R(DX), path, sizeof path);
        int drive; char canon[260], host[1400]; int exists;
        if (dos_canon(m, path, &drive, canon, sizeof canon)) { dos_error(m, 3); break; }
        if (drive == m->cd_drive) { dos_error(m, 5); break; }
        if (dos_host_path(m, canon, host, sizeof host, &exists) || !exists) { dos_error(m, 2); break; }
        if (remove(host)) dos_error(m, 5);
        break;
    }
    case 0x42: {
        int h = R(BX);
        DosFile *f = file_get(m, h);
        if (!f) { if (h < 5) { R(AX) = 0; R(DX) = 0; break; } dos_error(m, 6); break; }
        int32_t off = (int32_t)(((uint32_t)R(CX) << 16) | R(DX));
        long pos;
        if (f->device) pos = 0;
        else if (f->iso_entry >= 0) {
            int64_t base = AL == 0 ? 0 : (AL == 1 ? f->pos : m->iso.e[f->iso_entry].size);
            int64_t np = base + off;
            if (np < 0) { dos_error(m, 25); break; }
            f->pos = (uint32_t)np; pos = (long)np;
        } else {
            int wh = AL == 0 ? SEEK_SET : (AL == 1 ? SEEK_CUR : SEEK_END);
            if (fseek(f->f, off, wh)) { dos_error(m, 25); break; }
            pos = ftell(f->f);
        }
        R(AX) = (uint16_t)pos; R(DX) = (uint16_t)((uint32_t)pos >> 16);
        break;
    }
    case 0x43: {
        read_asciiz(m, c->s[DS], R(DX), path, sizeof path);
        int drive; char canon[260];
        if (dos_canon(m, path, &drive, canon, sizeof canon)) { dos_error(m, 3); break; }
        if (drive == m->cd_drive) {
            int e = iso_find(&m->iso, canon);
            if (e == -1) { dos_error(m, 2); break; }
            if (AL == 0) R(CX) = (e == -2 || m->iso.e[e].isdir) ? 0x10 : 0x01;
            else dos_error(m, 5);
            break;
        }
        char host[1400]; int exists;
        if (dos_host_path(m, canon, host, sizeof host, &exists) || !exists) { dos_error(m, 2); break; }
        if (AL == 0) { struct stat st; stat(host, &st); R(CX) = S_ISDIR(st.st_mode) ? 0x10 : 0x20; }
        break;
    }
    case 0x44:
        switch (AL) {
        case 0x00: {
            int h = R(BX);
            DosFile *f = file_get(m, h);
            uint16_t info;
            if (h < 5 && !f) info = (uint16_t)(h == 0 ? 0x80D3 : (h <= 2 ? 0x80D3 : 0x80C0));
            else if (!f) { dos_error(m, 6); break; }
            else if (f->device) info = 0x80C0;
            else info = (uint16_t)((f->name[0] - 'A') & 0x1F);
            R(DX) = info; R(AX) = info;
            break;
        }
        case 0x01: break;
        case 0x02: { /* read from a device driver: EMMXXXX0 */
            DosFile *f = file_get(m, R(BX));
            if (f && f->device && strstr(f->name, "EMMXXXX0")) {
                for (int i = 0; i < R(CX); i++) wr8(m, c->s[DS], (uint16_t)(R(DX) + i), 0);
                R(AX) = R(CX);
            } else dos_error(m, 1);
            break;
        }
        case 0x06: setAL(c, 0xFF); break;
        case 0x07: setAL(c, 0xFF); break;
        case 0x08: R(AX) = drive_arg(m, BLr) == m->cd_drive && m->have_iso ? 0 : 1; break;
        case 0x09: R(DX) = drive_arg(m, BLr) == m->cd_drive && m->have_iso ? 0x1000 : 0; break;
        case 0x0E: setAL(c, 0); break;
        default: dos_error(m, 1); break;
        }
        break;
    case 0x45: case 0x46: {
        int h = R(BX);
        DosFile *f = file_get(m, h);
        if (h < 5 && !f) { R(AX) = (uint16_t)h; break; }
        if (!f) { dos_error(m, 6); break; }
        int nh = ah == 0x45 ? file_alloc(m) : R(CX);
        if (nh < 0 || nh >= MAX_FILES) { dos_error(m, 4); break; }
        if (ah == 0x46 && m->files[nh].used) file_close(m, nh);
        /* a duplicate handle has its own position on the host: reopen */
        DosFile *n = &m->files[nh];
        *n = *f; n->refs = 1;
        if (f->f) {
            int drive; char canon[260], host[1400]; int exists;
            dos_canon(m, f->name, &drive, canon, sizeof canon);
            dos_host_path(m, canon, host, sizeof host, &exists);
            n->f = f->cow ? NULL : fopen(host, "r+b");
            if (!n->f) n->f = fopen(host, "rb");
            if (!n->f) { memset(n, 0, sizeof *n); dos_error(m, 4); break; }
            fseek(n->f, ftell(f->f), SEEK_SET);
        }
        R(AX) = (uint16_t)nh;
        break;
    }
    case 0x47: {
        int d = drive_arg(m, DLr);
        if (!drive_ok(m, d)) { dos_error(m, 15); break; }
        const char *s = m->cwd[d];
        for (size_t i = 0; i <= strlen(s); i++) wr8(m, c->s[DS], (uint16_t)(R(SI) + i), (uint8_t)s[i]);
        R(AX) = 0x0100;
        break;
    }
    case 0x48: {
        uint16_t largest;
        uint16_t seg = mcb_alloc(m, R(BX), m->psp_seg, &largest);
        machine_logf(m, 1, "alloc %04X paras -> %04X (largest %04X)\n", R(BX), seg, largest);
        if (!seg) { R(BX) = largest; dos_error(m, 8); break; }
        R(AX) = seg;
        break;
    }
    case 0x49:
        machine_logf(m, 1, "free %04X\n", c->s[ES]);
        if (mcb_free(m, c->s[ES])) dos_error(m, 9);
        break;
    case 0x4A: {
        uint16_t maxp = 0;
        int rc = mcb_resize(m, c->s[ES], R(BX), &maxp);
        machine_logf(m, 1, "resize %04X to %04X paras -> rc %d (max %04X)\n", c->s[ES], R(BX), rc, maxp);
        if (rc) { R(BX) = maxp; dos_error(m, (uint16_t)rc); }
        break;
    }
    case 0x4B: dos_exec(m); break;
    case 0x00: terminate(m, 0, 0); break;
    case 0x4C: terminate(m, AL, 0); break;
    case 0x4D: R(AX) = m->child_exit; break;
    case 0x4E: case 0x4F: {
        if (ah == 0x4E) {
            read_asciiz(m, c->s[DS], R(DX), path, sizeof path);
            int drive; char canon[260];
            if (dos_canon(m, path, &drive, canon, sizeof canon)) { dos_error(m, 3); break; }
            char *bs = strrchr(canon, '\\');
            if (bs) { *bs = 0; snprintf(m->find_pattern, sizeof m->find_pattern, "%s", bs + 1); snprintf(m->find_dir, sizeof m->find_dir, "%s", canon); }
            else { snprintf(m->find_pattern, sizeof m->find_pattern, "%s", canon); m->find_dir[0] = 0; }
            m->find_drive = drive;
            m->find_index = 0;
            m->find_attr = CLr;
        }
        int rc = find_next(m);
        machine_logf(m, 1, "find%s '%s' in '%s' -> %d\n", ah == 0x4E ? "first" : "next", m->find_pattern, m->find_dir, rc);
        if (rc) dos_error(m, (uint16_t)(ah == 0x4E ? (rc == 3 ? 3 : 2) : 18));
        break;
    }
    case 0x50: m->psp_seg = R(BX); break;
    case 0x51: case 0x62: R(BX) = m->psp_seg; break;
    case 0x52: c->s[ES] = ROM_SEG; R(BX) = 0x0600; break;   /* list of lists: a dummy */
    case 0x54: setAL(c, 0); break;
    case 0x56: {
        char p2[260], h1[1400], h2[1400]; int d1, d2, ex; char c1[260], c2[260];
        read_asciiz(m, c->s[DS], R(DX), path, sizeof path);
        read_asciiz(m, c->s[ES], R(DI), p2, sizeof p2);
        if (dos_canon(m, path, &d1, c1, sizeof c1) || dos_canon(m, p2, &d2, c2, sizeof c2) || d1 != 2 || d2 != 2) { dos_error(m, 5); break; }
        if (dos_host_path(m, c1, h1, sizeof h1, &ex) || !ex) { dos_error(m, 2); break; }
        if (dos_host_path_w(m, c2, h2, sizeof h2, &ex)) { dos_error(m, 3); break; }
        if (m->overlay[0] && !in_overlay(m, h1)) { if (copy_file(h1, h2)) dos_error(m, 5); }
        else if (rename(h1, h2)) dos_error(m, 5);
        break;
    }
    case 0x57:
        if (AL == 0) { R(CX) = 0; R(DX) = 0x1721; }
        break;
    case 0x58: if (AL == 0) R(AX) = 0; break;
    case 0x59: R(AX) = m->last_error; R(BX) = 0x0101; setCH(c, 1); break;
    case 0x29: setAL(c, 0); break; /* parse filename into FCB: minimal */
    case 0x60: { /* truename */
        read_asciiz(m, c->s[DS], R(SI), path, sizeof path);
        int drive; char canon[260];
        if (dos_canon(m, path, &drive, canon, sizeof canon)) { dos_error(m, 3); break; }
        char out[300]; snprintf(out, sizeof out, "%c:\\%s", 'A' + drive, canon);
        for (size_t i = 0; i <= strlen(out); i++) wr8(m, c->s[ES], (uint16_t)(R(DI) + i), (uint8_t)out[i]);
        break;
    }
    case 0x63: case 0x65: case 0x66: case 0x67: case 0x68: case 0x69: dos_error(m, 1); break;
    default:
        machine_logf(m, 0, "int21 AH=%02X unhandled (AX=%04X)\n", ah, R(AX));
        dos_error(m, 1);
        break;
    }
}

/* ----------------------------------------------------------- INT 2Fh (MSCDEX and others) */
static void int2f(Machine *m) {
    CPU *c = &m->cpu;
    if (AHr == 0x15 && m->have_iso) {
        switch (R(AX)) {
        case 0x1500: R(BX) = 1; R(CX) = (uint16_t)m->cd_drive; break;
        case 0x150B: R(AX) = CPU_W(c, CX) == m->cd_drive ? 0x5AD8 : 0; R(BX) = 0xADAD; break;
        case 0x150C: R(BX) = 0x0215; break;   /* MSCDEX 2.21 */
        case 0x150D: wr8(m, c->s[ES], R(BX), (uint8_t)m->cd_drive); break;
        case 0x1501: /* drive device list: subunit 0, a dummy header */
            wr8(m, c->s[ES], R(BX), 0); wr16(m, c->s[ES], (uint16_t)(R(BX) + 1), 0x0600); wr16(m, c->s[ES], (uint16_t)(R(BX) + 3), ROM_SEG);
            break;
        case 0x1510: { /* device request: "done" for everything */
            uint16_t s = c->s[ES], o = R(BX);
            machine_logf(m, 1, "MSCDEX device request %02X\n", rd8(m, s, (uint16_t)(o + 2)));
            wr16(m, s, (uint16_t)(o + 3), 0x0100);
            break;
        }
        default: machine_logf(m, 0, "MSCDEX AX=%04X unhandled\n", R(AX)); break;
        }
        return;
    }
    if (R(AX) == 0x1600) setAL(c, 0);
    else if (R(AX) == 0x4300) setAL(c, 0);
}

/* ----------------------------------------------------------- misc INTs */
static void int15(Machine *m) {
    CPU *c = &m->cpu;
    switch (AHr) {
    case 0x84:
        if (R(DX) == 0) {
            uint8_t v = 0xF0;
            for (int b = 0; b < 4; b++) if (m->joy_buttons & (1 << b)) v &= (uint8_t)~(0x10 << b);
            setAL(c, v);
        } else {
            R(AX) = (uint16_t)((m->joy_axis[0] + 1) * 127); R(BX) = (uint16_t)((m->joy_axis[1] + 1) * 127);
            R(CX) = 0; R(DX) = 0;
        }
        break;
    case 0x86: break;
    case 0x88: R(AX) = 0; break;
    case 0x4F: set_cf(m, 1); return;
    case 0x90: case 0x91: setAH(c, 0); break;
    default: setAH(c, 0x86); set_cf(m, 1); return;
    }
    set_cf(m, 0);
}

static void int1a(Machine *m) {
    CPU *c = &m->cpu;
    switch (AHr) {
    case 0x00: R(CX) = rd16(m, 0x40, 0x6E); R(DX) = rd16(m, 0x40, 0x6C); setAL(c, rd8(m, 0x40, 0x70)); wr8(m, 0x40, 0x70, 0); break;
    case 0x01: wr16(m, 0x40, 0x6E, R(CX)); wr16(m, 0x40, 0x6C, R(DX)); break;
    case 0x02: case 0x04: {
        time_t t = (time_t)machine_clock(m); const struct tm *tm = clock_tm(t);
#define BCD(x) (uint8_t)((((x) / 10) << 4) | ((x) % 10))
        if (AHr == 2) { setCH(c, BCD(tm->tm_hour)); setCL(c, BCD(tm->tm_min)); setDH(c, BCD(tm->tm_sec)); setDL(c, 0); }
        else { setCH(c, BCD((tm->tm_year + 1900) / 100)); setCL(c, BCD(tm->tm_year % 100)); setDH(c, BCD(tm->tm_mon + 1)); setDL(c, BCD(tm->tm_mday)); }
        set_cf(m, 0);
        break;
    }
    default: break;
    }
}

static void hle_dispatch(void *host, CPU *c, uint8_t num) {
    Machine *m = host;
    m->int_count[num]++;
    if (num >= 0xE0 && num < 0xF0 && GAME.trap) { GAME.trap(m, num - 0xE0); return; }
    uint16_t ax = R(AX);
    switch (num) {
    case 0x08: { /* BIOS timer tick */
        uint32_t t = (uint32_t)rd16(m, 0x40, 0x6C) | ((uint32_t)rd16(m, 0x40, 0x6E) << 16);
        t++;
        if (t >= 0x1800B0) { t = 0; wr8(m, 0x40, 0x70, 1); }
        wr16(m, 0x40, 0x6C, (uint16_t)t); wr16(m, 0x40, 0x6E, (uint16_t)(t >> 16));
        break;
    }
    case 0x09: bios_kbd_irq(m); break;
    case 0x10: int10(m); break;
    case 0x11: R(AX) = rd16(m, 0x40, 0x10); break;
    case 0x12: R(AX) = 640; break;
    case 0x13: if (AHr == 0) { setAH(c, 0); set_cf(m, 0); } else { setAH(c, 1); set_cf(m, 1); } break;
    case 0x14: case 0x17: setAH(c, 0); break;
    case 0x15: int15(m); break;
    case 0x16: int16(m); break;
    case 0x1A: int1a(m); break;
    case 0x20: terminate(m, 0, 0); break;
    case 0x21: int21(m); break;
    case 0x27: terminate(m, 0, (R(DX) + 15) / 16); break;
    case 0x2F: int2f(m); break;
    case 0x33: int33(m); break;
    case 0x67: if (m->ems_on) ems_int67(m); break;
    case 0xF0: mouse_cb_enter(m); break;
    case 0xF1: m->mouse_cb_busy = 0; break;
    case 0x00: machine_logf(m, 0, "divide error at %04X:%04X\n", rd16(m, c->s[SS], (uint16_t)(CPU_W(c, SP) + 2)), rd16(m, c->s[SS], CPU_W(c, SP))); break;
    case 0x06: machine_logf(m, 0, "invalid opcode at %04X:%04X\n", rd16(m, c->s[SS], (uint16_t)(CPU_W(c, SP) + 2)), rd16(m, c->s[SS], CPU_W(c, SP))); m->exited = 1; c->halted = 1; break;
    default:
        machine_logf(m, 1, "unhandled int %02X AX=%04X\n", num, R(AX));
        break;
    }
    if (GAME.int_event && (num == 0x10 || num == 0x21 || num == 0x33)) GAME.int_event(m, num, ax);
}

/* ----------------------------------------------------------- init/load */
void hle_init(Machine *m) {
    CPU *c = &m->cpu;
    c->hle = hle_dispatch;
    uint8_t *rom = m->mem + 0xF0000;
    for (int n = 0; n < 256; n++) {
        rom[n * 4] = 0xF1; rom[n * 4 + 1] = (uint8_t)n; rom[n * 4 + 2] = 0xCF; rom[n * 4 + 3] = 0x90;
        uint16_t off = (uint16_t)(n * 4);
        if (n == 0x08) off = STUB_TICK;
        else if (n == 0x09) off = STUB_KBD;
        else if (n == 0x74) off = STUB_MOUSE;
        else if ((n >= 0x0A && n <= 0x0F) || (n >= 0x70 && n <= 0x77)) off = STUB_EOI;
        else if (n == 0x1C || n == 0x1B || n == 0x22 || n == 0x23 || n == 0x24 || n == 0x67 || (n >= 0x34 && n <= 0x3F) || n == 0x05) off = STUB_IRET;
        wr16(m, 0, (uint16_t)(n * 4), off);
        wr16(m, 0, (uint16_t)(n * 4 + 2), ROM_SEG);
    }
    static const uint8_t tick[] = {0xF1, 0x08, 0xCD, 0x1C, 0x50, 0xB0, 0x20, 0xE6, 0x20, 0x58, 0xCF};
    static const uint8_t kbd[] = {0xF1, 0x09, 0x50, 0xB0, 0x20, 0xE6, 0x20, 0x58, 0xCF};
    static const uint8_t eoi[] = {0x50, 0xB0, 0x20, 0xE6, 0x20, 0x58, 0xCF};
    /* mouse event handler caller: pusha, push ds/es, load the registers,
     * call far [cs:MOUSE_PTR], done, pop, iret (an 80186 PUSHA/POPA: the
     * 8086 model has its own sequence) */
    static const uint8_t mouse186[] = {0x60, 0x1E, 0x06, 0xF1, 0xF0, 0x2E, 0xFF, 0x1E, MOUSE_PTR & 0xFF, MOUSE_PTR >> 8,
                                       0xF1, 0xF1, 0x07, 0x1F, 0x61, 0xCF};
    static const uint8_t mouse86[] = {0x50, 0x53, 0x51, 0x52, 0x56, 0x57, 0x55, 0x1E, 0x06, 0xF1, 0xF0,
                                      0x2E, 0xFF, 0x1E, MOUSE_PTR & 0xFF, MOUSE_PTR >> 8,
                                      0xF1, 0xF1, 0x07, 0x1F, 0x5D, 0x5F, 0x5E, 0x5A, 0x59, 0x5B, 0x58, 0xCF};
    memcpy(rom + STUB_TICK, tick, sizeof tick);
    memcpy(rom + STUB_KBD, kbd, sizeof kbd);
    memcpy(rom + STUB_EOI, eoi, sizeof eoi);
#ifndef CORE_CPU386
    if (GAME.cpu_model == CPU_8086) memcpy(rom + STUB_MOUSE, mouse86, sizeof mouse86);
    else
#endif
    memcpy(rom + STUB_MOUSE, mouse186, sizeof mouse186);
    (void)mouse86;
    rom[STUB_IRET] = 0xCF;
    rom[0x0440] = 0xF8; /* media descriptor: fixed disk */
    memcpy(rom + FONT_OFF, machine_font8x8(), 128 * 8);
    memcpy(rom + 0xF000, machine_font8x8() + 128 * 8, 128 * 8);
    wr16(m, 0, 0x1F * 4, 0xF000); wr16(m, 0, 0x1F * 4 + 2, ROM_SEG);
    memcpy(rom + 0xFFF5, "01/01/92", 8);
    rom[0xFFFE] = 0xFC;
    /* BIOS data area */
#ifdef CORE_CPU386
    wr16(m, 0x40, 0x10, 0x0063 | 0x0020 | 0x0002); /* 1 floppy, mouse, 80x25 colour, maths coprocessor (the 386 interpreter has the x87) */
#else
    wr16(m, 0x40, 0x10, 0x0063 | 0x0020); /* 1 floppy, mouse, 80x25 colour */
#endif
    wr16(m, 0x40, 0x13, 640);
    {   /* the BIOS tick count starts at the time of day, like on a real PC; from
         * then on only the emulated timer interrupt advances it */
        time_t t = (time_t)machine_clock(m); const struct tm *tm = clock_tm(t);
        double sec = tm->tm_hour * 3600.0 + tm->tm_min * 60.0 + tm->tm_sec + (machine_clock(m) - (double)t);
        uint32_t ticks = (uint32_t)(sec * 1193182.0 / 65536.0);
        if (ticks >= 0x1800B0) ticks = 0x1800AF;
        wr16(m, 0x40, 0x6C, (uint16_t)ticks); wr16(m, 0x40, 0x6E, (uint16_t)(ticks >> 16));
    }
    wr16(m, 0x40, 0x1A, 0x1E); wr16(m, 0x40, 0x1C, 0x1E);
    wr16(m, 0x40, 0x80, 0x1E); wr16(m, 0x40, 0x82, 0x3E);
    wr8(m, 0x40, 0x49, 3); wr16(m, 0x40, 0x4A, 80);
    wr16(m, 0x40, 0x63, 0x3D4);
    wr8(m, 0x40, 0x84, 24);
    wr16(m, 0x40, 0x85, 8);
    wr8(m, 0x40, 0x96, 0x10); /* 101-key keyboard */
    /* memory arena, drives */
    mcb_set(m, MCB_FIRST, 'Z', 0, (uint16_t)(MEM_TOP - MCB_FIRST - 1));
    m->cur_drive = 2;
    m->cd_drive = 3;
    for (int d = 0; d < 26; d++) m->cwd[d][0] = 0;
}

int hle_load_program(Machine *m, const char *exe, const char *args) {
    char tail[128];
    snprintf(tail, sizeof tail, " %s", args ? args : "");
    int err;
    uint16_t psp = create_process(m, exe, (const uint8_t *)tail, (int)strlen(tail), 0, 0, &err);
    if (!psp) { machine_logf(m, 0, "cannot start %s (error %d)\n", exe, err); return -1; }
    m->cpu.fl = 0x0202;
    return 0;
}

void hle_destroy(Machine *m) {
    for (int i = 0; i < MAX_FILES; i++) if (m->files[i].used && m->files[i].f) fclose(m->files[i].f);
    memset(m->files, 0, sizeof m->files);
    if (m->have_iso) { iso_close(&m->iso); m->have_iso = 0; }
    for (int h = 0; h < EMS_HANDLES; h++) { free(m->ems_handle_map[h]); m->ems_handle_map[h] = NULL; }
    free(m->ems); m->ems = NULL;
    for (int p = 0; p < 4; p++) m->cpu.ems_win[p] = NULL;
}

/* ----------------------------------------------------------- DOS set-up (GAME.dos_setup) */
int machine_mount_cd(Machine *m, const char *image, int drive) {
    if (m->have_iso) { iso_close(&m->iso); m->have_iso = 0; }
    if (drive < 3 || drive > 25) drive = 3;
    m->cd_drive = drive;
    if (!image || iso_open(&m->iso, image)) { machine_logf(m, 0, "CD image %s cannot be read\n", image ? image : "(none)"); return -1; }
    m->have_iso = 1;
    machine_logf(m, 0, "CD image %s (%s) mounted as %c:\n", image, m->iso.label, 'A' + drive);
    return 0;
}

void machine_set_overlay(Machine *m, const char *dir) {
    snprintf(m->overlay, sizeof m->overlay, "%s", dir ? dir : "");
    if (m->overlay[0]) mkdir_host(m->overlay);
}

void machine_enable_ems(Machine *m) {
    if (m->ems_on) return;
    m->ems = calloc(EMS_PAGES, 16384);
    if (!m->ems) return;
    m->ems_on = 1;
    ems_init(m);
    /* the EMS manager: a device header with "EMMXXXX0" at offset 0Ah of the
     * segment INT 67h points into, as programs check */
    uint8_t *ems = m->mem + (uint32_t)EMS_SEG * 16;
    memcpy(ems + 0x0A, "EMMXXXX0", 8);
    ems[0x20] = 0xF1; ems[0x21] = 0x67; ems[0x22] = 0xCF;
    wr16(m, 0, 0x67 * 4, 0x0020); wr16(m, 0, 0x67 * 4 + 2, EMS_SEG);
}
