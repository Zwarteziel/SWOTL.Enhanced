/* SWOTL Enhanced - experimental high-resolution 3D view. GPL-3.0-or-later.
 *
 * Addresses below are offsets in the resident code segment of SWOTL.EXE of
 * the later release (LucasArts Air Combat Classics). They are only used after
 * the bytes at each of them have been checked. The first release (1991)
 * has the same code there, with its variables 24 bytes lower (see Vars). Notes on how they were found
 * are in the project documentation.
 *
 *   6667  projection: [22BA],[22BE],[22C2] -> screen x [22DE] (32 bit) and
 *         y [22E2] (32 bit, pointing up). Focal length 180 is loaded as an
 *         immediate at 6667 and 669B. Called from 663C, 8A88 and 8C68.
 *   7FB2  adds one polygon edge to the edge table of the scanline renderer;
 *         end points in [2366]/[2364], [23FF]/[23FD], [236A]/[2368],
 *         [236E]/[236C]; colour [23D9]; polygon number [252F].
 *   7621  scanline renderer: draws all edges added since the last call.
 *   7B42  draws one polygon directly (houses, bridges); vertex list (x32,
 *         y32) at DS:arg0, count = arg2 >> 4; at 7BBF it is known to be drawn.
 *   8CEC  draws a line (roads) from vertex arg0 to arg0+1 of the list at
 *         DS:2445; colour in [252B] at 8D26.
 *   [2591] height of the 3D view in rows, [2593] row of y = 0 minus one.
 *   6B9B  world -> camera (as in Their Finest Hour): camera position
 *         [2276], [227A], [227E] (32 bit; inches, z up, the ground at 0),
 *         matrix magnitudes [224E..225C] with sign words [225E..226C]; the
 *         roll comes after the projection, C/S in [2270]/[226E] with signs
 *         [2274]/[2272] (6667). Used for the ground dots.
 *   03CD  draws an object from its shape data (aircraft; retf at 03FD);
 *   A0C4  draws the sky (retf at A234 and A28F). With the renderer (7621),
 *         the polygons (7B42, 7EB6) and the lines (8CEC) these draw every
 *         pixel of the 3D buffer: the CPU notes for each pixel which of
 *         them wrote it last (see owner tracking). */
#include "hires.h"
#include "light.h"
#include "machine.h"
#include "dots.h"
#include "sprites.h"
#include "worker.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#define MAX_EDGES 4096
#define MAX_VERTS 8192
#define MAX_ITEMS 2048
#define HASH_SIZE 4096
#define VIEW_MAX 200
/* default shift of the game's lines (see line_learn) */
#define LINE_OX 0.5f
#define LINE_OY 1.0f
/* and of its object polygons (houses, towers; see poly_learn) */
#define POLY_OX 0.1f
#define POLY_OY 1.1f

enum { IT_GROUND, IT_LINE, IT_POLY, IT_SPRITE };
#define MAX_SPRITES 512

typedef struct { float x1, y1, x2, y2; int32_t ix1, iy1, ix2, iy2; uint16_t ord; uint8_t col, exact1, exact2; } HEdge;
/* For a ground pass: m maps a screen point (x, row; game pixels, row
 * pointing down) to the renderer's frame: u = m0*x + m1*row + m2 (along a
 * scanline), v = m3*x + m4*row + m5 (the scanline, y up). vtop: its first
 * scanline, just below the horizon. col = 1: no mapping (left as drawn). */
typedef struct { uint8_t type, col, orient, trk; uint16_t n; uint32_t first; float t0, t1; float m[6], vtop; } HItem;
typedef struct { float x, y; } HVert;

typedef struct {
    HEdge edges[MAX_EDGES]; int ne;
    HVert verts[MAX_VERTS]; int nv;
    HItem items[MAX_ITEMS]; int ni;
    Sprite spr[MAX_SPRITES]; int ns; /* pictures of aircraft and smoke (IT_SPRITE: first) */
    uint8_t buf[320 * VIEW_MAX];
    int vh;              /* rows of the 3D view */
    /* width of the 3D view ([2583]: 320 for the forward and side views, less
     * for the rear, up and shoulder views; the buffer has this stride), and
     * where the game puts it on the screen ([257F]) */
    int vw, sx, sy;
    float bot;           /* buffer row = bot - y */
    double time_us;
    uint64_t serial;
    /* the precise mapping of the screen to the frame of the ground renderer
     * (as HItem.m, see ground_frame) and the scanline of the horizon in it;
     * gd_ok = 0: not known */
    float gd[6], ghz; int gd_ok;
    /* pixels written by the scanline renderer (the visible ground), at the
     * game's resolution, for buffer segment gseg */
    uint8_t gmask[320 * VIEW_MAX], gval[320 * VIEW_MAX];
    uint16_t gseg;
    int gok;             /* gmask/gval belong to this frame's buffer */
    /* pixels written by the line and polygon routines, and the colour */
    uint8_t lmask[320 * VIEW_MAX], lval[320 * VIEW_MAX];
    /* pixels of the 3D view the screen shows (not covered by the cockpit),
     * taken once the game has copied the whole frame to the screen */
    uint8_t vmask[320 * VIEW_MAX];
    /* where the game's lines lie relative to the projected points (see
     * line_shift), as used for this frame */
    float lox, loy;
    float pox, poy;      /* the same for object polygons (see poly_learn) */
    /* the camera for the ground dots (see 6B9B): position, world -> camera
     * (rows x, y up, depth), the roll and the centre of the projection */
    int cam_ok; double cam[3], M[3][3]; double rc, rs, cxo, cyo;
    /* which routine wrote each pixel last (OWN_*), own_ok = 0: not known */
    uint16_t own[320 * VIEW_MAX]; int own_ok;
} HFrame;

/* owner tracking: the tag the CPU stores per pixel of the 3D buffer */
enum { OWN_GROUND = 0x8001, OWN_POLY, OWN_SPAN, OWN_LINE, OWN_OBJECT, OWN_SKY };
/* a line or polygon item of the frame: OWN_ITEM + its number */
#define OWN_ITEM 0xC000u
#define OWN_LO 0x40000u      /* the region tracked (both 3D buffers lie in it) */
#define OWN_LEN 0x60000u

typedef struct { int32_t x, y; float fx, fy; uint32_t gen; } HSlot;

#define ST_N 256 /* rows kept by stabilize */
/* The two releases of the game: Air Combat Classics (1993), for which all
 * addresses here are written, and the first one (August 1991). Their 3D code
 * is the same, at the same places; its variables lie 24 bytes lower in the
 * data segment. So 'ds' in this file is the address of the data segment, less
 * these 24 bytes in the first release. What lies elsewhere is in Vars. */
typedef struct {
    int shift;
    uint16_t tab, page, large, small, plarge, psmall;   /* pictures (see sprite) */
    uint16_t hour, minute, second;
} Vars;
static const Vars releases[2] = {
    {0, 0x99F2, 0x9BB8, 0xA8FE, 0xAA06, 0xAAC0, 0xABA6, 0x639E, 0x6461, 0x66A0},
    {24, 0x994A + 24, 0x9B0E + 24, 0xA7B6 + 24, 0xA8BC + 24, 0xA970 + 24, 0xAA54 + 24, 0x633A + 24, 0x6400 + 24, 0x6640 + 24},
};

/* the redrawn view of a frame (see build_view): the colours, where each pixel
 * comes from (SRC_*, for the light and the source view), and the ground
 * shapes with houses on them (no dots) */
typedef struct { uint8_t *hidx, *hsrc, *bmask; size_t size; uint64_t serial; int n; } HView;
typedef struct Target Target;

struct Hires {
    int found;           /* 1 = routines found, -1 = not supported, 0 = not yet */
    uint16_t cs;
    uint16_t ds;
    uint8_t bpmap[8192];
    HFrame fr[4];        /* captured, copied, shown, and one the redraw thread may still be busy with */
    int cur;             /* frame being captured */
    int pend;            /* captured, being copied to the screen, -1 = none */
    int ready;           /* last frame fully on the screen, -1 = none */
    int pass_start;      /* first edge of the current ground pass */
    int pending_poly;    /* item index of a polygon waiting for 7BBF */
    int pending_line;    /* item index of a line waiting for its colour */
    HSlot hash[HASH_SIZE];
    uint32_t gen;
    uint8_t save_vars[0x600], save_stack[512], save_code[18];
    uint64_t serial;
    HView view[4];       /* of fr[] */
    /* The view of a frame is redrawn on a thread of its own as soon as the
     * game has finished the frame, while the emulation goes on; by the time
     * the frame is on the screen it is ready. Only when the app keeps the
     * picture (hires_keep); otherwise when it is asked for. */
    Worker *worker; int ahead_n, job, job_n, job_hold;
    /* two more for the pictures of aircraft, smoke and explosions, which can
     * fill the view many times over: each draws a band of the rows */
    struct Band { Hires *h; const HFrame *f; const Target *t; int from, to, y0, y1; Worker *w; } band[3]; int bands;
    uint8_t *dmask; size_t dmask_size; /* ground (and water if wanted) per hires pixel, for the ground dots */
    const Vars *rel;     /* the release of the game */
    int dots_ok;         /* the camera routine is where it is expected */
    uint16_t *wo;        /* owner per byte of OWN_LO..+OWN_LEN (cpu.h wo_*) */
    SpriteCache *sprites; int spr_ok; /* the routines around 03CD are where they are expected */
    uint16_t spr_angle, spr_factor;  /* as last given to 02F1 and 9230 */
    /* objects the outside camera follows (see sprite_steady), by number */
    struct { int16_t gx, gy; int n; uint32_t gen; float x, y; } follow[256];
    int wo_ok;           /* the object and sky routines are where they are expected */
    uint16_t wo_stack[8]; int wo_sp;
    /* the strip just below the horizon as last shown, per column and
     * distance below the horizon (see hold_strip) */
    uint8_t *hold_col; uint16_t *hold_cand; size_t hold_size; int hold_hw, hold_ok;
    uint16_t *sbuf; size_t sbuf_size; /* ground in the renderer's sheared frame */
    uint8_t skip[MAX_ITEMS];
    /* ground shapes (by their first edge) whose redraw disagrees with the
     * game's pixels, left out (see draw_ground) */
    uint8_t pbad[MAX_EDGES], pcut[MAX_EDGES], pcutc[MAX_EDGES][2], pbuilt[MAX_EDGES];
    /* game pixels under such a shape: shown as the game drew them */
    uint8_t keep1[320 * VIEW_MAX]; uint16_t pid1[320 * VIEW_MAX];
    uint16_t bufseg[2];  /* the two 3D buffers the game alternates between */
    uint8_t wmap[320 * VIEW_MAX]; /* CPU write tracking map */
    uint16_t wtag[320 * VIEW_MAX]; /* scanline of each pixel the ground renderer wrote */
    int gitem;           /* ground item being rendered, -1 = none */
    /* [22EC] of this frame: the game's value and the precise one at scale
     * SB_N (see rerun_projection) */
    int32_t ec_game, ec_n; int ec_ok;
    /* where the values in the game's data segment came from: per word, the
     * number of the projection (<< 2) and 1 for its x, 2 for its y; 0 for
     * anything else (see record_proj) */
    uint32_t dtag[32768];
    struct { int32_t x, y; float fx, fy; uint32_t id; unsigned gen; } prec[4096];
    uint32_t pseq;
    /* the colour tables per scanline (shade, bare ground, sky), as last
     * used, relative to the game's horizon (see stabilize) */
    int16_t st_prev[3][ST_N], st_cand[3][ST_N]; int st_ok[3];
    uint8_t vprev[320 * VIEW_MAX];   /* screen mask of the previous ready frame */
    /* pixels of the screen the game's present routine writes: the 3D view
     * (the cockpit is never written by it), collected over the frames */
    uint8_t pwmap[320 * VIEW_MAX], vacc[320 * VIEW_MAX];
    /* per pixel: in how many frames the screen differed from the 3D frame
     * and in how many it was the same (cockpit or view, see view_mask) */
    uint16_t ndiff[320 * VIEW_MAX], nsame[320 * VIEW_MAX];
    /* pixels of the view that are a small island in the cockpit: the
     * cockpit has the colour of the 3D frame there by chance (see
     * view_mask) */
    uint8_t island[320 * VIEW_MAX];
    int isl_stack[320 * VIEW_MAX];
    /* the game's lines relative to the projected points: least squares
     * sums (see line_shift) and the result */
    double lsum[5]; float lox, loy;
    /* the object polygons relative to the projected points: sums of the
     * offsets of their pixels' centre (see poly_learn) and the result */
    double psum[3]; float pox, poy;
    int vacc_vh, vacc_vw, vacc_off, pw_rows;
    int vw;              /* width of the 3D view while capturing ([2583]) */
    uint16_t wseg; int wrows;
    /* the line or polygon being drawn: its region of the buffer before */
    int line_item, lx0, lx1, ly0, ly1; uint16_t lseg; int lrows;
    uint8_t kind1[320 * VIEW_MAX], base1[320 * VIEW_MAX], exp1[320 * VIEW_MAX], bg1[320 * VIEW_MAX], other1[320 * VIEW_MAX];
    /* background kind per game pixel (BG_*), and the sky colour beside the
     * horizon */
    uint8_t bgk1[320 * VIEW_MAX], sky1[320 * VIEW_MAX];
    /* background pixels filled from a neighbour (not the game's own pixel) */
    uint8_t cov1[320 * VIEW_MAX];
    /* what the last picture was made of (see hires_compose), and how
     * often the game has drawn or copied a frame since */
    struct Look { const uint32_t *out; int n, sources, light, vw, vh, sx, sy, cam; uint8_t mask, hh, mm, ss; } look;
    struct Shown { uint64_t serial; uint32_t stamp; int ready, pend, dots, random, spacing, no_sea; } shown;
    uint8_t made_vram[64000]; uint32_t made_pal[256];
    uint32_t stamp; double kept_us;   /* when the picture was last up to date */
};

static int dbg_on(void);

/* code to recognise; ops: bit i = a word with an address in the data segment
 * starts at byte i */
typedef struct { uint16_t off; uint8_t len; uint16_t ops; uint8_t b[12]; } Sig;
static int sig_ok(const uint8_t *code, const Sig *s, int shift) {
    uint8_t b[12];
    memcpy(b, s->b, sizeof b);
    for (int i = 0; i + 1 < s->len; i++)
        if (s->ops >> i & 1) { int v = (b[i] | b[i + 1] << 8) - shift; b[i] = (uint8_t)v; b[i + 1] = (uint8_t)(v >> 8); }
    return !memcmp(code + s->off, b, s->len);
}
static const Sig sigs[] = {
    {0x6667, 10, 0x84, {0xC7, 0x06, 0xD8, 0x22, 0xB4, 0x00, 0xA1, 0xBA, 0x22, 0xE8}},
    {0x669B, 9, 0x84, {0xC7, 0x06, 0xD8, 0x22, 0xB4, 0x00, 0xA1, 0xBE, 0x22}},
    {0x663C, 3, 0x0, {0xE8, 0x28, 0x00}},
    {0x8A88, 3, 0x0, {0xE8, 0xDC, 0xDB}},
    {0x8C68, 3, 0x0, {0xE8, 0xFC, 0xD9}},
    {0x7FB2, 8, 0x4, {0xF7, 0x06, 0x6C, 0x23, 0xFF, 0xFF, 0x78, 0x0C}},
    {0x7621, 11, 0x200, {0x55, 0x8B, 0xEC, 0x57, 0x56, 0x06, 0x33, 0xC0, 0xA3, 0x31, 0x25}},
    {0x7B42, 12, 0x400, {0x55, 0x8B, 0xEC, 0x57, 0x56, 0x8B, 0x46, 0x08, 0xF7, 0x06, 0x81, 0x25}},
    {0x7BB4, 11, 0x4, {0xF7, 0x06, 0x0D, 0x24, 0xFF, 0xFF, 0x79, 0x03, 0xE9, 0xF3, 0x02}},
    {0x8CEC, 12, 0x400, {0x55, 0x8B, 0xEC, 0x57, 0x56, 0x8B, 0x5E, 0x08, 0xF7, 0x06, 0x81, 0x25}},
    {0x8D26, 3, 0x2, {0xBE, 0x45, 0x24}},
    {0x7693, 8, 0x10, {0x07, 0x5E, 0x5F, 0xA1, 0xFF, 0x23, 0x5D, 0xCB}},
    {0x911F, 4, 0x0, {0x5E, 0x5F, 0x5D, 0xCB}},
    {0x7EB2, 4, 0x0, {0x5E, 0x5F, 0x5D, 0xCB}},
    {0x7EB6, 10, 0x102, {0xBE, 0x45, 0x24, 0xBB, 0x00, 0x00, 0x8B, 0x0E, 0x79, 0x23}},
    {0x7B62, 4, 0x4, {0x8E, 0x06, 0x79, 0x25}},
    {0x8D38, 4, 0x4, {0x8E, 0x06, 0x79, 0x25}},
    {0x7AF2, 11, 0x22, {0xA3, 0x3A, 0x23, 0x40, 0xA3, 0x38, 0x23, 0x33, 0xD2, 0x03, 0x06}},
};
static const uint16_t bps[] = {0x02F1, 0x9230, 0x03CD, 0x03FD, 0xA0C4, 0xA234, 0xA28F, 0x7EB6, 0x663F, 0x8A8B, 0x8C6B, 0x7FB2, 0x7621, 0x7B42, 0x7BBF, 0x8CEC, 0x8D26, 0x769A, 0x9122, 0x7EB5, 0x7B09};

static void start_job(Hires *h, const Machine *m, int k) {
    if (!h->worker) return;
    h->job = k; h->job_n = h->ahead_n; h->job_hold = m->hires_hold;
    worker_start(h->worker);
}
static void wait_view(void *h) { worker_wait(((Hires *)h)->worker); }

Hires *hires_create(void) {
    Hires *h = calloc(1, sizeof *h);
    if (!h) return NULL;
    h->rel = &releases[0];
    h->ready = h->pend = -1;
    h->line_item = -1;
    h->lox = LINE_OX; h->loy = LINE_OY;
    h->pox = POLY_OX; h->poy = POLY_OY;
    h->gen = 1;
    h->pending_poly = h->pending_line = -1;
    h->gitem = -1;
    for (size_t i = 0; i < sizeof bps / sizeof bps[0]; i++) h->bpmap[bps[i] >> 3] |= (uint8_t)(1 << (bps[i] & 7));
    return h;
}

void hires_destroy(Hires *h) {
    if (!h) return;
    worker_destroy(h->worker);
    for (int i = 0; i < 3; i++) worker_destroy(h->band[i].w);
    for (int i = 0; i < 4; i++) { free(h->view[i].hidx); free(h->view[i].hsrc); free(h->view[i].bmask); }
    free(h->dmask);
    free(h->wo);
    sprites_destroy(h->sprites);
    free(h->hold_col); free(h->hold_cand);
    free(h->sbuf);
    free(h);
}

const char *hires_state(Hires *h) {
    if (!h) return "";
    if (h->found < 0) return "game version not supported";
    if (h->found == 0) return "waiting for flight";
    return "";
}

static void attach(Hires *h, Machine *m) {
    m->cpu.bp_map = h->bpmap;
    m->cpu.bp_cs = h->cs;
    if (h->wo_ok && !h->wo) h->wo = calloc(OWN_LEN, 2);
    if (h->wo_ok && h->wo) {
        m->cpu.wo_ip = h->wo; m->cpu.wo_lo = OWN_LO; m->cpu.wo_len = OWN_LEN; m->cpu.wo_cs = h->cs;
        m->cpu.wo_tag = 0; h->wo_sp = 0;
    }
}

int hires_scan(Hires *h, Machine *m, int in_3d) {
    if (h->found > 0) {
        /* still there? (the overlay manager may move code) */
        uint32_t base = (uint32_t)h->cs << 4;
        if (sig_ok(m->mem + base, &sigs[0], h->rel->shift)) return 1;
        h->found = 0; m->cpu.bp_cs = 0;
    }
    if (h->found < 0) return 0;
    for (uint32_t a = 0x6667; a < 0x9F000; a += 16) {
        if (m->mem[a] != 0xC7) continue;
        uint32_t base = a - 0x6667;
        int ok = 0;
        for (int r = 0; r < 2 && !ok; r++) {
            ok = 1;
            for (size_t i = 0; i < sizeof sigs / sizeof sigs[0] && ok; i++) ok = sig_ok(m->mem + base, &sigs[i], releases[r].shift);
            if (ok) h->rel = &releases[r];
        }
        if (!ok) continue;
        h->cs = (uint16_t)(base >> 4);
        h->found = 1;
        {   /* the camera routine and the matrix (ground dots only) */
            static const Sig ds[] = {
                {0x6B9B, 8, 0x44, {0x2B, 0x1E, 0x76, 0x22, 0x1B, 0x06, 0x78, 0x22}},
                {0x6551, 6, 0x10, {0x8B, 0xC3, 0xF7, 0x26, 0x56, 0x22}},
                {0x65B0, 6, 0x10, {0x8B, 0xC3, 0xF7, 0x26, 0x4E, 0x22}},
                {0x65E8, 6, 0x10, {0x8B, 0xC3, 0xF7, 0x26, 0x58, 0x22}},
                {0x66DA, 6, 0x10, {0x8B, 0xC3, 0xF7, 0x26, 0x70, 0x22}},
            };
            h->dots_ok = 1;
            for (size_t i = 0; i < sizeof ds / sizeof ds[0]; i++)
                if (!sig_ok(m->mem + base, &ds[i], h->rel->shift)) h->dots_ok = 0;
        }
        {   /* the object and sky routines (owner tracking) */
            static const Sig os[] = {
                {0x03CD, 8, 0x0, {0x55, 0x8B, 0xEC, 0x57, 0x56, 0x8B, 0x46, 0x06}},
                {0x03FD, 5, 0x0, {0xCB, 0x26, 0x8A, 0x05, 0xF7}},
                {0xA0C4, 8, 0x0, {0x55, 0x8B, 0xEC, 0x56, 0x57, 0x2E, 0x8C, 0x1E}},
                {0xA234, 4, 0x0, {0xCB, 0x2E, 0x8B, 0x1E}},
                {0xA28F, 3, 0x0, {0xCB, 0x8E, 0x06}},
            };
            h->wo_ok = 1;
            for (size_t i = 0; i < sizeof os / sizeof os[0]; i++)
                if (!sig_ok(m->mem + base, &os[i], h->rel->shift)) h->wo_ok = 0;
        }
        {   /* what is read around the object routine (see sprite) */
            static const Sig ps[] = {
                {0x02F1, 8, 0x0, {0x55, 0x8B, 0xEC, 0x57, 0x56, 0x8B, 0x46, 0x08}},
                {0x9230, 9, 0x0, {0x55, 0x8B, 0xEC, 0x8B, 0x46, 0x06, 0x8B, 0x4E, 0x08}},
                {0x46F0, 9, 0x80, {0x55, 0x8B, 0xEC, 0x8B, 0x46, 0x06, 0xA3, 0xA6, 0x11}},
                {0x4736, 8, 0x40, {0xD1, 0xE1, 0xD1, 0xE1, 0x89, 0x0E, 0xEA, 0x22}},
                {0x03DE, 6, 0x10, {0x8B, 0x46, 0x0A, 0xA3, 0x9E, 0x0F}},
                {0x038A, 4, 0x4, {0x89, 0x84, 0xD9, 0x0D}},
            };
            h->spr_ok = h->wo_ok;
            for (size_t i = 0; i < sizeof ps / sizeof ps[0]; i++)
                if (!sig_ok(m->mem + base, &ps[i], h->rel->shift)) h->spr_ok = 0;
            if (h->spr_ok && !h->sprites && (h->sprites = sprites_create())) sprites_on_evict(h->sprites, wait_view, h);
            if (!h->sprites) h->spr_ok = 0;
        }
        attach(h, m);
        return 1;
    }
    /* flying, but the routines are not there: another release of the game */
    if (in_3d) h->found = -1;
    return 0;
}

void hires_detach(Hires *h, Machine *m) {
    (void)h;
    m->cpu.bp_cs = 0;
    m->cpu.sh_len = 0; m->cpu.sh_tag = NULL;
    m->cpu.wt_len = 0;
    m->cpu.wt_tag = NULL;
    m->cpu.wo_len = 0; m->cpu.wo_tag = 0;
}

/* ------------------------------------------------------------- capture */
static inline uint16_t rw(const uint8_t *mem, uint32_t a) { return (uint16_t)(mem[a] | mem[a + 1] << 8); }
static inline int32_t rd32(const uint8_t *mem, uint32_t a) { return (int32_t)(rw(mem, a) | (uint32_t)rw(mem, a + 2) << 16); }
static inline void ww(uint8_t *mem, uint32_t a, uint16_t v) { mem[a] = (uint8_t)v; mem[a + 1] = (uint8_t)(v >> 8); }

/* see Vars */
static uint32_t data_seg(const Hires *h) { return h->ds ? ((uint32_t)h->ds << 4) - h->rel->shift : 0; }

static uint32_t hkey(int32_t x, int32_t y) { return ((uint32_t)x * 73856093u ^ (uint32_t)y * 19349663u) & (HASH_SIZE - 1); }

static void hash_put(Hires *h, int32_t x, int32_t y, float fx, float fy) {
    uint32_t k = hkey(x, y);
    for (int i = 0; i < 64; i++) {
        HSlot *s = &h->hash[(k + i) & (HASH_SIZE - 1)];
        if (s->gen != h->gen || (s->x == x && s->y == y)) { s->gen = h->gen; s->x = x; s->y = y; s->fx = fx; s->fy = fy; return; }
    }
}

/* the precise position of a projected point, or the game's own value
 * (*exact = 0) */
static HVert lookup_ex(Hires *h, int32_t x, int32_t y, uint8_t *exact) {
    uint32_t k = hkey(x, y);
    for (int i = 0; i < 64; i++) {
        HSlot *s = &h->hash[(k + i) & (HASH_SIZE - 1)];
        if (s->gen != h->gen) break;
        if (s->x == x && s->y == y) { if (exact) *exact = 1; return (HVert){s->fx, s->fy}; }
    }
    if (exact) *exact = 0;
    /* the game truncates y down by about half a pixel */
    return (HVert){(float)x, (float)y + 0.5f};
}
static HVert lookup(Hires *h, int32_t x, int32_t y) { return lookup_ex(h, x, y, NULL); }

/* Every projection gets a number; the words the game writes into its data
 * segment remember the number of the projection their value came from
 * (read from its result [22DE]/[22E2], or copied from a word that has
 * one). So a point can be told by where it came from, not only by its
 * whole pixel: points close together often share a pixel, and the lookup
 * by pixel then gives the other one, now and then (the two lines of a road
 * crossed and parted from frame to frame). */
static void record_proj(Hires *h, int32_t x, int32_t y, float fx, float fy) {
    uint32_t id = ++h->pseq;
    h->prec[id & 4095].x = x; h->prec[id & 4095].y = y;
    h->prec[id & 4095].fx = fx; h->prec[id & 4095].fy = fy;
    h->prec[id & 4095].id = id; h->prec[id & 4095].gen = h->gen;
    /* the projection's result, [22DE] (x) and [22E2] (y): what the game copies
     * from there has this number (the CPU copies the tags, see cpu.h sh_tag) */
    h->dtag[0x22DE >> 1] = h->dtag[0x22E0 >> 1] = id << 2 | 1;
    h->dtag[0x22E2 >> 1] = h->dtag[0x22E4 >> 1] = id << 2 | 2;
}

/* the precise position of the point at DS:off (x, y as 32-bit values) */
static HVert tagged_vert(Hires *h, const uint8_t *mem, uint32_t ds, uint16_t off) {
    int32_t x = rd32(mem, ds + off), y = rd32(mem, ds + (uint16_t)(off + 4));
    uint32_t tx = h->dtag[off >> 1], ty = h->dtag[(uint16_t)(off + 4) >> 1];
    if ((tx & 3) == 1 && (ty & 3) == 2 && tx >> 2 == ty >> 2) {
        uint32_t id = tx >> 2, k = id & 4095;
        if (h->prec[k].id == id && h->prec[k].gen == h->gen && h->prec[k].x == x && h->prec[k].y == y)
            return (HVert){h->prec[k].fx, h->prec[k].fy};
    }
    return lookup(h, x, y);
}

/* 64: the precise points are known to 1/64 pixel. With 16 a line moving
 * slowly sideways went a little back and forth along a slight slope (one end
 * a 1/16 step up, the motion down), which made its steps flicker. 128 is too
 * much for the routine's 16-bit arithmetic. */
#define SB_N 64

/* Runs the projection routine 6667 again with focal length 180*SB_N on the
 * current inputs, and stores the result, scaled back, for the point the
 * game has just computed. The CPU state and the memory it touches are
 * restored afterwards, so the game does not notice. */
static void rerun_projection(Hires *h, Machine *m, CPU *c) {
    uint8_t *mem = m->mem;
    uint32_t ds = ((uint32_t)c->s[DS] << 4) - h->rel->shift, cs = (uint32_t)c->s[CS] << 4, ss = (uint32_t)c->s[SS] << 4;
    uint16_t ip = c->ip;
    int32_t x1 = rd32(mem, ds + 0x22DE), y1 = rd32(mem, ds + 0x22E2);
    const int N = SB_N;

    CPU save = *c;
    c->sh_len = 0; /* the rerun's own writes are not the game's (restored below with *c = save) */
    uint32_t sp0 = ss + (uint16_t)(c->r[SP] - 256);
    if (ds + 0x2800 > MEM_SIZE || sp0 + 512 > MEM_SIZE) return;
    memcpy(h->save_vars, mem + ds + 0x2200, sizeof h->save_vars);
    memcpy(h->save_stack, mem + sp0, sizeof h->save_stack);
    memcpy(h->save_code, mem + cs + 0x6667, 6);
    memcpy(h->save_code + 6, mem + cs + 0x669B, 6);
    memcpy(h->save_code + 12, mem + cs + 0x67CC, 3);
    memcpy(h->save_code + 15, mem + cs + 0x6811, 3);

    double cx = (int16_t)rw(mem, ds + 0x2587) + (int16_t)rw(mem, ds + 0x2310);
    double cy = -(double)(int16_t)rw(mem, ds + 0x2314) + (int16_t)rw(mem, ds + 0x2595) + (int16_t)rw(mem, ds + 0x2312);
    /* focal length and range limits */
    ww(mem, cs + 0x6667 + 4, 180 * N);
    ww(mem, cs + 0x669B + 4, 180 * N);
    /* the long route subtracts and adds a one (67CC: sub bx,1; 6811: add
     * ax,1); scale those too, so the result is the game's own geometry */
    if (mem[cs + 0x67CC] == 0x83 && mem[cs + 0x67CD] == 0xEB && mem[cs + 0x67CE] == 0x01) mem[cs + 0x67CE] = (uint8_t)N;
    if (mem[cs + 0x6811] == 0x05 && mem[cs + 0x6812] == 0x01 && mem[cs + 0x6813] == 0x00) ww(mem, cs + 0x6812, (uint16_t)N);
    uint32_t l8f = (uint32_t)rw(mem, ds + 0x258F) * N, l99 = (uint32_t)rw(mem, ds + 0x2599) * N;
    ww(mem, ds + 0x258F, (uint16_t)(l8f > 0xFFFF ? 0xFFFF : l8f));
    ww(mem, ds + 0x2599, (uint16_t)(l99 > 0x7FFF ? 0x7FFF : l99));
    /* reference values of the long route, in the same scale */
    /* [22EC] is a projected y the game kept as a reference (69F2, copied
     * from [22E2] in an earlier projection of this frame), a whole pixel:
     * the precise value of that projection is used when known */
    int32_t ec_game = rd32(mem, ds + 0x22EC);
    int32_t ec = (h->ec_ok && ec_game == h->ec_game) ? h->ec_n : ec_game * N;
    ww(mem, ds + 0x22EC, (uint16_t)ec); ww(mem, ds + 0x22EE, (uint16_t)((uint32_t)ec >> 16));
    int32_t f0 = rd32(mem, ds + 0x22F0);
    /* the far ground is placed relative to the game's horizon [22F0], which
     * is a whole pixel; that is the frame's own zero (see ground_frame) */
    int32_t f1 = (int32_t)lround(N * (f0 - cy) + cy);
    ww(mem, ds + 0x22F0, (uint16_t)f1); ww(mem, ds + 0x22F2, (uint16_t)((uint32_t)f1 >> 16));

    /* near call to 6667 that returns to where we are now */
    c->r[SP] -= 2;
    ww(mem, ss + c->r[SP], ip);
    c->ip = 0x6667;
    int n = 0;
    int fpath = 0, ecset = 0;
    while (n < 20000 && !(c->ip == ip && c->r[SP] == save.r[SP] && c->s[CS] == save.s[CS])) {
        cpu_step(c); n++;
        if (c->ip == 0x6806) fpath = 1;
        if (c->ip == 0x69F2) ecset = 1;
    }
    if (ecset && n < 20000) { h->ec_n = rd32(mem, ds + 0x22EC); h->ec_game = ec_game; h->ec_ok = 1; }
    int32_t xn = rd32(mem, ds + 0x22DE), yn = rd32(mem, ds + 0x22E2);

    memcpy(mem + ds + 0x2200, h->save_vars, sizeof h->save_vars);
    memcpy(mem + sp0, h->save_stack, sizeof h->save_stack);
    memcpy(mem + cs + 0x6667, h->save_code, 6);
    memcpy(mem + cs + 0x669B, h->save_code + 6, 6);
    memcpy(mem + cs + 0x67CC, h->save_code + 12, 3);
    memcpy(mem + cs + 0x6811, h->save_code + 15, 3);
    *c = save;
    if (n >= 20000) { record_proj(h, x1, y1, (float)x1, y1 + 0.5f); return; }

    /* In the orientations on columns the x the projection gives is measured
     * from the vertical centre instead ([2595]..., also mirrored); take the
     * centre that agrees with the game's own value */
    double cxs[3] = {cx, (int16_t)rw(mem, ds + 0x2595) + (int16_t)rw(mem, ds + 0x2312) - (int16_t)rw(mem, ds + 0x2314),
                     (int16_t)rw(mem, ds + 0x2595) - (int16_t)rw(mem, ds + 0x2312) + (int16_t)rw(mem, ds + 0x2314)};
    double fx = (xn - cx) / N + cx, fy = (yn - cy) / N + cy;
    for (int i = 1; i < 3; i++) {
        double gx = (xn - cxs[i]) / N + cxs[i];
        if (fabs(gx - x1) < fabs(fx - x1)) fx = gx;
    }
    /* when the long route takes [22F0] as it is (6806), the game's y is one
     * less (measured) */
    if (fpath) fy -= 1.0;
    /* safety net against a failed rerun. The game's own value is rounded
     * more than once (and turned with the bank), so in a bank it lies up to
     * about 1.8 pixels from the precise one; a smaller limit would snap
     * such points to the game's value now and then, and they would
     * tremble. */
    if (fabs(fx - x1) > 2.5) fx = x1;
    if (fabs(fy - y1) > 2.5) fy = y1 + 0.5;
    hash_put(h, x1, y1, (float)fx, (float)fy);
    record_proj(h, x1, y1, (float)fx, (float)fy);
}

static HItem *new_item(HFrame *f, int type) {
    if (f->ni >= MAX_ITEMS) return NULL;
    HItem *it = &f->items[f->ni++];
    memset(it, 0, sizeof *it);
    it->type = (uint8_t)type;
    return it;
}

/* Where the game's lines lie: the pixels of a line the game draws are, on
 * average, a little to the right of and above the line through the precise
 * projected points (measured: about 0.5 pixel in x from the rounding of the
 * points, and 1 to 1.4 pixels in y, depending on the view). Drawn without
 * that shift, a line came out up to a pixel beside the game's own, and
 * where the game's pixels still showed the two made a ragged double line.
 * The shift is learned per view from the pixels the game writes (least
 * squares over all lines, slowly forgetting), so it stays smooth. */
static void line_learn(Hires *h, const HVert *a, const HVert *b, float bot) {
    float dx = b->x - a->x, dy = b->y - a->y, l2 = dx * dx + dy * dy;
    if (l2 < 64.f) return;
    float L = sqrtf(l2), nx = -dy / L, ny = dx / L;
    double *S = h->lsum;
    for (int y = h->ly0; y <= h->ly1; y++)
        for (int x = h->lx0; x <= h->lx1; x++) {
            if (!h->wmap[(y - h->ly0) * h->vw + x]) continue;
            float r = nx * (x + 0.5f - a->x) + ny * (bot - (y + 0.5f) - a->y);
            if (fabsf(r) > 3.f) continue; /* not this line's pixel */
            S[0] += nx * nx; S[1] += nx * ny; S[2] += ny * ny; S[3] += nx * r; S[4] += ny * r;
        }
}
/* The object polygons (houses, towers, bridges) the game draws lie about a
 * pixel higher than the polygon through the precise points, filled at
 * pixel centres (measured: 0.1 pixel right, 1.1 up). Redrawn without that
 * shift, a house came out a pixel low, and the game's outline lines along
 * its roof (which do get the line shift) ran a pixel above the roof,
 * flickering as the rounding changed. Learned like the line shift: the
 * centre of the pixels the game wrote against the centre of the polygon. */
static void poly_learn(Hires *h, const HFrame *f, const HItem *it, float bot) {
    double wx = 0, wy = 0, px = 0, py = 0; int wn = 0, pn = 0;
    const HVert *v = &f->verts[it->first];
    for (int y = h->ly0; y <= h->ly1; y++)
        for (int x = h->lx0; x <= h->lx1; x++) {
            float X = x + 0.5f, Y = bot - (y + 0.5f);
            if (h->wmap[(y - h->ly0) * h->vw + x]) { wx += X; wy += Y; wn++; }
            int in = 0;
            for (int i = 0, j = it->n - 1; i < it->n; j = i++)
                if ((v[i].y > Y) != (v[j].y > Y) && X < (v[j].x - v[i].x) * (Y - v[i].y) / (v[j].y - v[i].y) + v[i].x) in = !in;
            if (in) { px += X; py += Y; pn++; }
        }
    /* a polygon partly hidden or clipped by the game has its pixels'
     * centre elsewhere: only shapes drawn about whole */
    if (wn < 12 || pn < 12 || wn > pn * 3 / 2 + 4 || pn > wn * 3 / 2 + 4) return;
    float dx = (float)(wx / wn - px / pn), dy = (float)(wy / wn - py / pn);
    if (fabsf(dx) > 2.f || fabsf(dy) > 2.5f) return;
    double w = wn < pn ? wn : pn;
    h->psum[0] += w * dx; h->psum[1] += w * dy; h->psum[2] += w;
}

/* once per frame: the shift from the sums, then let them fade */
static void line_shift(Hires *h) {
    double *S = h->lsum, d = S[0] * S[2] - S[1] * S[1];
    /* enough lines in both directions; else one direction only */
    if (d > 0.05 * (S[0] + S[2]) * (S[0] + S[2]) && S[0] + S[2] > 200) {
        float ox = (float)((S[3] * S[2] - S[4] * S[1]) / d), oy = (float)((S[0] * S[4] - S[1] * S[3]) / d);
        if (ox > -1.f && ox < 2.f && oy > -1.f && oy < 2.5f) { h->lox = ox; h->loy = oy; }
    } else if (S[2] > 200 && S[2] > 4 * S[0]) {
        float oy = (float)((S[4] - S[1] * h->lox) / S[2]);
        if (oy > -1.f && oy < 2.5f) h->loy = oy;
    } else if (S[0] > 200 && S[0] > 4 * S[2]) {
        float ox = (float)((S[3] - S[1] * h->loy) / S[0]);
        if (ox > -1.f && ox < 2.f) h->lox = ox;
    }
    for (int k = 0; k < 5; k++) S[k] *= 0.9;
    if (h->psum[2] > 100) { h->pox = (float)(h->psum[0] / h->psum[2]); h->poy = (float)(h->psum[1] / h->psum[2]); }
    for (int k = 0; k < 3; k++) h->psum[k] *= 0.9;
}

/* Which pixels of the 3D view the screen shows, as opposed to the cockpit
 * over it. A pixel where the screen has mostly differed from the 3D frame
 * is cockpit; a single difference (the frame a view changes) is not
 * enough. Where the cockpit happens to have the colour of the 3D frame (a
 * black instrument over a black runway line), the pixel looks like view:
 * such pixels form small islands that the present routine never writes,
 * cut off from the rest of the view; they are left to the cockpit. The glass
 * of a gunsight and a corner beyond a strut are cut off too, and the present
 * routine writes them only when something in them changes. But they agree in
 * more than one colour (sky and land, or two shades of land), which does not
 * happen by chance. */
#define NONVIEW(h, i) ((h)->ndiff[i] > (h)->nsame[i] / 4 + 1)
#define ISLAND_MAX 400
static int dbg_on(void);
static void view_mask(Hires *h, const HFrame *p) {
    const int W = p->vw, H = p->vh, N = W * H;
    uint8_t *mk = h->island; /* 0 = not view, 1 = view, not yet visited */
    for (int i = 0; i < N; i++) mk[i] = (uint8_t)(h->vacc[i] || (!NONVIEW(h, i) && p->vmask[i]));
    for (int i = 0; i < N; i++) {
        if (mk[i] != 1) continue;
        /* one connected part (4-neighbours): mark 2 while collecting */
        int sp = 0, n = 0, acc = 0, top = 0;
        h->isl_stack[sp++] = i; mk[i] = 2;
        while (top < sp) {
            int j = h->isl_stack[top++], x = j % W, y = j / W;
            n++; acc |= h->vacc[j];
            int nb[4] = {x > 0 ? j - 1 : -1, x < W - 1 ? j + 1 : -1, y > 0 ? j - W : -1, y < H - 1 ? j + W : -1};
            for (int k = 0; k < 4; k++) if (nb[k] >= 0 && mk[nb[k]] == 1) { mk[nb[k]] = 2; h->isl_stack[sp++] = nb[k]; }
        }
        if (n >= 24 && n < ISLAND_MAX && !acc) {
            int cnt[256] = {0}, many = 0;
            for (int k = 0; k < n; k++) if (++cnt[p->buf[h->isl_stack[k]]] == 6) many++;
            acc = many > 1;
        }
        uint8_t v = (uint8_t)(n < ISLAND_MAX && !acc ? 3 : 4);
        for (int k = 0; k < sp; k++) mk[h->isl_stack[k]] = v;
    }
    for (int i = 0; i < N; i++) mk[i] = mk[i] == 3;
}

/* Lines and object polygons: the game clips them, leaves out lines behind
 * the camera and polygons facing away. To know what it really drew, the CPU
 * marks every write to the rows the item can touch until the routine ends. */
static void region_start(Hires *h, Machine *m, uint32_t ds, HFrame *f, int item) {
    const uint8_t *mem = m->mem;
    h->line_item = -1;
    uint16_t bseg = rw(mem, ds + 0x2579);
    int rows = (int16_t)rw(mem, ds + 0x2591);
    float bot = (int16_t)rw(mem, ds + 0x2593) + 1.5f;
    const int W = h->vw;
    if (rows <= 0 || rows > VIEW_MAX || W * rows > 320 * VIEW_MAX || !bseg || ((uint32_t)bseg << 4) + (uint32_t)W * rows > 0xA0000) return;
    const HItem *it = &f->items[item];
    float fx0 = 1e9f, fx1 = -1e9f, fy0 = 1e9f, fy1 = -1e9f;
    for (int i = 0; i < it->n; i++) {
        const HVert *v = &f->verts[it->first + i];
        fx0 = fminf(fx0, v->x); fx1 = fmaxf(fx1, v->x);
        fy0 = fminf(fy0, bot - v->y); fy1 = fmaxf(fy1, bot - v->y);
    }
    int x0 = fx0 < 1 ? 0 : (int)fx0 - 1, x1 = fx1 > W - 2 ? W - 1 : (int)fx1 + 1;
    int y0 = fy0 < 1 ? 0 : (int)fy0 - 1, y1 = fy1 > rows - 2 ? rows - 1 : (int)fy1 + 1;
    h->line_item = item; h->lseg = bseg; h->lrows = rows;
    h->lx0 = x0; h->lx1 = x1; h->ly0 = y0; h->ly1 = y1;
    if (x0 > x1 || y0 > y1) return;
    /* let the CPU mark every byte written in these rows */
    uint32_t len = (uint32_t)W * (uint32_t)(y1 - y0 + 1);
    memset(h->wmap, 0, len);
    m->cpu.wt_map = h->wmap;
    m->cpu.wt_tag = NULL;
    m->cpu.wt_lo = ((uint32_t)bseg << 4) + (uint32_t)W * (uint32_t)y0;
    m->cpu.wt_len = len;
}

static void region_end(Hires *h, Machine *m, uint32_t ds, HFrame *f) {
    int li = h->line_item;
    h->line_item = -1;
    int tracked = m->cpu.wt_len != 0;
    m->cpu.wt_len = 0;
    if (li < 0 || li >= f->ni) return;
    HItem *it = &f->items[li];
    int cnt = 0;
    float t0 = 1e9f, t1 = -1e9f;
    const HVert *a = &f->verts[it->first], *b = a + 1;
    float bot = (int16_t)rw(m->mem, ds + 0x2593) + 1.5f;
    float dx = b->x - a->x, dy = b->y - a->y, l2 = dx * dx + dy * dy;
    if (l2 < 1e-6f) l2 = 1e-6f;
    /* a shape that is not redrawn (not confirmed) stays as the game drew it */
    if (tracked && it->col != 0xFF && h->lx0 <= h->lx1 && h->ly0 <= h->ly1) {
        const uint8_t *buf = m->mem + ((uint32_t)h->lseg << 4);
        for (int y = h->ly0; y <= h->ly1; y++)
            for (int x = h->lx0; x <= h->lx1; x++) {
                int i = y * h->vw + x;
                if (!h->wmap[(y - h->ly0) * h->vw + x]) continue;
                cnt++;
                f->lmask[i] = 1;
                f->lval[i] = buf[i];
                if (it->type == IT_LINE) {
                    float px = x + 0.5f, py = bot - (y + 0.5f);
                    float t = ((px - a->x) * dx + (py - a->y) * dy) / l2;
                    if (t < t0) t0 = t;
                    if (t > t1) t1 = t;
                }
            }
    }
    if (cnt && it->type == IT_LINE && tracked) line_learn(h, a, b, bot);
    if (cnt && it->type == IT_POLY && tracked && it->col != 0xFF && !it->orient) poly_learn(h, f, it, bot);
    /* not drawn at all; without the region (the CPU's write tracking was
     * busy elsewhere) the owner of each pixel decides at the present */
    it->trk = (uint8_t)(tracked && cnt);
    if (!cnt && !(h->wo_ok && m->cpu.wo_len)) it->col = 0xFF;
    else if (it->type == IT_LINE) {
        /* the drawn part, half a pixel longer at both ends */
        float ext = 0.5f / sqrtf(l2);
        it->t0 = fmaxf(0.f, t0 - ext); it->t1 = fminf(1.f, t1 + ext);
    }
}

/* The position along a scanline: the projection turns the picture, so it is
 * the screen x or the row, either way round (by orientation; measured). */
static const float ORIENT_U[8][3] = {
    {1, 0, 0}, {1, 0, 0}, {-1, 0, 1}, {-1, 0, 1},
    {0, -1, 2}, {0, 1, 0}, {0, -1, 2}, {0, 1, 0},
}; /* constant: 1 = the view's width, 2 = its height */
/* the scanline v of a pixel centre is floor(v) for the continuous v */
#define V_OFF 1.5f

/* Fits v = a*x + b*row + c to the scanlines of the pixels the renderer wrote.
 * Scanlines that cover far more pixels than the others are the renderer
 * filling the rest of the view at once; those are left out. */
static void fit_ground(Hires *h, HItem *it, int rows) {
    const int W = h->vw;
    static int cnt[1024];
    memset(cnt, 0, sizeof cnt);
    int n = 0;
    for (int i = 0; i < W * rows; i++)
        if (h->wmap[i] && h->wtag[i] < 1024) { cnt[h->wtag[i]]++; n++; }
    if (n < 200) return;
    /* typical pixels per scanline: the 75th percentile of the counts */
    static int srt[1024]; int ns = 0;
    for (int v = 0; v < 1024; v++) if (cnt[v]) srt[ns++] = cnt[v];
    for (int i = 1; i < ns; i++) { int t = srt[i], j = i; while (j > 0 && srt[j - 1] > t) { srt[j] = srt[j - 1]; j--; } srt[j] = t; }
    int lim = srt[ns * 3 / 4] * 3 / 2 + 2;
    double p[3] = {0, 0, 0};
    float lim_res = 1e9f;
    for (int pass = 0; pass < 3; pass++) {
        double s[3][3] = {{0}}, r[3] = {0};
        int k = 0;
        for (int i = 0; i < W * rows; i++) {
            if (!h->wmap[i] || h->wtag[i] >= 1024 || cnt[h->wtag[i]] > lim) continue;
            double X = i % W + 0.5, R = i / W + 0.5, v = h->wtag[i], q[3] = {X, R, 1};
            if (pass && fabs(p[0] * X + p[1] * R + p[2] - v) > lim_res) continue;
            for (int a = 0; a < 3; a++) { r[a] += q[a] * v; for (int b = 0; b < 3; b++) s[a][b] += q[a] * q[b]; }
            k++;
        }
        if (k < 100) return;
        /* solve the 3x3 normal equations (Cramer) */
        double det = s[0][0] * (s[1][1] * s[2][2] - s[1][2] * s[2][1]) - s[0][1] * (s[1][0] * s[2][2] - s[1][2] * s[2][0]) + s[0][2] * (s[1][0] * s[2][1] - s[1][1] * s[2][0]);
        if (fabs(det) < 1e-9) return;
        for (int c = 0; c < 3; c++) {
            double t[3][3];
            memcpy(t, s, sizeof t);
            for (int a = 0; a < 3; a++) t[a][c] = r[a];
            p[c] = (t[0][0] * (t[1][1] * t[2][2] - t[1][2] * t[2][1]) - t[0][1] * (t[1][0] * t[2][2] - t[1][2] * t[2][0]) + t[0][2] * (t[1][0] * t[2][1] - t[1][1] * t[2][0])) / det;
        }
        lim_res = 1.0f;
    }
    /* check: nearly all pixels within one scanline of the fit */
    int ok = 0, all = 0;
    for (int i = 0; i < W * rows; i++) {
        if (!h->wmap[i] || h->wtag[i] >= 1024 || cnt[h->wtag[i]] > lim) continue;
        all++;
        ok += fabs(p[0] * (i % W + 0.5) + p[1] * (i / W + 0.5) + p[2] - h->wtag[i]) <= 1.0;
    }
    if (dbg_on()) fprintf(stderr, "[hires] ground fit orient %d: v = %.4f x + %.4f row + %.2f, %d px, %.1f%% within 1\n", it->orient, p[0], p[1], p[2], all, all ? 100.0 * ok / all : 0);
    if (!all || ok < all * 0.95) return;
    const float *u = ORIENT_U[it->orient];
    it->m[0] = u[0]; it->m[1] = u[1]; it->m[2] = u[2] == 1 ? (float)W : (u[2] == 2 ? (float)rows : 0.f);
    it->m[3] = (float)p[0]; it->m[4] = (float)p[1]; it->m[5] = (float)p[2] + V_OFF;
    it->col = 0;
}

/* The ground renderer's frame, precisely. In a bank the game keeps the
 * points of the ground as a distance below the horizon, measured along the
 * screen's columns (up to 45 degrees of bank) or rows (beyond), from the
 * scanline of its horizon [22F0]; the renderer then shifts every column or
 * row by a table to get the slope. That table has only 256 slopes per
 * quarter turn (4931: 0.35 degrees apart) and turns about the side of the
 * view, and the horizon it starts from goes through a point rounded to whole
 * pixels: so in a bank the horizon, and all of the ground with it, jumped up
 * and down by a pixel or two from frame to frame. The horizon follows
 * exactly from the camera (the matrix gives it before the roll, Y = Yh; C
 * and S turn it); with the frame laid along that line the horizon and the
 * ground are where they belong. */
/* where the game's horizon lies on average from the exact line, in pixels
 * (measured over 9000 frames in all banks; the last two are the shift of a
 * pixel up and half a pixel aside that the lines have too, LINE_OX/OY) */
#define GK_0 -0.5f
#define GK_S 0.4f
#define GK_C -1.05f
static void ground_frame(Hires *h, HFrame *f, const uint8_t *mem, uint32_t ds) {
    f->gd_ok = 0;
    if (!rw(mem, ds + 0x233E)) return;   /* ground detail off: no frame */
#define SG_(o) ((int16_t)rw(mem, ds + (o)) < 0 ? -1.0 : 1.0)
#define MG_(o) (rw(mem, ds + (o)) / 65536.0)
    const double asp = 233 / 256.0;
    double a_y = MG_(0x2252) * SG_(0x2262), a_z = MG_(0x2254) * SG_(0x2264);
    double C = MG_(0x2270) * SG_(0x2274), S = MG_(0x226E) * SG_(0x2272) * asp;
#undef SG_
#undef MG_
    double len = sqrt(C * C + S * S);
    if (a_y < 0.01 || len < 0.5) return;
    /* the horizon goes through a point of the ground far ahead ([22AE],
     * [22B2]), so it sinks with the height: 2 pixels at 20,000 feet */
    double dx = (double)rd32(mem, ds + 0x22AE) - rd32(mem, ds + 0x2276), dy = (double)rd32(mem, ds + 0x22B2) - rd32(mem, ds + 0x227A);
    double far = sqrt(dx * dx + dy * dy), dip = 0;
    if (far > 1e6) dip = rd32(mem, ds + 0x227E) / far;
    if (dip < 0 || dip > 0.1) dip = 0;
    if (a_y - dip * a_z < 0.01) return;
    double Yh = -180.0 * (a_z + dip * a_y) / (a_y - dip * a_z);
    int orient = rw(mem, ds + 0x25D0) & 7, rows = (int16_t)rw(mem, ds + 0x2591);
    double cx = (int16_t)rw(mem, ds + 0x2587) + (int16_t)rw(mem, ds + 0x2310);
    double cy = -(double)(int16_t)rw(mem, ds + 0x2314) + (int16_t)rw(mem, ds + 0x2595) + (int16_t)rw(mem, ds + 0x2312);
    double rc = (int16_t)rw(mem, ds + 0x2593) + 1.5 - cy;
    /* pixels from the horizon to the middle of the view, > 0 in the sky */
    double d = -Yh * asp / len + GK_0 + (GK_S * S + GK_C * C) / len;
    /* one scanline per row (or per column) */
    double unit = orient < 4 ? fabs(C) : fabs(S);
    if (unit < 0.3) return;
    double a = -S / unit, b = -C / unit, hz = (int16_t)rw(mem, ds + 0x22F0);
    const float *u = ORIENT_U[orient];
    f->gd[0] = u[0]; f->gd[1] = u[1]; f->gd[2] = u[2] == 1 ? (float)h->vw : (u[2] == 2 ? (float)rows : 0.f);
    f->gd[3] = (float)a; f->gd[4] = (float)b;
    f->gd[5] = (float)(hz + d * len / unit - a * cx - b * rc);
    f->ghz = (float)hz;
    f->gd_ok = 1;
}

/* a byte the game can read, also through the EMS page frame */
static uint8_t gb(const Machine *m, uint32_t a) {
    if (a >= 0xE0000 && a < 0xF0000) { const uint8_t *w = m->cpu.ems_win[(a >> 14) & 3]; if (w) return w[a & 0x3FFF]; }
    return m->mem[a & 0xFFFFF];
}

/* 03CD draws a picture (args: x, y from the bottom, scale / 256, pointer).
 * The rotation was given to 02F1; [86D] = -1: mirrored; [8A9], [8AB] a shift
 * in the picture (smoke, fire); [0DD9] its 16 colours. The game rounds the
 * place to whole pixels and works the scale out in steps of 1/64 (46F0, from
 * the distance [228C]); both are worked out again more precisely, so that an
 * aircraft moves and grows evenly.
 * An aircraft has a large and a small set of pictures (twice as small); the
 * game takes the small one from half size down. At the high resolution the
 * large one still has more to show there, so it is used if it is loaded. */

/* The outside camera keeps the aircraft it follows on the same pixel, but
 * aims in small jerks: the precise place goes up to a third of a pixel back
 * and forth from frame to frame, which the game's rounding hides. An object
 * that has stayed on the pixel in the middle of the view for a while is kept
 * at its mean place. */
static HVert sprite_steady(Hires *h, int obj, int gx, int gy, int mid, HVert p) {
    if (abs(gx - mid) > 1) { h->follow[obj].n = 0; return p; }
    int same = h->follow[obj].n && h->follow[obj].gx == gx && h->follow[obj].gy == gy && h->gen - h->follow[obj].gen <= 1;
    if (!same) { h->follow[obj].n = 0; h->follow[obj].x = p.x; h->follow[obj].y = p.y; }
    h->follow[obj].gx = (int16_t)gx; h->follow[obj].gy = (int16_t)gy;
    if (h->follow[obj].gen == h->gen && same) ; /* another part of the same aircraft (fire, smoke) */
    else {
        if (h->follow[obj].n < 1000) h->follow[obj].n++;
        h->follow[obj].x += (p.x - h->follow[obj].x) / 24.f;
        h->follow[obj].y += (p.y - h->follow[obj].y) / 24.f;
        h->follow[obj].gen = h->gen;
    }
    float w = (h->follow[obj].n - 8) / 16.f;
    w = w < 0.f ? 0.f : w > 1.f ? 1.f : w;
    return (HVert){p.x + (h->follow[obj].x - p.x) * w, p.y + (h->follow[obj].y - p.y) * w};
}
static void sprite(Hires *h, Machine *m, CPU *c, HFrame *f, uint32_t ds, uint32_t ss, uint16_t sp) {
    const uint8_t *mem = m->mem;
    if (!h->spr_ok || !hires_aircraft || !c->wo_len || f->ns >= MAX_SPRITES) return;
    int gx = (int16_t)rw(mem, ss + (uint16_t)(sp + 4)), gy = (int16_t)rw(mem, ss + (uint16_t)(sp + 6));
    int sc = rw(mem, ss + (uint16_t)(sp + 8)), vh = (int16_t)rw(mem, ds + 0x2591);
    uint16_t po = rw(mem, ss + (uint16_t)(sp + 10)), pseg = rw(mem, ss + (uint16_t)(sp + 12));
    if (sc < 1 || vh < 8 || vh > VIEW_MAX) return;
    static uint8_t data[16384];
    uint32_t a = ((uint32_t)pseg << 4) + po;
    Sprite *s = &f->spr[f->ns];
    memset(s, 0, sizeof *s);
    s->ox = (int16_t)rw(mem, ds + 0x08A9); s->oy = (int16_t)rw(mem, ds + 0x08AB);
    float scale = sc / 256.f;

    /* called from the aircraft and effects routine (add sp,0A; inc [bp-30])? */
    uint32_t ret = ((uint32_t)rw(mem, ss + (uint16_t)(sp + 2)) << 4) + rw(mem, ss + sp);
    static const uint8_t site[6] = {0x83, 0xC4, 0x0A, 0xFE, 0x46, 0xD0};
    int have = 0, obj = -1;
    if (ret < 0xA0000 && !memcmp(mem + ret, site, sizeof site)) {
        uint32_t bp = c->r[BP];
#define LOC(o) rw(mem, ss + (uint16_t)(bp - (o)))
        obj = rw(mem, ss + (uint16_t)(bp + 0x0A)) & 0xFF;
        /* the scale from the distance, without the steps */
        uint32_t dist = (uint32_t)rd32(mem, ds + 0x228C), hi = dist >> 16;
        float t;
        if (hi) {
            const uint8_t *tb = mem + ds + 0x12AA + (hi & 0xFF);
            t = (float)tb[0] + ((float)tb[1] - (float)tb[0]) * (float)(dist & 0xFFFF) / 65536.f;
        } else {
            /* the table holds whole numbers, far away the same one a few
             * times: the mean of the entries around */
            float at = (float)dist / 256.f, sum = 0, wt = 0;
            float r = at < 60.f ? 1.f + at / 30.f : 3.f;
            for (int i = (int)ceilf(at - r); i <= at + r; i++) {
                if (i < 0 || i > 256) continue;
                float w = r - fabsf(i - at);
                sum += w * mem[ds + 0x11AA + i]; wt += w;
            }
            t = wt > 0 ? sum / wt : mem[ds + 0x11AA + (dist >> 8)];
        }
        float raw = rw(mem, ds + 0x22EA), fac = h->spr_factor == 0xFFFF ? 1.f : h->spr_factor / 65536.f;
        int g1 = (int)(raw * fac + 0.5f), twice = 0;
        if (hi < 0x100 && (abs(g1 - sc) <= 1 || (twice = abs(2 * g1 - sc) <= 2)) && fabsf(t * 4.f - raw) <= 8.f) scale = t * 4.f * fac * (twice ? 2.f : 1.f) / 256.f;
        /* the same picture in the large set */
        uint16_t idx = LOC(0x14), small, large;
        if (c->r[SI] == 1 && (LOC(4) & 0xFF) == 8) {
            uint16_t k = (uint16_t)((LOC(0x34) & 0xFF) * 2);
            small = rw(mem, ds + (uint16_t)(h->rel->psmall + k)); large = rw(mem, ds + (uint16_t)(h->rel->plarge + k));
        } else {
            uint16_t k = (uint16_t)(c->r[DI] * 2);
            small = rw(mem, ds + (uint16_t)(h->rel->small + k)); large = rw(mem, ds + (uint16_t)(h->rel->large + k));
        }
        uint32_t tab = ((uint32_t)rw(mem, ds + h->rel->tab + 2u) << 4) + rw(mem, ds + h->rel->tab), pg = ((uint32_t)rw(mem, ds + h->rel->page + 2u) << 4) + rw(mem, ds + h->rel->page);
        /* close by the game takes the large set itself (idx >= large): then the
         * picture at hand is the one, and the same step again would end in the
         * next file, with a parachute for a cloud of flak */
        if (small && large > small && idx >= small && idx < large && idx - small < 80 && tab + 4u * 2048 < 0xA0000 && idx < 2048 && large + (idx - small) < 2048 &&
            rw(mem, tab + 4u * idx) == po && rw(mem, tab + 4u * idx + 2) == pseg) {
            uint32_t li = large + (uint32_t)(idx - small), lo = rw(mem, tab + 4 * li), lseg = rw(mem, tab + 4 * li + 2);
            uint8_t page = mem[pg + li];
            int hd = rw(mem, ds + 0x07F7);
            if (page != 0xFF && rw(mem, ds + 0x07F5) && m->ems_on && lseg == 0xE000 && hd > 0 && hd < EMS_HANDLES && m->ems_handle_used[hd]) {
                /* in expanded memory: pages page.. follow each other in the frame */
                size_t k = 0, pos = (size_t)page * 16384 + lo;
                while (k < sizeof data && (int)(pos >> 14) < m->ems_handle_pages[hd]) {
                    size_t len = 16384 - (pos & 16383);
                    if (len > sizeof data - k) len = sizeof data - k;
                    memcpy(data + k, m->ems + (size_t)m->ems_handle_map[hd][pos >> 14] * 16384 + (pos & 16383), len);
                    k += len; pos += len;
                }
                s->img = sprites_get(h->sprites, data, k, &s->key);
            } else {
                uint32_t la = (lseg << 4) + lo;
                size_t k = la < 0xA0000 && page == 0xFF ? 0xA0000 - la : 0;
                s->img = sprites_get(h->sprites, mem + la, k > sizeof data ? sizeof data : k, &s->key);
            }
            /* the same view: half as large, give or take a pixel */
            if (s->img >= 0) { have = 1; scale *= 0.5f; s->ox *= 2.f; s->oy *= 2.f; }
        }
#undef LOC
    }
    if (!have) {
        for (size_t k = 0; k < sizeof data; k++) data[k] = gb(m, a + (uint32_t)k);
        s->img = sprites_get(h->sprites, data, sizeof data, &s->key);
        if (s->img < 0) return;
    }
    uint8_t exact;
    HVert p = lookup_ex(h, gx, gy, &exact);
    if (obj >= 0 && exact) p = sprite_steady(h, obj, gx, gy, (int16_t)rw(mem, ds + 0x2587) + (int16_t)rw(mem, ds + 0x2310), p);
    s->x = p.x;
    s->row = vh - p.y;
    s->scale = scale;
    float w = h->spr_angle * 6.2831853f / 65536.f;
    s->turned = h->spr_angle != 0; s->c = cosf(w); s->s = sinf(w);
    s->mirror = (rw(mem, ds + 0x086D) & 0x8000) != 0;
    for (int i = 0; i < 16; i++) s->cmap[i] = mem[ds + 0x0DD9 + 2 * i];
    HItem *it = new_item(f, IT_SPRITE);
    if (!it) return;
    it->first = (uint32_t)f->ns++; it->n = 1; it->trk = exact;
    c->wo_tag = (uint16_t)(OWN_ITEM + f->ni - 1);
}

static void read_camera(HFrame *f, const uint8_t *mem, uint32_t ds) {
    /* the camera of this frame, for the ground dots. The roll is
     * the full angle in every orientation ([25D0]: the renderer's
     * own frame, which turns with the bank), so the dots are
     * placed on the screen the same way in all of them. */
#define CS_(o) ((int16_t)rw(mem, ds + (o)) < 0 ? -1.0 : 1.0)
#define CM_(o) (rw(mem, ds + (o)) / 65536.0)
    f->cam[0] = rd32(mem, ds + 0x2276); f->cam[1] = rd32(mem, ds + 0x227A); f->cam[2] = rd32(mem, ds + 0x227E);
    f->M[0][0] = CM_(0x224E) * CS_(0x225E);  f->M[0][1] = -CM_(0x2250) * CS_(0x2260); f->M[0][2] = 0;
    f->M[1][0] = -CM_(0x2258) * CS_(0x2268); f->M[1][1] = -CM_(0x225A) * CS_(0x226A); f->M[1][2] = CM_(0x2252) * CS_(0x2262);
    f->M[2][0] = CM_(0x2256) * CS_(0x2266);  f->M[2][1] = CM_(0x225C) * CS_(0x226C);  f->M[2][2] = CM_(0x2254) * CS_(0x2264);
    f->rc = CM_(0x2270) * CS_(0x2274); f->rs = CM_(0x226E) * CS_(0x2272);
    f->cxo = (int16_t)rw(mem, ds + 0x2587) + (int16_t)rw(mem, ds + 0x2310);
    f->cyo = -(double)(int16_t)rw(mem, ds + 0x2314) + (int16_t)rw(mem, ds + 0x2595) + (int16_t)rw(mem, ds + 0x2312);
    f->cam_ok = 1;
#undef CS_
#undef CM_
}

void hires_breakpoint(Hires *h, Machine *m, CPU *c) {
    HFrame *f = &h->fr[h->cur];
    uint8_t *mem = m->mem;
    uint32_t ds = ((uint32_t)c->s[DS] << 4) - h->rel->shift, ss = (uint32_t)c->s[SS] << 4;
    uint16_t sp = c->r[SP];
    h->ds = c->s[DS];
    m->cpu.sh_lo = ds; m->cpu.sh_len = 0x10000;
    m->cpu.sh_tag = h->dtag; m->cpu.sh_fixed = 0x22DE >> 1;
    {
        int w = (int16_t)rw(mem, ds + 0x2583);
        h->vw = w >= 16 && w <= 320 ? w : 320;
        if (f->vw != h->vw) { if (f->ni || f->ne || f->nv) f->vw = -1; else f->vw = h->vw; } /* changed within the frame: not used */
    }
    /* owner tracking: entering and leaving the drawing routines */
    if (h->wo_ok && c->wo_len) {
        uint16_t tag = 0; int leave = 0;
        switch (c->ip) {
        case 0x7621: tag = OWN_GROUND; break;
        case 0x7B42: tag = OWN_POLY; break;
        case 0x7EB6: tag = OWN_SPAN; break;
        case 0x8CEC: tag = OWN_LINE; break;
        case 0x03CD: tag = OWN_OBJECT; break;
        case 0xA0C4: tag = OWN_SKY; break;
        case 0x769A: case 0x7EB5: case 0x9122: case 0x03FD: case 0xA234: case 0xA28F: leave = 1; break;
        }
        if (tag) { if (h->wo_sp < 8) h->wo_stack[h->wo_sp++] = c->wo_tag; c->wo_tag = tag; }
        else if (leave) c->wo_tag = h->wo_sp > 0 ? h->wo_stack[--h->wo_sp] : 0;
    }
    switch (c->ip) {
    case 0x02F1: h->spr_angle = rw(mem, ss + (uint16_t)(sp + 4)); break;
    case 0x9230: h->spr_factor = rw(mem, ss + (uint16_t)(sp + 6)); break;
    case 0x03CD: sprite(h, m, c, f, ds, ss, sp); break;
    case 0x663F: case 0x8A8B: case 0x8C6B:
        rerun_projection(h, m, c);
        break;
    case 0x7FB2: {
        if (f->ne >= MAX_EDGES) break;
        int32_t x1 = (int32_t)(rw(mem, ds + 0x2366) | (uint32_t)rw(mem, ds + 0x2364) << 16);
        int32_t x2 = (int32_t)(rw(mem, ds + 0x236A) | (uint32_t)rw(mem, ds + 0x2368) << 16);
        int32_t y1 = (int32_t)(rw(mem, ds + 0x23FF) | (uint32_t)rw(mem, ds + 0x23FD) << 16);
        int32_t y2 = (int32_t)(rw(mem, ds + 0x236E) | (uint32_t)rw(mem, ds + 0x236C) << 16);
        uint8_t xa, xb;
        HVert a = lookup_ex(h, x1, y1, &xa), b = lookup_ex(h, x2, y2, &xb);
        HEdge *e = &f->edges[f->ne++];
        e->exact1 = xa; e->exact2 = xb;
        e->x1 = a.x; e->y1 = a.y; e->x2 = b.x; e->y2 = b.y;
        e->ix1 = x1; e->iy1 = y1; e->ix2 = x2; e->iy2 = y2;
        e->col = (uint8_t)rw(mem, ds + 0x23D9);
        e->ord = rw(mem, ds + 0x252F);

        break;
    }
    case 0x7B09: ground_frame(h, f, mem, ds); break;
    case 0x7621: {
        h->gitem = -1;
        if (h->dots_ok) {
            read_camera(f, mem, ds);
        }
        if (f->ne > h->pass_start) {
            HItem *it = new_item(f, IT_GROUND);
            /* The scanline renderer works in a frame of its own: the
             * projection already turns the picture by 0, 90, 180 or 270
             * degrees (one of eight orientations, [25D0]), and the renderer
             * fills rows of that frame that run parallel to the horizon,
             * each shifted a little (a shear). The mapping to the screen is
             * measured from the pixels it writes (see 769A). */
            if (it) {
                it->first = (uint32_t)h->pass_start; it->n = (uint16_t)(f->ne - h->pass_start);
                it->orient = (uint8_t)(rw(mem, ds + 0x25D0) & 7);
                it->vtop = (int16_t)rw(mem, ds + 0x2338);
                it->col = 1;
                /* with ground detail off ([233E] = 0, Alt+G) the ground is
                 * drawn plainly, without this frame: left as drawn */
                h->gitem = rw(mem, ds + 0x233E) ? f->ni - 1 : -1;
            }
            if (dbg_on()) fprintf(stderr, "[hires] 7621: [2338]=%d [233A]=%d [233C]=%d [233E]=%d [25D0]=%d\n", (int16_t)rw(mem, ds + 0x2338), (int16_t)rw(mem, ds + 0x233A), (int16_t)rw(mem, ds + 0x233C), (int16_t)rw(mem, ds + 0x233E), rw(mem, ds + 0x25D0));
        }
        h->pass_start = f->ne;
        /* let the CPU mark the pixels the renderer writes, with the
         * scanline ([23FF]) of each */
        int rows = (int16_t)rw(mem, ds + 0x2591);
        uint16_t bseg = rw(mem, ds + 0x2579);
        h->wrows = 0;
        uint32_t wlen = (uint32_t)h->vw * rows;
        if (rows > 0 && rows <= VIEW_MAX && wlen <= 320u * VIEW_MAX && bseg && ((uint32_t)bseg << 4) + wlen <= 0xA0000) {
            memset(h->wmap, 0, wlen);
            c->wt_map = h->wmap; c->wt_lo = (uint32_t)bseg << 4; c->wt_len = wlen;
            c->wt_tag = h->wtag; c->wt_tag_src = ds + 0x23FF;
            h->wseg = bseg; h->wrows = rows;
        }
        break;
    }
    case 0x769A: {
        int rows = c->wt_len ? h->wrows : 0;
        c->wt_len = 0;
        c->wt_tag = NULL;
        if (!rows) break;
        const uint8_t *b = mem + ((uint32_t)h->wseg << 4);
        if (f->gseg != h->wseg) { memset(f->gmask, 0, sizeof f->gmask); f->gseg = h->wseg; }
        for (int i = 0; i < h->vw * rows; i++) if (h->wmap[i]) { f->gmask[i] = 1; f->gval[i] = b[i]; }
        if (h->gitem >= 0 && h->gitem < f->ni) fit_ground(h, &f->items[h->gitem], rows);
        h->gitem = -1;
        break;
    }
    case 0x7B42: {
        h->pending_poly = -1;
        h->line_item = -1;
        uint16_t list = (uint16_t)(rw(mem, ss + (uint16_t)(sp + 4)) + h->rel->shift), a2 = rw(mem, ss + (uint16_t)(sp + 8));
        int n = a2 >> 4;
        if ((a2 & 15) == 15 || n < 3 || n > 32 || f->nv + n > MAX_VERTS) break;
        HItem *it = new_item(f, IT_POLY);
        if (!it) break;
        it->first = (uint32_t)f->nv; it->n = (uint16_t)n;
        for (int i = 0; i < n; i++) {
            uint32_t v = ds + (uint16_t)(list + 8 * i);
            f->verts[f->nv++] = lookup(h, rd32(mem, v), rd32(mem, v + 4));
        }
        it->col = 0xFF; /* not drawn unless confirmed */
        h->pending_poly = f->ni - 1;
        if (h->wo_ok && c->wo_len) c->wo_tag = (uint16_t)(OWN_ITEM + f->ni - 1);
        region_start(h, m, ds, f, f->ni - 1);
        break;
    }
    case 0x7EB6: {
        /* a polygon with flags 15 (small or far away) is drawn as one
         * horizontal span: from the leftmost to the rightmost corner, on
         * the row of the first corner (list DS:2445, [2379] corners). It
         * is redrawn as a band one game pixel high. */
        h->pending_poly = -1;
        int n = (int16_t)rw(mem, ds + 0x2379);
        if (n < 1 || n > 32 || f->nv + 4 > MAX_VERTS) break;
        float x0 = 1e9f, x1 = -1e9f, y = 0;
        for (int i = 0; i < n; i++) {
            uint32_t v = ds + (uint16_t)(0x2445 + 8 * i);
            HVert p = lookup(h, rd32(mem, v), rd32(mem, v + 4));
            if (i == 0) y = p.y;
            x0 = fminf(x0, p.x); x1 = fmaxf(x1, p.x);
        }
        HItem *it = new_item(f, IT_POLY);
        if (!it) break;
        it->first = (uint32_t)f->nv; it->n = 4;
        f->verts[f->nv++] = (HVert){x0, y};
        f->verts[f->nv++] = (HVert){x1 + 1.f, y};
        f->verts[f->nv++] = (HVert){x1 + 1.f, y + 1.f};
        f->verts[f->nv++] = (HVert){x0, y + 1.f};
        it->col = (uint8_t)rw(mem, ds + 0x23D9);
        it->orient = 1;
        if (h->wo_ok && c->wo_len) c->wo_tag = (uint16_t)(OWN_ITEM + f->ni - 1);
        region_start(h, m, ds, f, f->ni - 1);
        break;
    }
    case 0x7BBF:
        if (h->pending_poly >= 0 && h->pending_poly < f->ni) f->items[h->pending_poly].col = (uint8_t)rw(mem, ds + 0x23D9);
        h->pending_poly = -1;
        break;
    case 0x8CEC: {
        h->pending_line = -1;
        uint16_t idx = rw(mem, ss + (uint16_t)(sp + 4));
        if (f->nv + 2 > MAX_VERTS) break;
        HItem *it = new_item(f, IT_LINE);
        if (!it) break;
        it->first = (uint32_t)f->nv; it->n = 2;
        f->verts[f->nv++] = tagged_vert(h, mem, ds, (uint16_t)(0x2445 + 8 * idx));
        f->verts[f->nv++] = tagged_vert(h, mem, ds, (uint16_t)(0x2445 + 8 * idx + 8));
        it->col = 0xFF;
        it->t0 = 0; it->t1 = 1;
        h->pending_line = f->ni - 1;
        if (h->wo_ok && c->wo_len) c->wo_tag = (uint16_t)(OWN_ITEM + f->ni - 1);
        region_start(h, m, ds, f, f->ni - 1);
        break;
    }
    case 0x9122: case 0x7EB5:
        /* end of the line or polygon routine: which pixels did it draw? */
        region_end(h, m, ds, f);
        break;
    case 0x8D26:
        if (h->pending_line >= 0 && h->pending_line < f->ni) f->items[h->pending_line].col = (uint8_t)rw(mem, ds + 0x252B);
        h->pending_line = -1;
        break;
    }
}

/* The pixels each line and polygon drew, from the owner of each pixel:
 * also for those drawn while the CPU's write tracking (region_start) was
 * busy elsewhere, or whose region missed their pixels; those counted as
 * not drawn and stayed as the game drew them. Marks the pixels as known
 * (lmask) and sets the drawn part of those lines; an item without any
 * pixel was not drawn. */
static void items_from_owner(HFrame *f, const uint8_t *buf, int vw, int vh, float bot) {
    static uint32_t cnt[MAX_ITEMS];
    static float t0[MAX_ITEMS], t1[MAX_ITEMS];
    int ni = f->ni;
    for (int k = 0; k < ni; k++) { cnt[k] = 0; t0[k] = 1e9f; t1[k] = -1e9f; }
    for (int y = 0; y < vh; y++)
        for (int x = 0; x < vw; x++) {
            int i = y * vw + x;
            uint32_t o = f->own[i];
            if (o < OWN_ITEM || o - OWN_ITEM >= (uint32_t)ni) continue;
            int k = (int)(o - OWN_ITEM);
            HItem *it = &f->items[k];
            cnt[k]++;
            if (it->type == IT_LINE && !it->trk) {
                const HVert *a = &f->verts[it->first], *b = a + 1;
                float dx = b->x - a->x, dy = b->y - a->y, l2 = dx * dx + dy * dy;
                if (l2 < 1e-6f) l2 = 1e-6f;
                float t = ((x + 0.5f - a->x) * dx + (bot - (y + 0.5f) - a->y) * dy) / l2;
                if (t < t0[k]) t0[k] = t;
                if (t > t1[k]) t1[k] = t;
            }
            if (it->col != 0xFF) { f->lmask[i] = 1; f->lval[i] = buf[i]; }
        }
    for (int k = 0; k < ni; k++) {
        HItem *it = &f->items[k];
        if (it->type == IT_SPRITE) { if (!cnt[k]) it->col = 0xFF; continue; }
        if (it->trk || (it->type != IT_LINE && it->type != IT_POLY)) continue;
        if (!cnt[k]) { it->col = 0xFF; continue; }
        if (it->type == IT_LINE && it->col != 0xFF) {
            const HVert *a = &f->verts[it->first], *b = a + 1;
            float dx = b->x - a->x, dy = b->y - a->y, l2 = dx * dx + dy * dy;
            float ext = 0.5f / sqrtf(l2 < 1e-6f ? 1e-6f : l2);
            it->t0 = fmaxf(0.f, t0[k] - ext); it->t1 = fminf(1.f, t1[k] + ext);
        }
    }
}

/* What is learned about the cockpit of a view (see view_mask) is forgotten
 * when another view comes. That has another size on the screen in most
 * cases, but not always: over the left and the right shoulder in the P-38,
 * for instance. Without this the struts of the one stayed behind in the
 * other as pixels of the cockpit: in the game's own resolution, and without
 * the light of the hour. Such a change shows by itself: at once the 3D frame
 * is on the screen in a good part of what was cockpit. */
static void view_forget(Hires *h) {
    memset(h->vacc, 0, sizeof h->vacc);
    memset(h->ndiff, 0, sizeof h->ndiff); memset(h->nsame, 0, sizeof h->nsame);
    memset(h->island, 0, sizeof h->island);
}
static int view_changed(const Hires *h, const HFrame *p) {
    int cock = 0, open = 0, view = 0, shut = 0;   /* cockpit, and of that now view; view, and of that now cockpit */
    for (int i = 0; i < p->vw * p->vh; i++)
        if (NONVIEW(h, i)) { cock++; open += p->vmask[i]; }
        else if (h->nsame[i] > 2) { view++; shut += !p->vmask[i]; }
    int yes = open > cock / 8 + 100 || (open > cock / 25 + 50 && shut > view / 25 + 50);
    if (dbg_on()) fprintf(stderr, "[hires] cockpit %d open %d view %d shut %d%s\n", cock, open, view, shut, yes ? ": another view" : "");
    return yes;
}

/* The pending frame is completely on the screen once the present routine
 * has returned (it copies the frame during the call): from then on it is
 * used, with the mask of where the screen shows it. Using a frame while it
 * is still being copied mixes old and new pixels; waiting for the next
 * present call (as before) showed the redrawn view one game frame late. */
static void promote(Hires *h, Machine *m) {
    if (h->pend < 0) return;
    HFrame *p = &h->fr[h->pend];
    const uint8_t *vram = m->mem + 0xA0000;
    if (h->ready >= 0) memcpy(h->vprev, h->fr[h->ready].vmask, sizeof h->vprev);
    else memset(h->vprev, 0, sizeof h->vprev);
    int same = 0;
    for (int r = 0; r < p->vh; r++)
        for (int x = 0; x < p->vw; x++) {
            int i = r * p->vw + x;
            p->vmask[i] = vram[(r + p->sy) * 320 + x + p->sx] == p->buf[i];
        }
    if (view_changed(h, p)) view_forget(h);
    for (int r = 0; r < p->vh; r++)
        for (int x = 0; x < p->vw; x++) {
            int i = r * p->vw + x;
            same += p->vmask[i];
            if (!p->vmask[i]) { if (h->ndiff[i] < 65535) h->ndiff[i]++; }
            else if (h->nsame[i] < 65535) h->nsame[i]++;
        }
    view_mask(h, p);
    if (dbg_on()) fprintf(stderr, "[hires] promote: screen=frame %d of %d\n", same, p->vw * p->vh);
    h->ready = h->pend;
    h->pend = -1;
}

void hires_present(Hires *h, Machine *m, CPU *c) {
    h->stamp++;
    HFrame *f = &h->fr[h->cur];
    uint32_t ss = (uint32_t)c->s[SS] << 4;
    uint16_t seg = rw(m->mem, ss + (uint16_t)(c->r[SP] + 6));
    uint32_t ds = data_seg(h);
    if (seg != h->bufseg[0]) { h->bufseg[1] = h->bufseg[0]; h->bufseg[0] = seg; }
    int vh = h->ds ? (int16_t)rw(m->mem, ds + 0x2591) : 0;
    int bot = h->ds ? (int16_t)rw(m->mem, ds + 0x2593) : 0;
    int vw = h->ds ? (int16_t)rw(m->mem, ds + 0x2583) : 0;
    if (h->ds && h->dots_ok && !f->cam_ok) read_camera(f, m->mem, ds);   /* only sky in view */
    /* the present routine copies the view to the screen at [257F] */
    int off = h->ds ? rw(m->mem, ds + 0x257F) : 0, sx = off % 320, sy = off / 320;
    int vok = vw >= 16 && vw <= 320 && vh > 8 && vh <= VIEW_MAX && sx + vw <= 320 && sy + vh <= 200;
    /* watch which screen pixels this present call writes */
    if (vw != h->vacc_vw || vh != h->vacc_vh || off != h->vacc_off) {
        view_forget(h);
        memset(h->lsum, 0, sizeof h->lsum); h->lox = LINE_OX; h->loy = LINE_OY;
        memset(h->psum, 0, sizeof h->psum); h->pox = POLY_OX; h->poy = POLY_OY;
        h->vacc_vh = vh; h->vacc_vw = vw; h->vacc_off = off;
    }
    h->pw_rows = 0;
    if (h->found > 0 && vok && !c->wt_len) {
        uint32_t sp = ss + c->r[SP];
        memset(h->pwmap, 0, 320u * vh);
        c->wt_map = h->pwmap; c->wt_tag = NULL; c->wt_lo = 0xA0000 + (uint32_t)off; c->wt_len = 320u * vh;
        c->ret_lin = ((uint32_t)rw(m->mem, sp + 2) << 4) + rw(m->mem, sp);
        c->ret_sp = 0xFFFF;
        h->pw_rows = vh;
    }
    /* normally done when the previous present call returned */
    promote(h, m);
    /* every view; the rear, up and shoulder views are narrower and placed
     * elsewhere on the screen */
    if (dbg_on()) fprintf(stderr, "[hires] present %04X ni=%d vw=%d vh=%d t=%.0f\n", seg, f->ni, vw, vh, m->time_us / 1000);
    /* also a frame with nothing to redraw (only sky, e.g. the view straight
     * up): the picture then stays high-resolution instead of switching back
     * and forth when a view or a turret turns away from the ground */
    if (h->found > 0 && vok && (f->vw == vw || (!f->vw && !f->ni)) && ((uint32_t)seg << 4) + (uint32_t)vw * vh < 0xA0000) {
        memcpy(f->buf, m->mem + ((uint32_t)seg << 4), (size_t)vw * vh);
        f->own_ok = 0;
        if (c->wo_len == OWN_LEN && h->wo && ((uint32_t)seg << 4) >= OWN_LO && ((uint32_t)seg << 4) + (uint32_t)vw * vh <= OWN_LO + OWN_LEN) {
            memcpy(f->own, h->wo + (((uint32_t)seg << 4) - OWN_LO), (size_t)vw * vh * 2);
            f->own_ok = 1;
            items_from_owner(f, m->mem + ((uint32_t)seg << 4), vw, vh, bot + 1.5f);
            f->vw = vw; f->vh = vh;
        }
        f->vw = vw; f->sx = sx; f->sy = sy;
        /* no record of the renderer's pixels: allow the ground everywhere */
        f->gok = f->gseg == seg;
        if (!f->gok) memset(f->gmask, 1, sizeof f->gmask);
        f->vh = vh;
        f->bot = bot + 1.5f;
        f->time_us = m->time_us;
        f->serial = ++h->serial;
        line_shift(h);
        f->lox = h->lox; f->loy = h->loy;
        f->pox = h->pox; f->poy = h->poy;
        h->pend = h->cur;
        int idle = worker_done(h->worker, 0);
        for (int k = 0; k < 4; k++) if (k != h->pend && k != h->ready && (idle || k != h->job)) { h->cur = k; break; }
        /* still busy with an older frame (a sky full of smoke): this one is
         * drawn when it is asked for, or left out */
        if (h->ahead_n && idle) start_job(h, m, h->pend);
    }
    f = &h->fr[h->cur];
    f->ne = f->nv = f->ni = f->ns = 0;
    f->cam_ok = 0;
    f->vw = 0;
    f->gseg = 0;
    memset(f->lmask, 0, sizeof f->lmask);
    h->pass_start = 0;
    h->pending_poly = h->pending_line = -1;
    f->gd_ok = 0;
    h->ec_ok = 0;
    h->gen++;
}

void hires_present_done(Hires *h, Machine *m, CPU *c) {
    h->stamp++;
    if (h->pw_rows && c->wt_map == h->pwmap) {
        c->wt_len = 0;
        int n = 0;
        for (int i = 0; i < 320 * h->pw_rows; i++)
            if (h->pwmap[i] && i % 320 < h->vacc_vw) { h->vacc[(i / 320) * h->vacc_vw + i % 320] = 1; n++; }
        if (dbg_on()) fprintf(stderr, "[hires] present wrote %d pixels\n", n);
        h->pw_rows = 0;
    }
    promote(h, m);
}

void hires_debug(Hires *h, Machine *m, FILE *out) {
    fprintf(out, "hires: found=%d release=%d dots=%d owner=%d sprites=%d cs=%04X ds=%04X ready=%d", h->found, (int)(h->rel - releases), h->dots_ok, h->wo_ok, h->spr_ok, h->cs, h->ds, h->ready);
    if (h->ready >= 0) {
        const HFrame *f = &h->fr[h->ready];
        int same = 0;
        for (int i = 0; i < f->vw * f->vh; i++) same += m->mem[0xA0000 + (i / f->vw + f->sy) * 320 + i % f->vw + f->sx] == f->buf[i];
        fprintf(out, " vw=%d vh=%d at %d,%d bot=%.1f edges=%d items=%d age=%.0fms same=%.0f%%", f->vw, f->vh, f->sx, f->sy, f->bot, f->ne, f->ni,
                (m->time_us - f->time_us) / 1000, f->vh && f->vw ? 100.0 * same / (f->vw * f->vh) : 0);
    }
    uint32_t ds = data_seg(h);
    if (h->ds) fprintf(out, " [2591]=%d [2593]=%d [2583]=%d [2587]=%d [2595]=%d", (int16_t)rw(m->mem, ds + 0x2591), (int16_t)rw(m->mem, ds + 0x2593),
                       (int16_t)rw(m->mem, ds + 0x2583), (int16_t)rw(m->mem, ds + 0x2587), (int16_t)rw(m->mem, ds + 0x2595));
    fprintf(out, "\n");
    if (getenv("HIRES_ITEMS") && h->ready >= 0) {
        const HFrame *f = &h->fr[h->ready];
        for (int i = 0; i < f->ni; i++) {
            const HItem *it = &f->items[i];
            fprintf(out, "  item %d type %d col %d n %d:", i, it->type, it->col, it->n);
            if (it->type == IT_GROUND) { for (int k = 0; k < it->n; k++) { const HEdge *e = &f->edges[it->first + k]; fprintf(out, " [%.0f,%.0f-%.0f,%.0f o%d c%d]", e->x1, e->y1, e->x2, e->y2, e->ord, e->col); } }
            else for (int k = 0; k < it->n; k++) fprintf(out, " (%.1f,%.1f)", f->verts[it->first + k].x, f->verts[it->first + k].y);
            fprintf(out, "\n");
        }
    }
}

/* ------------------------------------------------------------- drawing */
struct Target {
    uint8_t *dst; int w, h;       /* target (palette indices) */
    int s;                        /* pixels per game pixel */
    float bot;
    const uint8_t *gmask;         /* where ground may be drawn (320 wide), or NULL */
    /* game pixels along the horizon (bgk == BG_HORIZON): there the ground
     * ends exactly at scanline vh (mapping gm) instead of at the game's
     * pixels */
    const uint8_t *bgk; const float *gm; float vh;
    /* sub-pixel shift of the horizon and of what the game ties to it */
    float vshift;
    /* where the pixels come from (SRC_*), or NULL */
    uint8_t *smap;
};

/* Source view (Ctrl+F3): where each pixel of the redrawn view comes from */
enum {
    SRC_GAME,    /* the game's own pixel, scaled up */
    SRC_FILL,    /* background under a redrawn shape, from a neighbouring game pixel */
    SRC_BARE,    /* bare ground, computed at the high resolution */
    SRC_SKY,     /* sky along the horizon */
    SRC_GROUND,  /* redrawn ground shape */
    SRC_POLY,    /* redrawn object (house, building, small far shape) */
    SRC_LINE,    /* redrawn line (road) */
    SRC_KEPT,    /* kept from the game's picture: aircraft, smoke, unknown */
    SRC_SPRITE,  /* redrawn picture of an aircraft, smoke or an explosion */
};
static const uint8_t SRC_RGB[9][3] = {
    {0, 0, 0}, {255, 0, 255}, {0, 255, 255}, {255, 255, 0},
    {40, 90, 255}, {255, 0, 0}, {255, 140, 0}, {255, 255, 255},
    {0, 255, 0},
};

enum { BG_GAME, BG_GROUND, BG_HORIZON, BG_SKY };

typedef void (*SpanFn)(const Target *t, int row, int x0, int x1, void *ctx);

/* Even-odd fill of a set of edges (y pointing up, in game pixels). */
static void fill_edges(const Target *t, const HEdge *e, int n, SpanFn fn, void *ctx) {
    float ymin = 1e9f, ymax = -1e9f;
    for (int i = 0; i < n; i++) {
        ymin = fminf(ymin, fminf(e[i].y1, e[i].y2));
        ymax = fmaxf(ymax, fmaxf(e[i].y1, e[i].y2));
    }
    int r0 = (int)floorf((t->bot - ymax) * t->s - 0.5f), r1 = (int)ceilf((t->bot - ymin) * t->s);
    if (r0 < 0) r0 = 0;
    if (r1 > t->h - 1) r1 = t->h - 1;
    float xs[64];
    for (int r = r0; r <= r1; r++) {
        float y = t->bot - (r + 0.5f) / t->s;
        int k = 0;
        for (int i = 0; i < n && k < 64; i++) {
            float y1 = e[i].y1, y2 = e[i].y2;
            if ((y1 <= y && y < y2) || (y2 <= y && y < y1)) {
                float x = e[i].x1 + (y - y1) * (e[i].x2 - e[i].x1) / (y2 - y1);
                int j = k++;
                while (j > 0 && xs[j - 1] > x) { xs[j] = xs[j - 1]; j--; }
                xs[j] = x;
            }
        }
        for (int i = 0; i + 1 < k; i += 2) {
            float a = xs[i] * t->s - 0.5f, b = xs[i + 1] * t->s - 0.5f;
            if (b < 0 || a >= t->w) continue;
            int x0 = a < 0 ? 0 : (int)ceilf(a), x1 = b >= t->w ? t->w : (int)ceilf(b);
            if (x1 > x0) fn(t, r, x0, x1, ctx);
        }
    }
}

static void fill_poly(const Target *t, const HVert *v, int n, SpanFn fn, void *ctx) {
    HEdge e[34];
    if (n > 32) n = 32;
    for (int i = 0; i < n; i++) {
        const HVert *a = &v[i], *b = &v[(i + 1) % n];
        e[i] = (HEdge){a->x, a->y, b->x, b->y, 0, 0, 0, 0, 0, 0};
    }
    fill_edges(t, e, n, fn, ctx);
}

static void fill_line(const Target *t, HVert a, HVert b, float half, SpanFn fn, void *ctx) {
    float dx = b.x - a.x, dy = b.y - a.y, len = sqrtf(dx * dx + dy * dy);
    if (len < 1e-4f) { dx = 1; dy = 0; len = 1; }
    /* one game pixel thick in the main direction, like the game's lines */
    float px = -dy / len * half, py = dx / len * half;
    float k = fmaxf(fabsf(dx), fabsf(dy)) / len;
    px /= k; py /= k;
    HVert q[4] = {{a.x + px, a.y + py}, {b.x + px, b.y + py}, {b.x - px, b.y - py}, {a.x - px, a.y - py}};
    fill_poly(t, q, 4, fn, ctx);
}

/* The game shades the ground by distance: the colour of a ground polygon
 * gets 0..7 added per scanline of its renderer. When banking, those
 * scanlines run parallel to the horizon. */
#define SHADE_OFF 256
#define SHADE_N 768
/* the exact horizon lies HZ_V above the renderer's first scanline (measured) */
#define HZ_V 0.0f
static inline float map_v(const float *m, float x, float row) { return m[3] * x + m[4] * row + m[5]; }
static inline float map_u(const float *m, float x, float row) { return m[0] * x + m[1] * row + m[2]; }
static inline int ground_row(float v) {
    int g = (int)floorf(v) + SHADE_OFF;
    return g < 0 ? 0 : (g >= SHADE_N ? SHADE_N - 1 : g);
}

typedef struct { uint8_t col, src; } PaintCtx;

static void span_paint(const Target *t, int row, int x0, int x1, void *ctx) {
    const PaintCtx *p = ctx;
    memset(t->dst + (size_t)row * t->w + x0, p->col, (size_t)(x1 - x0));
    if (t->smap) memset(t->smap + (size_t)row * t->w + x0, p->src, (size_t)(x1 - x0));
}

typedef struct { Hires *h; uint8_t kind, col; } MarkCtx;

static void span_mark(const Target *t, int row, int x0, int x1, void *ctx) {
    const MarkCtx *p = ctx;
    (void)t;
    for (int x = x0; x < x1; x++) { p->h->kind1[row * t->w + x] = p->kind; p->h->base1[row * t->w + x] = p->col; }
}

/* col: the shape's number in its ground pass (see draw_ground) */
typedef struct { uint16_t *buf; uint16_t col; } SFillCtx;

static void span_sfill(const Target *t, int row, int x0, int x1, void *ctx) {
    const SFillCtx *p = ctx;
    uint16_t *d = p->buf + (size_t)row * t->w;
    for (int x = x0; x < x1; x++) d[x] = (uint16_t)(p->col + 1);
}

/* The top scanlines just below the horizon are filled the way the game
 * does it: scanline k covers what the shapes cover at y = k + TOP_C, as a
 * whole band (v from k + 1 to k + 2, see V_OFF), with the sides at the
 * higher resolution. Far away the shapes are thin slivers; drawn exactly,
 * they leave gaps that the game does not have (it fills them up to its
 * horizon), and the haze below would show through as a blue band. */
#define TOP_ROWS 3
/* the bare ground's colour along the horizon can lie up to 31 above its
 * base: the game's far ground is a colour of its own (132 and on, while
 * the bare ground nearer by is 108 and on) */
#define BARE_D 32
static float TOP_C = 1.0f;
static void fill_rows(const Target *t, const HEdge *e, int n, SFillCtx *sc, int kmin, int kmax, float voff, float ysh) {
    float xs[64];
    for (int k = kmin; k <= kmax; k++) {
        float y = k + TOP_C + ysh;
        int m = 0;
        for (int i = 0; i < n && m < 64; i++) {
            float y1 = e[i].y1, y2 = e[i].y2;
            if ((y1 <= y && y < y2) || (y2 <= y && y < y1)) {
                float x = e[i].x1 + (y - y1) * (e[i].x2 - e[i].x1) / (y2 - y1);
                int j = m++;
                while (j > 0 && xs[j - 1] > x) { xs[j] = xs[j - 1]; j--; }
                xs[j] = x;
            }
        }
        if (m < 2) continue;
        float vlo = k + voff, vhi = vlo + 1.f;
        int r0 = (int)ceilf((t->bot - vhi) * t->s - 0.5f), r1 = (int)ceilf((t->bot - vlo) * t->s - 0.5f);
        if (r0 < 0) r0 = 0;
        if (r1 > t->h) r1 = t->h;
        for (int r = r0; r < r1; r++)
            for (int i = 0; i + 1 < m; i += 2) {
                float a = xs[i] * t->s - 0.5f, b = xs[i + 1] * t->s - 0.5f;
                if (b < 0 || a >= t->w) continue;
                int x0 = a < 0 ? 0 : (int)ceilf(a), x1 = b >= t->w ? t->w : (int)ceilf(b);
                if (x1 > x0) span_sfill(t, r, x0, x1, sc);
            }
    }
}

/* Thin shapes far away (rivers, field edges, roads as polygons): the game's
 * renderer gives each scanline a span from the leftmost to the rightmost
 * point where the shape's edges pass through that scanline, so a sliver a
 * fraction of a pixel high still fills whole scanlines, over all of its
 * length. Drawn exactly, such a sliver is a hairline or vanishes, and far
 * rivers and lakes disappeared. A shape thinner than THIN_Y pixels is drawn
 * the game's way: per scanline, everything it touches within the scanline's
 * band, with the ends at the higher resolution. */
#define THIN_Y 1.5f
#define THIN_SPAN 4.f
/* where the game's whole y lies in a scanline's band (measured) */
#define CONS_Y 0.01f
static void fill_cons(const Target *t, const HEdge *e0, int n, const HEdge *eh0, int nh, SFillCtx *sc, float voff, float ysh, int klo, int khi) {
    /* the rows from the game's own (whole) y of the corners, so the shape
     * gets the scanlines the game gave it; the sides keep the precise x */
    HEdge e[64], eh[32];
    if (n > 64) n = 64;
    if (nh > 32) nh = 32;
    for (int i = 0; i < n; i++) { e[i] = e0[i]; e[i].y1 = e0[i].iy1 + CONS_Y; e[i].y2 = e0[i].iy2 + CONS_Y; }
    for (int i = 0; i < nh; i++) { eh[i] = eh0[i]; eh[i].y1 = eh0[i].iy1 + CONS_Y; eh[i].y2 = eh0[i].iy2 + CONS_Y; }
    float ymin = 1e9f, ymax = -1e9f;
    for (int i = 0; i < n; i++) { ymin = fminf(ymin, fminf(e[i].y1, e[i].y2)); ymax = fmaxf(ymax, fmaxf(e[i].y1, e[i].y2)); }
    for (int i = 0; i < nh; i++) { ymin = fminf(ymin, fminf(eh[i].y1, eh[i].y2)); ymax = fmaxf(ymax, fmaxf(eh[i].y1, eh[i].y2)); }
    int kmin = (int)floorf(ymin - TOP_C - ysh - 0.5f), kmax = (int)ceilf(ymax - TOP_C - ysh + 0.5f);
    if (kmin < klo) kmin = klo;
    if (kmax > khi) kmax = khi;
    for (int k = kmin; k <= kmax; k++) {
        float ylo = k + TOP_C + ysh - 0.5f, yhi = ylo + 1.f;
        float iv[96][2]; int ni = 0;
        /* each edge's part within the band */
        for (int i = 0; i < n && ni < 64; i++) {
            float y1 = e[i].y1, y2 = e[i].y2, x1 = e[i].x1, x2 = e[i].x2;
            if (fmaxf(y1, y2) < ylo || fminf(y1, y2) >= yhi) continue;
            float xa, xb;
            if (fabsf(y2 - y1) < 1e-6f) { xa = x1; xb = x2; }
            else {
                float ta = (ylo - y1) / (y2 - y1), tb = (yhi - y1) / (y2 - y1);
                if (ta > tb) { float q = ta; ta = tb; tb = q; }
                if (ta < 0.f) ta = 0.f;
                if (tb > 1.f) tb = 1.f;
                xa = x1 + ta * (x2 - x1); xb = x1 + tb * (x2 - x1);
            }
            iv[ni][0] = fminf(xa, xb); iv[ni][1] = fmaxf(xa, xb); ni++;
        }
        /* and what lies between the edges, at the middle of the band */
        float y = 0.5f * (ylo + yhi), xs[64]; int m = 0;
        for (int i = 0; i < n && m < 64; i++) {
            float y1 = e[i].y1, y2 = e[i].y2;
            if ((y1 <= y && y < y2) || (y2 <= y && y < y1)) {
                float x = e[i].x1 + (y - y1) * (e[i].x2 - e[i].x1) / (y2 - y1);
                int j = m++;
                while (j > 0 && xs[j - 1] > x) { xs[j] = xs[j - 1]; j--; }
                xs[j] = x;
            }
        }
        for (int i = 0; i + 1 < m && ni < 96; i += 2) { iv[ni][0] = xs[i]; iv[ni][1] = xs[i + 1]; ni++; }
        /* the horizontal edges within the band */
        for (int i = 0; i < nh && ni < 96; i++) {
            float y = 0.5f * (eh[i].y1 + eh[i].y2);
            if (y < ylo || y >= yhi) continue;
            iv[ni][0] = fminf(eh[i].x1, eh[i].x2); iv[ni][1] = fmaxf(eh[i].x1, eh[i].x2); ni++;
        }
        if (!ni) continue;
        float vlo = k + voff, vhi = vlo + 1.f;
        int r0 = (int)ceilf((t->bot - vhi) * t->s - 0.5f), r1 = (int)ceilf((t->bot - vlo) * t->s - 0.5f);
        if (r0 < 0) r0 = 0;
        if (r1 > t->h) r1 = t->h;
        for (int r = r0; r < r1; r++)
            for (int i = 0; i < ni; i++) {
                /* at least the pixel the point is in */
                float a = iv[i][0] * t->s - 0.5f, b = iv[i][1] * t->s - 0.5f;
                if (b < 0 || a >= t->w) continue;
                int x0 = a < 0 ? 0 : (int)ceilf(a), x1 = b >= t->w ? t->w : (int)ceilf(b);
                if (x1 <= x0) x1 = x0 + 1;
                if (x1 > t->w) x1 = t->w;
                span_sfill(t, r, x0, x1, sc);
            }
    }
}

/* how high a shape is on average: its area (the even-odd spans at 32
 * heights) over its width */
static float shape_height(const HEdge *e, int n) {
    float ymn = 1e9f, ymx = -1e9f, xmn = 1e9f, xmx = -1e9f;
    for (int i = 0; i < n; i++) {
        ymn = fminf(ymn, fminf(e[i].y1, e[i].y2)); ymx = fmaxf(ymx, fmaxf(e[i].y1, e[i].y2));
        xmn = fminf(xmn, fminf(e[i].x1, e[i].x2)); xmx = fmaxf(xmx, fmaxf(e[i].x1, e[i].x2));
    }
    /* only shapes a few pixels high at most: a large shape whose even-odd
     * area comes out small (an odd number of crossings) is not thin */
    if (ymx - ymn > THIN_SPAN || xmx - xmn > 4096.f) return 1e9f;
    double area = 0;
    for (int k = 0; k < 32; k++) {
        float y = ymn + (k + 0.5f) * (ymx - ymn) / 32.f, xs[64]; int m = 0;
        for (int i = 0; i < n && m < 64; i++) {
            float y1 = e[i].y1, y2 = e[i].y2;
            if ((y1 <= y && y < y2) || (y2 <= y && y < y1)) {
                float x = e[i].x1 + (y - y1) * (e[i].x2 - e[i].x1) / (y2 - y1);
                int q = m++;
                while (q > 0 && xs[q - 1] > x) { xs[q] = xs[q - 1]; q--; }
                xs[q] = x;
            }
        }
        for (int i = 0; i + 1 < m; i += 2) area += xs[i + 1] - xs[i];
    }
    area *= (ymx - ymn) / 32.f;
    float w = xmx - xmn;
    return w > 1e-3f ? (float)(area / w) : 0.f;
}

/* The scanline renderer fills the ground in its own frame (u along a
 * scanline, v the scanline; see 7621), and it ignores horizontal edges: its
 * edge lists only describe closed shapes in that sense. So the shapes are
 * filled in that frame too, and every screen pixel then looks up where it
 * lies in that frame. */
static void draw_ground(Hires *h, const HFrame *f, const HItem *it, const Target *t, int mark, const int8_t *shade) {
    const HEdge *e = f->edges + it->first;
    /* compared with the game's pixels in the game's own frame, painted in
     * the precise one */
    const float *gm = !mark && f->gd_ok ? f->gd : it->m;
    int n = it->n, s = t->s;
    float ymin = 1e9f, ymax = -1e9f;
    for (int i = 0; i < n; i++) {
        ymin = fminf(ymin, fminf(e[i].y1, e[i].y2));
        ymax = fmaxf(ymax, fmaxf(e[i].y1, e[i].y2));
    }
    if (n < 2 || ymax < ymin) return;
    /* only the part of the frame that the screen shows */
    float W = (float)t->w / s, H = (float)t->h / s;
    float cu[4] = {map_u(gm, 0, 0), map_u(gm, W, 0), map_u(gm, 0, H), map_u(gm, W, H)};
    float cv[4] = {map_v(gm, 0, 0), map_v(gm, W, 0), map_v(gm, 0, H), map_v(gm, W, H)};
    float umin = 1e9f, umax = -1e9f, vmin = 1e9f, vmax = -1e9f;
    for (int i = 0; i < 4; i++) {
        umin = fminf(umin, cu[i]); umax = fmaxf(umax, cu[i]);
        vmin = fminf(vmin, cv[i]); vmax = fmaxf(vmax, cv[i]);
    }
    umin = floorf(umin) - 1.f; umax = ceilf(umax) + 1.f;
    ymax = fminf(ymax, vmax + 1.f);
    ymin = fmaxf(ymin, vmin - 1.f);
    if (ymax < ymin) return;
    float sbot = ceilf(ymax) + 1.f;
    int sw = (int)((umax - umin) * s), sh = (int)((sbot - floorf(ymin) + 2.f) * s);
    if (sw <= 0 || sh <= 0 || sw > 4096 || sh > 4096) return;
    size_t need = (size_t)sw * sh;
    if (h->sbuf_size < need) {
        free(h->sbuf);
        h->sbuf = malloc(need * sizeof *h->sbuf);
        if (!h->sbuf) { h->sbuf_size = 0; return; }
        h->sbuf_size = need;
    }
    Target ts = {NULL, sw, sh, s, sbot, NULL, NULL, NULL, 0, 0, NULL};
    /* the colour of each shape, by its first edge */
    static uint8_t pcol[MAX_EDGES];
    static int pcov[MAX_EDGES], pok[MAX_EDGES], ptop[MAX_EDGES][2][2], pmaj[MAX_EDGES][2][2];
    if (mark) {
        memset(h->pbad + it->first, 0, (size_t)n); memset(h->pcut + it->first, 0, (size_t)n);
        /* a shape with a house or building standing in it (the lowest
         * corner of a redrawn object inside it): a village or a farm, no
         * ground dots */
        memset(h->pbuilt + it->first, 0, (size_t)n);
        for (int a0 = 0; a0 < n;) {
            int k = a0 + 1;
            while (k < n && e[k].ord == e[a0].ord) k++;
            for (int j = 0; j < f->ni && !h->pbuilt[it->first + a0]; j++) {
                const HItem *o = &f->items[j];
                if (o->type != IT_POLY || o->col == 0xFF) continue;
                /* its lowest corner: where it stands (a roof can reach over
                 * the field behind it on the screen) */
                HVert p = f->verts[o->first];
                for (unsigned q = 1; q < o->n; q++) if (f->verts[o->first + q].y < p.y) p = f->verts[o->first + q];
                {
                    int in = 0;
                    for (int i = a0; i < k; i++) {
                        const HEdge *g = &e[i];
                        if ((g->y1 > p.y) != (g->y2 > p.y) &&
                            p.x < g->x1 + (p.y - g->y1) * (g->x2 - g->x1) / (g->y2 - g->y1)) in ^= 1;
                    }
                    if (in) h->pbuilt[it->first + a0] = 1;
                }
            }
            a0 = k;
        }
    }
    /* at the game's resolution (mark) the shapes are drawn twice: first to
     * compare them with the game's pixels, then without the shapes that
     * disagree */
    for (int attempt = mark ? 0 : 1; attempt < 2; attempt++) {
    memset(h->sbuf, 0, need * sizeof *h->sbuf);
    /* consecutive edges with the same polygon number form a polygon; pass 1
     * fills them exactly, pass 2 redoes the top scanlines like the game */
    int ktop = (int)it->vtop - 1;
    for (int pass = 0; pass < 2; pass++) {
    if (pass == 1) {
        /* clear the band of the top scanlines: v >= ktop - TOP_ROWS + 1 + V_OFF - 0.5 */
        float vlo = (ktop - TOP_ROWS + 1) + V_OFF - 0.5f + t->vshift;
        int rend = (int)ceilf((sbot - vlo) * s - 0.5f);
        if (rend > sh) rend = sh;
        if (rend > 0) memset(h->sbuf, 0, (size_t)rend * sw * sizeof *h->sbuf);
    }
    int a0 = 0;
    while (a0 < n) {
        int k = a0 + 1;
        while (k < n && e[k].ord == e[a0].ord) k++;
        /* an edge that is there twice (a shared side of two parts of one
         * shape) cancels out in the game's even-odd fill; the precise
         * positions may differ a little, so drop both */
        HEdge pe[64], ph[32]; int np = 0, nh = 0;
        uint8_t gone[64] = {0};
        int cnt = k - a0 > 64 ? 64 : k - a0;
        for (int i = 0; i < cnt; i++) {
            const HEdge *a = &e[a0 + i];
            if (gone[i]) continue;
            /* horizontal edges do not count in the even-odd fill, but they
             * do mark where a thin shape ends (see fill_cons) */
            if (a->iy1 == a->iy2) {
                if (nh < 32) { ph[nh] = *a; ph[nh].x1 -= umin; ph[nh].x2 -= umin; nh++; }
                continue;
            }
            for (int j = i + 1; j < cnt; j++) {
                const HEdge *b = &e[a0 + j];
                if (gone[j]) continue;
                if ((a->ix1 == b->ix1 && a->iy1 == b->iy1 && a->ix2 == b->ix2 && a->iy2 == b->iy2) ||
                    (a->ix1 == b->ix2 && a->iy1 == b->iy2 && a->ix2 == b->ix1 && a->iy2 == b->iy1)) { gone[i] = gone[j] = 1; break; }
            }
            if (!gone[i]) {
                pe[np] = *a; pe[np].x1 -= umin; pe[np].x2 -= umin;
                /* the game cuts the shapes off just below its horizon, on
                 * whole scanlines: those corners move with the horizon */
                if (pass == 0 && a->iy1 >= it->vtop - 2 && !a->exact1) pe[np].y1 += t->vshift;
                if (pass == 0 && a->iy2 >= it->vtop - 2 && !a->exact2) pe[np].y2 += t->vshift;
                np++;
            }
        }
        pcol[a0] = e[a0].col;
        if (h->pbad[it->first + a0]) np = nh = 0;
        if (np >= 2 || nh) {
            SFillCtx sc = {h->sbuf, (uint16_t)a0};
            int thin;
            if (np >= 2) thin = shape_height(pe, np) < THIN_Y;
            else { /* only horizontal edges (and one more): thin if low */
                float a = 1e9f, b = -1e9f;
                for (int i = 0; i < np; i++) { a = fminf(a, fminf(pe[i].y1, pe[i].y2)); b = fmaxf(b, fmaxf(pe[i].y1, pe[i].y2)); }
                for (int i = 0; i < nh; i++) { a = fminf(a, ph[i].y1); b = fmaxf(b, ph[i].y1); }
                thin = b - a <= THIN_SPAN;
            }
            if (pass == 0) {
                if (thin) fill_cons(&ts, pe, np, ph, nh, &sc, V_OFF - 0.5f + t->vshift, t->vshift, -100000, 100000);
                else fill_edges(&ts, pe, np, span_sfill, &sc);
            }
            else if (thin) fill_cons(&ts, pe, np, ph, nh, &sc, V_OFF - 0.5f + t->vshift, t->vshift, ktop - TOP_ROWS + 1, ktop);
            else fill_rows(&ts, pe, np, &sc, ktop - TOP_ROWS + 1, ktop, V_OFF - 0.5f + t->vshift, t->vshift);
        }
        a0 = k;
    }
    }
    /* Hairline cracks: where two shapes meet, or a shape becomes a sliver,
     * the precise edges can leave a gap or a strip less than half a game
     * pixel high between scanline-aligned neighbours of the same colour;
     * the game's whole-pixel fill never has those. On the screen they were
     * thin lines across the fields, parallel to the horizon, that came and
     * went as the view moved. Such a strip takes the colour around it. */
    if (s >= 2) {
        int maxl = s / 2;
        for (int iu = 0; iu < sw; iu++) {
            int rs = 0;
            while (rs < sh) {
                uint16_t c = h->sbuf[(size_t)rs * sw + iu];
                int re = rs + 1;
                while (re < sh && h->sbuf[(size_t)re * sw + iu] == c) re++;
                if (rs > 0 && re < sh && re - rs <= maxl) {
                    uint16_t above = h->sbuf[(size_t)(rs - 1) * sw + iu], below = h->sbuf[(size_t)re * sw + iu];
                    if (above && below && pcol[above - 1] == pcol[below - 1] && (!c || pcol[c - 1] != pcol[above - 1]))
                        for (int k = rs; k < re; k++) h->sbuf[(size_t)k * sw + iu] = above;
                }
                rs = re;
            }
        }
    }
    /* onto the screen */
    if (attempt == 0) { memset(pcov, 0, sizeof(int) * (size_t)n); memset(pok, 0, sizeof(int) * (size_t)n); memset(ptop, 0, sizeof ptop[0] * (size_t)n); memset(pmaj, 0, sizeof pmaj[0] * (size_t)n); }
    for (int r = 0; r < t->h; r++) {
        float R = (r + 0.5f) / s;
        for (int x = 0; x < t->w; x++) {
            float X = (x + 0.5f) / s, u = map_u(gm, X, R), v = map_v(gm, X, R);
            int iu = (int)floorf((u - umin) * s), rs = (int)floorf((sbot - v) * s);
            if (iu < 0 || iu >= sw || rs < 0 || rs >= sh) continue;
            uint16_t c = h->sbuf[(size_t)rs * sw + iu];
            if (!c || c > n) continue;
            uint8_t col = pcol[c - 1];
            int gi = (r / s) * (t->w / s) + x / s;
            int cut = h->pcut[it->first + c - 1], top = (int)it->vtop - 1 - (int)floorf(v - t->vshift);
            if (attempt == 1 && cut && top < cut) {
                /* cut off: the colour the game shows on that row */
                if (mark) continue;
                if (t->bgk && t->bgk[gi] == BG_HORIZON) { if (map_v(t->gm, X, R) >= t->vh) continue; }
                else if (t->gmask && !t->gmask[gi]) continue;
                t->dst[(size_t)r * t->w + x] = h->pcutc[it->first + c - 1][top < 0 ? 0 : top];
                if (t->smap) t->smap[(size_t)r * t->w + x] = SRC_GROUND;
                continue;
            }
            if (attempt == 0) {
                /* where the renderer drew: does the shape have the game's
                 * colour there (its colour plus the shading)? The two top
                 * rows of ground, along the game's horizon, count apart:
                 * a field that reaches far beyond the horizon often ends a
                 * row or two below it in the game, with the bare ground
                 * (the haze) above it. Such a field counted as left out,
                 * and showed as coarse blocks along the horizon; now it
                 * is cut off there, and those rows take the colour the
                 * game shows there, as bands that follow the horizon. */
                if (f->gok && f->gmask[gi]) {
                    int d = f->gval[gi] - col, ok = d >= 0 && d < 16;
                    int top = (int)it->vtop - 1 - (int)floorf(v - t->vshift);
                    if (top <= 1) {
                        int k = top < 0 ? 0 : top;
                        ptop[c - 1][k][ok]++;
                        /* the colour the game shows there instead (by majority) */
                        if (!ok) {
                            int *mj = pmaj[c - 1][k];
                            if (!mj[1]) { mj[0] = f->gval[gi]; mj[1] = 1; }
                            else mj[1] += mj[0] == f->gval[gi] ? 1 : -1;
                        }
                    }
                    else { pcov[c - 1]++; pok[c - 1] += ok; }
                }
                h->pid1[gi] = c;
                continue;
            }
            if (t->bgk && t->bgk[gi] == BG_HORIZON) { if (map_v(t->gm, X, R) >= t->vh) continue; }
            else if (t->gmask && !t->gmask[gi]) continue;
            if (mark) { h->kind1[gi] = 1; h->base1[gi] = col; }
            else {
                t->dst[(size_t)r * t->w + x] = shade ? (uint8_t)(col + shade[ground_row(v - t->vshift)]) : col;
                if (t->dst && h->view[f - h->fr].bmask) h->view[f - h->fr].bmask[(size_t)r * t->w + x] = h->pbuilt[it->first + c - 1];
                if (t->smap) t->smap[(size_t)r * t->w + x] = SRC_GROUND;
            }
        }
    }
    /* A shape that covers a fair area where the game shows mostly other
     * colours is not where the game has it: the precise corners far
     * outside the view (a field reaching to the horizon behind the camera,
     * points millions of pixels away) can turn a sliver into half the
     * screen, which then flashed in the colour of the sea or the sky over
     * the ground from frame to frame. Such a shape is left out, and the
     * game's own pixels show there. */
    if (attempt == 0) {
        int any = 0;
        for (int i = 0; i < n; i++)
        {
            /* cut off at the top row, or the two top rows, where the game
             * mostly shows something else there */
            int cut = 0;
            if (ptop[i][0][0] > ptop[i][0][1]) { cut = 1; if (ptop[i][1][0] > ptop[i][1][1]) cut = 2; }
            for (int k = cut; k < 2; k++) { pcov[i] += ptop[i][k][0] + ptop[i][k][1]; pok[i] += ptop[i][k][1]; }
            h->pcut[it->first + i] = (uint8_t)cut;
            h->pcutc[it->first + i][0] = (uint8_t)pmaj[i][0][0]; h->pcutc[it->first + i][1] = (uint8_t)pmaj[i][1][0];
            if (pcov[i] >= 48 && pok[i] * 10 < pcov[i] * 3) { h->pbad[it->first + i] = 1; any = 1; }
        }
        if (any)
            for (int gi = 0; gi < t->w * t->h; gi++)
                if (h->pid1[gi] && h->pid1[gi] <= n && h->pbad[it->first + h->pid1[gi] - 1]) h->keep1[gi] = 1;
        for (int gi = 0; gi < t->w * t->h; gi++) h->pid1[gi] = 0;
    }
    }
}

/* A colour table per scanline of the renderer (index g, SHADE_OFF added)
 * is learned anew from the game's pixels every frame. Near the horizon a
 * row can come out one way in one frame and the other way in the next
 * (the band of haze is one row wider or not), which made those rows
 * flicker. A row only changes once the new value is seen in two frames in
 * a row; rows are counted from the game's horizon vt, which they move
 * with, from 64 above it down to the nearest ground (ST_N in all).
 * Away from the horizon a row that many of the game's pixels agree on
 * takes its new value at once: the bands of the distance shading move
 * with the height and the pitch, and held back a frame they showed as
 * stripes of the neighbouring shade across the fields. */
#define STAB_SURE 16 /* pixels that make a row's value certain */
#define STAB_NEAR 12 /* rows below the horizon that are always held */
static void stabilize(Hires *h, int which, int vt, int *tab, const int *cnt) {
    int16_t *prev = h->st_prev[which], *cand = h->st_cand[which];
    for (int d = 0; d < ST_N; d++) {
        int g = vt - (ST_N - 64) + d + SHADE_OFF;
        if (g < 0 || g >= SHADE_N) continue;
        int cur = tab[g];
        if (!h->st_ok[which] || (cnt && cnt[g] >= STAB_SURE && g <= vt - STAB_NEAR + SHADE_OFF)) { prev[d] = (int16_t)cur; cand[d] = -1; continue; }
        if (cur == prev[d]) cand[d] = -1;
        else if (cand[d] == cur) { prev[d] = (int16_t)cur; cand[d] = -1; }
        else cand[d] = (int16_t)cur;
        tab[g] = prev[d];
    }
    h->st_ok[which] = 1;
}

/* Just below its horizon the game decides from frame to frame whether a
 * corner of a far shape is still in or already cut off (by its rounded
 * horizon), and the shapes there get a thin point one frame and not the
 * next; short roads there are drawn in some frames and not in others. In a
 * strip HOLD_D game pixels high below the precise horizon, a pixel of the
 * redrawn view (anything but the game's own background) only changes its
 * colour when the new colour is there in two frames in a row; the strip is
 * kept per column and distance below the horizon, so it moves with the
 * horizon. Measured while pitching up and down: 3 pixels -23%, 8 pixels
 * with lines and kept pixels -48% of the flicker. */
#define HOLD_D 8
#define HOLD_KEPT 0xFFFE /* hold_cand: the colour now held is a kept pixel */
static void hold_strip(Hires *h, uint8_t *hidx, const uint8_t *hsrc, int HW, int HH, int n, const float *gm, float hz) {
    int J = HOLD_D * n;
    size_t need = (size_t)HW * J;
    if (h->hold_size != need || h->hold_hw != HW) {
        free(h->hold_col); free(h->hold_cand);
        h->hold_col = malloc(need); h->hold_cand = malloc(need * sizeof *h->hold_cand);
        if (!h->hold_col || !h->hold_cand) { free(h->hold_col); free(h->hold_cand); h->hold_col = NULL; h->hold_cand = NULL; h->hold_size = 0; return; }
        h->hold_size = need; h->hold_hw = HW; h->hold_ok = 0;
    }
    if (fabsf(gm[4]) < 0.5f) { h->hold_ok = 0; return; }
    for (int x = 0; x < HW; x++) {
        float X = (x + 0.5f) / n;
        for (int j = 0; j < J; j++) {
            size_t c = (size_t)x * J + j;
            /* the screen row where the scanline is hz - (j + 0.5) / n */
            float v = hz - (j + 0.5f) / n, R = (v - gm[3] * X - gm[5]) / gm[4];
            int r = (int)floorf(R * n);
            if (r < 0 || r >= HH) { h->hold_cand[c] = HOLD_KEPT; continue; }   /* outside the view: nothing to hold on to when it comes in */
            size_t i = (size_t)r * HW + x;
            int cur = hidx[i];
            /* the game's own pixels at once, and also kept ones (an
             * aircraft, an explosion, smoke): those move every frame, and
             * held back they showed the band below the horizon through
             * them; and once such a pixel is gone, what comes after it */
            if (!h->hold_ok || hsrc[i] == SRC_GAME || hsrc[i] == SRC_FILL || hsrc[i] == SRC_KEPT || hsrc[i] == SRC_SPRITE || h->hold_cand[c] == HOLD_KEPT) {
                h->hold_col[c] = (uint8_t)cur; h->hold_cand[c] = hsrc[i] == SRC_KEPT || hsrc[i] == SRC_SPRITE ? HOLD_KEPT : 0xFFFF; continue;
            }
            if (cur == h->hold_col[c]) h->hold_cand[c] = 0xFFFF;
            else if (h->hold_cand[c] == cur) { h->hold_col[c] = (uint8_t)cur; h->hold_cand[c] = 0xFFFF; }
            else { h->hold_cand[c] = (uint16_t)cur; hidx[i] = h->hold_col[c]; }
        }
    }
    h->hold_ok = 1;
}

/* draws all items of a frame into a target */
/* the part of a line the game drew (see 9122) */
static void line_ends(const HFrame *f, const HItem *it, HVert *a, HVert *b) {
    const HVert *v = f->verts + it->first;
    *a = (HVert){v[0].x + it->t0 * (v[1].x - v[0].x) + f->lox, v[0].y + it->t0 * (v[1].y - v[0].y) + f->loy};
    *b = (HVert){v[0].x + it->t1 * (v[1].x - v[0].x) + f->lox, v[0].y + it->t1 * (v[1].y - v[0].y) + f->loy};
}

/* lines of a road pair closer than this are filled between (game pixels) */
#define PAIR_D 1.6f
static float dist2(HVert p, HVert q) { return (p.x - q.x) * (p.x - q.x) + (p.y - q.y) * (p.y - q.y); }

/* distance of point p to the line through a and b */
static float seg_line_dist(HVert p, HVert a, HVert b) {
    float dx = b.x - a.x, dy = b.y - a.y, l = sqrtf(dx * dx + dy * dy);
    if (l < 1e-6f) return sqrtf(dist2(p, a));
    return fabsf((p.x - a.x) * dy - (p.y - a.y) * dx) / l;
}

/* draws all items of a frame into a target */
static void sprite_band(void *v) {
    const struct Band *b = v; const HFrame *f = b->f; const Target *t = b->t;
    for (int i = b->from; i < b->to; i++) {
        const HItem *it = &f->items[i];
        if (it->col == 0xFF || b->h->skip[i]) continue;
        sprites_draw_rows(b->h->sprites, &f->spr[it->first], t->dst, t->smap, SRC_SPRITE, t->w, t->h, t->s, b->y0, b->y1);
    }
}
static void draw_sprites(Hires *h, const HFrame *f, const Target *t, int from, int to) {
    float area = 0;   /* in game pixels, roughly */
    for (int i = from; i < to; i++) if (f->items[i].col != 0xFF) { const Sprite *s = &f->spr[f->items[i].first]; float d = s->scale * 64.f; area += fminf(d * d, (float)(f->vw * f->vh)); }
    int n = area > 8000.f && h->worker ? 3 : 1;
    for (int k = 0; k < n; k++) {
        struct Band *b = &h->band[k];
        b->h = h; b->f = f; b->t = t; b->from = from; b->to = to; b->y0 = t->h * k / n; b->y1 = t->h * (k + 1) / n;
        if (k && !b->w) b->w = worker_create(sprite_band, b);
        if (k && b->w) worker_start(b->w);
    }
    sprite_band(&h->band[0]);
    for (int k = 1; k < n; k++) if (h->band[k].w) worker_wait(h->band[k].w); else sprite_band(&h->band[k]);
}
static void draw_items(Hires *h, const HFrame *f, const Target *t, int mark, const int8_t *shade) {
    static uint8_t paired[MAX_ITEMS];
    memset(paired, 0, (size_t)f->ni);
    for (int i = 0; i < f->ni; i++) {
        const HItem *it = &f->items[i];
        if (it->type != IT_GROUND && (it->col == 0xFF || h->skip[i])) continue;
        if (it->type == IT_GROUND) {
            if (!it->col) draw_ground(h, f, it, t, mark, shade);
        } else if (it->type == IT_LINE) {
            HVert a, b;
            line_ends(f, it, &a, &b);
            if (mark) { MarkCtx mc = {h, 2, it->col}; fill_line(t, a, b, 0.5f, span_mark, &mc); }
            else { PaintCtx pc = {it->col, SRC_LINE}; fill_line(t, a, b, 0.5f, span_paint, &pc); }
            /* The game draws many roads as two lines side by side (there
             * and back, between points a little apart), which make a road
             * two pixels wide. Drawn exactly, a sliver of ground showed
             * between them now and then, so the road flickered between one
             * thick and two thin lines. The space between such a pair is
             * filled as well. */
            if (dist2(a, b) < 4.f) continue;
            for (int j = i - 1; j >= 0 && j >= i - 1; j--) {
                const HItem *o = &f->items[j];
                if (o->type != IT_LINE || o->col != it->col || o->col == 0xFF || h->skip[j] || paired[j]) continue;
                /* a pair is drawn one after the other, there and back: the
                 * end of this line lies next to the start of the other one,
                 * or the other way round */
                {
                    const HVert *va = f->verts + it->first, *vb = f->verts + o->first;
                    if ((va[1].x - va[0].x) * (vb[1].x - vb[0].x) + (va[1].y - va[0].y) * (vb[1].y - vb[0].y) >= 0.f) continue;
                    if (dist2(va[0], vb[1]) > 2.25f && dist2(va[1], vb[0]) > 2.25f) continue;
                }
                /* nearly the same line, side by side: the part of this line
                 * that lies within PAIR_D pixels of the other one */
                HVert c, d;
                line_ends(f, o, &c, &d);
                if (dist2(c, d) < 4.f) continue;
                float sa = seg_line_dist(a, c, d), sb = seg_line_dist(b, c, d);
                if (sa > PAIR_D && sb > PAIR_D) continue;
                /* nearly parallel: at most 1 pixel apart per 8 along */
                if (fabsf(sa - sb) > sqrtf(dist2(a, b)) / 8.f + 0.5f) continue;
                HVert pa = a, pb = b;
                if (sa > PAIR_D) { float u = (sa - PAIR_D) / (sa - sb); pa = (HVert){a.x + u * (b.x - a.x), a.y + u * (b.y - a.y)}; }
                if (sb > PAIR_D) { float u = (PAIR_D - sa) / (sb - sa); pb = (HVert){a.x + u * (b.x - a.x), a.y + u * (b.y - a.y)}; }
                /* between that part and the other line (within its drawn part) */
                float ex = d.x - c.x, ey = d.y - c.y, el = ex * ex + ey * ey;
                HVert q[4] = {pa, pb, pb, pa};
                for (int k = 2; k < 4; k++) {
                    float tt = ((q[k].x - c.x) * ex + (q[k].y - c.y) * ey) / el;
                    if (tt < 0.f) tt = 0.f;
                    if (tt > 1.f) tt = 1.f;
                    q[k] = (HVert){c.x + tt * ex, c.y + tt * ey};
                }
                if (mark) { MarkCtx mc = {h, 2, it->col}; fill_poly(t, q, 4, span_mark, &mc); }
                else { PaintCtx pc = {it->col, SRC_LINE}; fill_poly(t, q, 4, span_paint, &pc); }
                paired[i] = paired[j] = 1;
                break;
            }
        } else if (it->type == IT_SPRITE) {
            int e = i + 1;   /* the pictures that follow each other */
            while (e < f->ni && f->items[e].type == IT_SPRITE) e++;
            if (!mark && f->own_ok) draw_sprites(h, f, t, i, e);
            i = e - 1;
        } else {
            HVert v[32];
            int nv = it->n > 32 ? 32 : it->n;
            /* orient 1: a far shape drawn as one span (7EB6), placed already */
            float sx = it->orient ? 0.f : f->pox, sy = it->orient ? 0.f : f->poy;
            for (int k = 0; k < nv; k++) v[k] = (HVert){f->verts[it->first + k].x + sx, f->verts[it->first + k].y + sy};
            if (mark) { MarkCtx mc = {h, 3, it->col}; fill_poly(t, v, nv, span_mark, &mc); }
            else { PaintCtx pc = {it->col, SRC_POLY}; fill_poly(t, v, nv, span_paint, &pc); }
        }
    }
}

static int dbg_on(void) {
    static int on = -1;
    if (on < 0) on = getenv("SWOTL_DEBUG_HIRES") != NULL;
    return on;
}

static int dbg_why(const char *why, double a, double b) {
    if (dbg_on()) fprintf(stderr, "[hires] no: %s %.0f %.0f\n", why, a, b);
    return 0;
}

/* ground dots (pc/dots.h): points on the ground, projected as the game
 * projects (6B9B, 6667) */
#define DOT_SOFT 0.42f   /* how much darker than the ground */
typedef struct { const HFrame *f; int n; uint32_t *px; int stride, w, h; const uint8_t *mask; float dark; int light; } DotCtx;
/* a dot in the light of the hour (time_of_day=1): weaker, with a soft edge,
 * and paler in the haze, like the ground it lies on. As visible for its size
 * as dots_disc: a dot smaller than a pixel is a weaker pixel */
static void dot_soft(const DotCtx *d, float x, float y, float r, float a) {
    if (r < 0.9f) { a *= r > 0.45f ? sqrtf(r / 0.9f) : 0.7f; r = 0.9f; }
    float out = r * 1.25f + 0.5f, in = r * 0.35f;
    int x0 = (int)floorf(x - out), x1 = (int)ceilf(x + out), y0 = (int)floorf(y - out), y1 = (int)ceilf(y + out);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > d->w - 1) x1 = d->w - 1;
    if (y1 > d->h - 1) y1 = d->h - 1;
    for (int yy = y0; yy <= y1; yy++)
        for (int xx = x0; xx <= x1; xx++) {
            if (!d->mask[yy * d->w + xx]) continue;
            float dx = xx + 0.5f - x, dy = yy + 0.5f - y, t = (out - sqrtf(dx * dx + dy * dy)) / (out - in);
            if (t <= 0) continue;
            if (t > 1) t = 1;
            float k = 1 - DOT_SOFT * a * t * t * (3 - 2 * t);
            uint32_t *p = d->px + (size_t)yy * d->stride + xx, c = *p;
            *p = (c & 0xFF000000u) | (uint32_t)((c >> 16 & 255) * k + .5f) << 16 | (uint32_t)((c >> 8 & 255) * k + .5f) << 8 | (uint32_t)((c & 255) * k + .5f);
        }
}
static void dot_emit(void *v, double wx, double wy, double r, double alpha) {
    DotCtx *d = v; const HFrame *f = d->f;
    double dx = wx - f->cam[0], dy = wy - f->cam[1], dz = -f->cam[2];
    double cx = f->M[0][0] * dx + f->M[0][1] * dy + f->M[0][2] * dz;
    double cy = f->M[1][0] * dx + f->M[1][1] * dy + f->M[1][2] * dz;
    double cz = f->M[2][0] * dx + f->M[2][1] * dy + f->M[2][2] * dz;
    if (cz < 24) return;
    double X = 180.0 * cx / cz, Y = 180.0 * cy / cz;
    double gx = f->rc * X - f->rs * Y + f->cxo, gy = (f->rs * X + f->rc * Y) * (233.0 / 256) + f->cyo;
    float hx = (float)(gx * d->n), hy = (float)((f->bot - gy) * d->n);
    float rp = (float)(r * 180.0 / cz * d->n);
    if (hx < -8 || hy < -8 || hx > d->w + 8 || hy > d->h + 8) return;
    if (d->light) {
        double ray[3] = {dx, dy, dz};
        dot_soft(d, hx, hy, rp, (float)alpha * light_clear(ray, f->cam[2] > 0 ? f->cam[2] : 0));
    } else
    dots_disc(d->px, d->stride, d->w, d->h, d->mask, hx, hy, rp, (float)alpha, d->dark);
}
static void draw_dots(const HFrame *f, int n, int light, int grid, int spacing, uint32_t *px, int stride, int w, int h, const uint8_t *mask) {
    DotsCfg c;
    dots_defaults(&c, 1.0 / 12);   /* the world is in inches */
    if (spacing > 0) c.spacing = spacing * 12.0;
    if (grid) c.jitter = 0;
    DotCtx d = {f, n, px, stride, w, h, mask, c.dark, light};
    dots_ground(&c, f->cam[0], f->cam[1], f->cam[2], dot_emit, &d);
}

/* the light at one row of corners of the game's pixels (see draw_dots for
 * the projection, here the other way round) */
static void light_row(const HFrame *f, int W, double y, float *glow, float *haze) {
    double b = (f->bot - y - f->cyo) * (256.0 / 233);
    for (int x = 0; x <= W; x++) {
        double a = x - f->cxo, X = f->rc * a + f->rs * b, Y = -f->rs * a + f->rc * b, d[3];
        for (int i = 0; i < 3; i++) d[i] = f->M[0][i] * X + f->M[1][i] * Y + f->M[2][i] * 180;
        light_ray(d, f->cam[2] > 0 ? f->cam[2] : 0, glow + x, haze + x);
    }
}

/* the redrawn view of frame number k at n times the resolution, in
 * h->view[k]. It may run on the worker thread: it uses the frame and what
 * belongs to this step in h, nothing the capture changes. */
static void build_view(Hires *h, int k, int n, int hold) {
    const HFrame *f = &h->fr[k];
    HView *V = &h->view[k];
    const int vh = f->vh, W = f->vw, HW = W * n, HH = vh * n;
    const uint8_t *src = f->buf;

    memset(h->skip, 0, sizeof h->skip);

    /* 1. coverage at the game's resolution */
    Target t1 = {NULL, W, vh, 1, f->bot, f->gmask, NULL, NULL, 0, 0, NULL};
    memset(h->kind1, 0, (size_t)W * vh);
    memset(h->keep1, 0, (size_t)W * vh);
    draw_items(h, f, &t1, 1, NULL);

    /* 2. depth shading of the ground per row: the game adds 0..7 to the base
     * colour of a ground polygon depending on the distance */
    /* the mapping of the (last) ground pass */
    static const float gm0[6] = {1, 0, 0, 0, -1, 0};
    const float *gm = gm0;
    float gvtop = 0;
    int gfound = 0;
    for (int i = 0; i < f->ni; i++) if (f->items[i].type == IT_GROUND) {
        gfound = !f->items[i].col;
        if (gfound) { gm = f->items[i].m; gvtop = f->items[i].vtop; }
    }
#define GROW(x, row) ground_row(map_v(gm, (x), (row)))
    static int8_t shade[SHADE_N];
    static int shc[SHADE_N][BARE_D];
    int have[SHADE_N];
    memset(shc, 0, sizeof shc);
    for (int r = 0; r < vh; r++)
        for (int x = 0; x < W; x++) {
            int i = r * W + x;
            if (h->kind1[i] != 1) continue;
            int d = src[i] - h->base1[i];
            if (d >= 0 && d < 16) shc[GROW(x + 0.5f, r + 0.5f)][d]++;
        }
    static int shn[SHADE_N], bshn[SHADE_N];
    for (int g = 0; g < SHADE_N; g++) {
        int best = -1;
        for (int d = 0; d < 16; d++) if (shc[g][d] && (best < 0 || shc[g][d] > shc[g][best])) best = d;
        have[g] = best >= 0;
        shade[g] = (int8_t)(best >= 0 ? best : 0);
        shn[g] = best >= 0 ? shc[g][best] : 0;
    }
    for (int g = 0; g < SHADE_N; g++) if (!have[g]) {
        for (int d = 1; d < SHADE_N; d++) {
            if (g - d >= 0 && have[g - d]) { shade[g] = shade[g - d]; break; }
            if (g + d < SHADE_N && have[g + d]) { shade[g] = shade[g + d]; break; }
        }
    }
    int gbase;
    /* the bare ground (no polygon) has its own colour with the same shading:
     * the most common colour minus shade where the renderer drew nothing
     * of ours */
    {
        static int bc[256];
        memset(bc, 0, sizeof bc);
        if (f->gok)
            for (int i = 0; i < W * vh; i++)
                if (f->gmask[i] && !h->kind1[i] && src[i] == f->gval[i])
                    bc[(uint8_t)(src[i] - shade[GROW(i % W + 0.5f, i / W + 0.5f)])]++;
        int best = -1;
        for (int c = 0; c < 256; c++) if (bc[c] && (best < 0 || bc[c] > bc[best])) best = c;
        gbase = best;
    }

    /* the shading of the bare ground; its farthest rows are the blue haze
     * just below the horizon */
    static int8_t bshade[SHADE_N];
    memcpy(bshade, shade, sizeof bshade);
    memset(bshn, 0, sizeof bshn);
    if (f->gok && gbase >= 0) {
        memset(shc, 0, sizeof shc);
        for (int i = 0; i < W * vh; i++) {
            if (!f->gmask[i] || src[i] != f->gval[i]) continue;
            int g = GROW(i % W + 0.5f, i / W + 0.5f);
            int d = src[i] - gbase;
            if (!h->kind1[i] && d >= 0 && d < BARE_D) shc[g][d]++;
        }
        for (int g = 0; g < SHADE_N; g++) {
            int best = -1;
            for (int d = 0; d < BARE_D; d++) if (shc[g][d] && (best < 0 || shc[g][d] > shc[g][best])) best = d;
            have[g] = best >= 0;
            if (best >= 0) { bshade[g] = (int8_t)best; bshn[g] = shc[g][best]; }
        }
        for (int g = 0; g < SHADE_N; g++) if (!have[g]) {
            for (int d = 1; d < SHADE_N; d++) {
                if (g - d >= 0 && have[g - d]) { bshade[g] = bshade[g - d]; break; }
                if (g + d < SHADE_N && have[g + d]) { bshade[g] = bshade[g + d]; break; }
            }
        }
    }
#define BARE(gr) (gbase + bshade[gr])
    {
        static int tmp[SHADE_N];
        int vt = (int)gvtop;
        if (gfound) {
            for (int g = 0; g < SHADE_N; g++) tmp[g] = shade[g];
            stabilize(h, 0, vt, tmp, shn);
            for (int g = 0; g < SHADE_N; g++) shade[g] = (int8_t)tmp[g];
            /* the bare ground as colours, not as steps: the same colour can
             * come out as base 109 + 6 in one frame and 108 + 7 in the
             * next, and holding back the step alone gave a band of the
             * wrong colour for a frame */
            int boff = gbase >= 0 ? gbase : 0;
            for (int g = 0; g < SHADE_N; g++) tmp[g] = boff + bshade[g];
            stabilize(h, 1, vt, tmp, bshn);
            for (int g = 0; g < SHADE_N; g++) bshade[g] = (int8_t)(tmp[g] - boff);
        }
    }

    /* 3. background: the game's picture with the redrawn shapes (and one
     * pixel around them) filled from the nearest pixel of the same kind
     * (ground or sky) in the same row; if the row has none, from the row
     * below (ground) or above (sky) */
    uint8_t *unres = h->exp1; /* scratch */
    /* any of the three rows round r has a shape in this column */
    uint8_t col3[322]; col3[0] = col3[W + 1] = 0;
    for (int r = 0; r < vh; r++) {
        const uint8_t *k0 = h->kind1 + (r > 0 ? r - 1 : r) * W, *k1 = h->kind1 + r * W, *k2 = h->kind1 + (r < vh - 1 ? r + 1 : r) * W;
        for (int x = 0; x < W; x++) col3[x + 1] = k0[x] | k1[x] | k2[x];
        for (int x = 0; x < W; x++) {
            int i = r * W + x, cov = (col3[x] | col3[x + 1] | col3[x + 2]) != 0;
            /* pixels a line or object routine drew are not background */
            if (f->lmask[i] && src[i] == f->lval[i]) cov = 1;
            h->other1[i] = (uint8_t)cov; /* temporarily: covered mask */
            h->cov1[i] = (uint8_t)cov;
        }
        /* the nearest background pixel of the same kind to the left and to
         * the right (at the same distance: the left one) */
        int16_t right[320]; int near[2] = {-1, -1};
        for (int x = W - 1; x >= 0; x--) {
            int i = r * W + x, cls = f->gmask[i] != 0;
            right[x] = (int16_t)near[cls];
            if (!h->other1[i]) near[cls] = x;
        }
        near[0] = near[1] = -1;
        for (int x = 0; x < W; x++) {
            int i = r * W + x, cls = f->gmask[i] != 0;
            unres[i] = 0;
            if (!h->other1[i]) { h->bg1[i] = src[i]; near[cls] = x; continue; }
            int lx = near[cls], rx = right[x];
            if (lx >= 0 && (rx < 0 || x - lx <= rx - x)) h->bg1[i] = src[r * W + lx];
            else if (rx >= 0) h->bg1[i] = src[r * W + rx];
            else unres[i] = 1;
        }
    }
    for (int r = 0; r < vh; r++)
        for (int x = 0; x < W; x++) {
            int i = r * W + x;
            if (unres[i] && !f->gmask[i]) { h->bg1[i] = r > 0 ? h->bg1[i - W] : src[i]; unres[i] = 0; }
        }
    for (int r = vh - 1; r >= 0; r--)
        for (int x = 0; x < W; x++) {
            int i = r * W + x;
            if (unres[i]) h->bg1[i] = r < vh - 1 ? h->bg1[i + W] : src[i];
        }

    /* 3b. the bare ground and the horizon at the higher resolution. Where the
     * renderer drew ground that none of the redrawn shapes covers, the game
     * shows the bare ground colour (gbase plus the shading); taking those
     * pixels from the game's picture would bring back its staircase edges
     * next to the redrawn shapes. Along the horizon the ground ends at the
     * exact horizon line instead of at the game's pixels. Only when the
     * mapping and the renderer's pixels are known. */
    memset(h->bgk1, BG_GAME, (size_t)W * vh);
    /* the frame to paint in: gm is the game's own, measured from its pixels,
     * and tells which pixel is what; dm is the precise one (ground_frame) */
    const float *dm = f->gd_ok ? f->gd : gm;
    float gvh = f->gd_ok ? f->ghz : gvtop + HZ_V;
    int precise = gfound && f->gok && gbase >= 0;
    /* sky colour per scanline of the renderer's frame (see below) */
    static uint8_t skytab[SHADE_N];
    int skyok = 0;
    if (precise) {
        /* near[]: within 3 pixels of a redrawn ground shape (sky1 as scratch) */
        uint8_t *rowmax = h->exp1, *near = h->sky1;
        for (int r = 0; r < vh; r++)
            for (int x = 0; x < W; x++) {
                int v = 0;
                for (int dx = -3; dx <= 3 && !v; dx++) { int xx = x + dx; if (xx >= 0 && xx < W && h->kind1[r * W + xx] == 1) v = 1; }
                rowmax[r * W + x] = (uint8_t)v;
            }
        for (int r = 0; r < vh; r++)
            for (int x = 0; x < W; x++) {
                int v = 0;
                for (int dy = -3; dy <= 3 && !v; dy++) { int yy = r + dy; if (yy >= 0 && yy < vh && rowmax[yy * W + x]) v = 1; }
                near[r * W + x] = (uint8_t)v;
            }
        float band = 0.5f * (fabsf(dm[3]) + fabsf(dm[4])) + (f->gd_ok ? 2.5f : 1.5f);
        /* how far the scanline changes within one game pixel */
        float dv = 0.5f * (fabsf(gm[3]) + fabsf(gm[4]));
        for (int r = 0; r < vh; r++)
            for (int x = 0; x < W; x++) {
                int i = r * W + x;
                float v = map_v(gm, x + 0.5f, r + 0.5f), d = map_v(dm, x + 0.5f, r + 0.5f) - gvh;
                int bare1 = BARE(ground_row(v)), bare = bare1;
                /* the ground the renderer drew here, also where a line or
                 * object of the game has drawn over it since: taking the
                 * game's pixels (or a neighbour) there brings back its whole
                 * pixel steps, which jump with every rounding of the game */
                int g = -1;
                if (f->gmask[i]) {
                    if (src[i] == f->gval[i]) g = src[i];
                    else if (f->lmask[i] && src[i] == f->lval[i]) g = f->gval[i];
                }
                /* bare ground of the scanline here or of one the game pixel
                 * also touches (the game shades per scanline of its own).
                 * Also a shade of the bare ground one step off: near the
                 * boundary of two shades the game's scanlines do not quite
                 * follow the fitted frame, and such a pixel was kept as the
                 * game drew it, a whole game pixel amid the redrawn bands;
                 * along the boundary these made thin dashed lines across the
                 * ground, flickering as the view turned or pitched. */
                int gb0 = BARE(ground_row(v - dv - 1.f)), gb1 = BARE(ground_row(v + dv + 1.f));
                int bareish = g >= 0 && (g == bare1 || g == BARE(ground_row(v - dv)) || g == BARE(ground_row(v + dv)) ||
                                         (gbase >= 0 && g >= (gb0 < gb1 ? gb0 : gb1) && g <= (gb0 < gb1 ? gb1 : gb0) && g - gbase >= 0 && g - gbase < 16));
                if (h->keep1[i] && !h->kind1[i]) continue; /* as the game drew it */
                if (fabsf(d) < band) {
                    h->bgk1[i] = BG_HORIZON;
                    if (d < 0) h->bg1[i] = (uint8_t)bare;
                } else if (g >= 0 && (near[i] || bareish)) {
                    h->bgk1[i] = BG_GROUND;
                    h->bg1[i] = (uint8_t)bare;
                }
            }
        /* the sky next to the horizon: the nearest sky pixel in the row that
         * is not along the horizon, else the one above */
        for (int r = 0; r < vh; r++)
            for (int x = 0; x < W; x++) {
                int i = r * W + x;
                if (h->bgk1[i] != BG_HORIZON) continue;
                int best = -1;
                for (int dd = 1; dd < W && best < 0; dd++) {
                    if (x - dd >= 0 && h->bgk1[i - dd] == BG_GAME && !f->gmask[i - dd] && !h->other1[i - dd]) best = i - dd;
                    else if (x + dd < W && h->bgk1[i + dd] == BG_GAME && !f->gmask[i + dd] && !h->other1[i + dd]) best = i + dd;
                }
                h->sky1[i] = best >= 0 ? src[best] : r > 0 ? (h->bgk1[i - W] == BG_HORIZON ? h->sky1[i - W] : h->bg1[i - W]) : src[i];
                if (map_v(dm, x + 0.5f, r + 0.5f) >= gvh) h->bg1[i] = h->sky1[i];
            }
        /* the sky at the higher resolution. The game draws it in bands
         * parallel to the horizon, one colour per scanline of the
         * renderer's frame, tied to its rounded horizon like the ground's
         * shading; taken from its pixels, the bands came out as steps of
         * whole game pixels that jumped with every rounding (most of all
         * along the horizon). The colour per scanline is learned from the
         * game's sky and drawn at the precise horizon. */
        {
            static uint16_t sc[SHADE_N][256];
            memset(sc, 0, sizeof sc);
            for (int i = 0; i < W * vh; i++) {
                if (f->gmask[i] || h->cov1[i]) continue;
                float v = map_v(gm, i % W + 0.5f, i / W + 0.5f);
                if (v < gvtop) continue;
                uint16_t *c = sc[ground_row(v)] + src[i];
                if (*c < 65535) (*c)++;
            }
            int have[SHADE_N], n = 0;
            for (int g = 0; g < SHADE_N; g++) {
                int best = -1;
                for (int c = 0; c < 256; c++) if (sc[g][c] && (best < 0 || sc[g][c] > sc[g][best])) best = c;
                have[g] = best >= 0 && sc[g][best] >= 4;
                if (have[g]) { skytab[g] = (uint8_t)best; n++; }
            }
            int lo = SHADE_N, hi = -1;
            for (int g = 0; g < SHADE_N; g++) if (have[g]) { if (g < lo) lo = g; hi = g; }
            /* rows without enough sky: the colour of the nearest row that
             * has it (just above the horizon: the row above) */
            for (int g = 0; g < SHADE_N; g++) if (!have[g] && n) {
                for (int dd = 1; dd < SHADE_N; dd++) {
                    if (g + dd < SHADE_N && have[g + dd]) { skytab[g] = skytab[g + dd]; break; }
                    if (g - dd >= 0 && have[g - dd]) { skytab[g] = skytab[g - dd]; break; }
                }
            }
            skyok = n >= 2;
            if (skyok) {
                static int tmp[SHADE_N];
                for (int g = 0; g < SHADE_N; g++) tmp[g] = skytab[g];
                stabilize(h, 2, (int)gvtop, tmp, NULL);
                for (int g = 0; g < SHADE_N; g++) skytab[g] = (uint8_t)tmp[g];
            }
            if (skyok)
                for (int r = 0; r < vh; r++)
                    for (int x = 0; x < W; x++) {
                        int i = r * W + x;
                        /* what is behind redrawn things too: a precise
                         * aircraft covers less than the game's pixels */
                        int behind = h->cov1[i] && f->own_ok && hires_aircraft && f->own[i] >= OWN_ITEM;
                        if (h->bgk1[i] != BG_GAME || f->gmask[i] || (h->cov1[i] && !behind)) continue;
                        float v = map_v(gm, x + 0.5f, r + 0.5f);
                        if (v < gvtop) continue;
                        int g = ground_row(v);
                        if (g < lo || g > hi + 1) continue;
                        if (behind || src[i] == skytab[g] || src[i] == skytab[ground_row(v - dv)] || src[i] == skytab[ground_row(v + dv)])
                            h->bgk1[i] = BG_SKY;
                    }
        }
    }

    /* 4. what the redraw gives at the game's resolution, and which of the
     * game's pixels are kept as they are (aircraft, smoke, explosions) */
    for (int i = 0; i < W * vh; i++) {
        int k = h->kind1[i];
        h->exp1[i] = k == 0 ? h->bg1[i] : (uint8_t)(h->base1[i] + (k == 1 ? shade[GROW(i % W + 0.5f, i / W + 0.5f)] : 0));
    }
    /* With the owner of each pixel known, that decides: kept is what a
     * routine drew that is not redrawn (aircraft, smoke, explosions, a
     * line or shape that is left out, anything unknown), and the ground
     * under a ground shape that was left out. (This replaces the guesses
     * by colour of 0.2.10-0.2.12, which gave the same picture.) Without
     * it (a frame whose owners are not known) every pixel that differs
     * from the redraw is kept. */
    if (f->own_ok) {
        for (int i = 0; i < W * vh; i++) {
            uint16_t o = f->own[i];
            int keep;
            if (o >= OWN_ITEM) keep = o - OWN_ITEM >= (unsigned)f->ni || f->items[o - OWN_ITEM].col == 0xFF;
            else if (o == OWN_GROUND) keep = !f->gok || !f->gmask[i] || src[i] != f->gval[i] ||
                                             (h->keep1[i] && !h->kind1[i]);
            else keep = o != OWN_SKY;
            h->other1[i] = (uint8_t)keep;
        }
    }
    else
        for (int i = 0; i < W * vh; i++) h->other1[i] = src[i] != h->exp1[i];

    /* 5. redraw at n times the resolution */
    size_t need = (size_t)HW * HH;
    if (V->size < need) {
        free(V->hidx); free(V->hsrc); free(V->bmask);
        V->hidx = malloc(need); V->hsrc = malloc(need); V->bmask = malloc(need);
        V->size = need;
        if (!V->hidx || !V->hsrc || !V->bmask) { free(V->hidx); free(V->hsrc); free(V->bmask); memset(V, 0, sizeof *V); return; }
    }
    for (int r = 0; r < HH; r++) {
        const uint8_t *b = h->bg1 + (r / n) * W, *k = h->bgk1 + (r / n) * W, *sk = h->sky1 + (r / n) * W, *cv = h->cov1 + (r / n) * W;
        uint8_t *d = V->hidx + (size_t)r * HW, *ds = V->hsrc + (size_t)r * HW;
        float R = (r + 0.5f) / n;
        for (int x = 0; x < W; x++) {
            if (k[x] == BG_GAME) { memset(d + x * n, b[x], (size_t)n); memset(ds + x * n, cv[x] ? SRC_FILL : SRC_GAME, (size_t)n); continue; }
            for (int xx = 0; xx < n; xx++) {
                float X = (x * n + xx + 0.5f) / n, v = map_v(dm, X, R);
                int ground = k[x] == BG_GROUND || (k[x] == BG_HORIZON && v < gvh);
                d[x * n + xx] = ground ? (uint8_t)BARE(ground_row(v)) : skyok ? skytab[ground_row(v)] : sk[x];
                ds[x * n + xx] = ground ? SRC_BARE : SRC_SKY;
            }
        }
    }
    Target tn = {V->hidx, HW, HH, n, f->bot, f->gmask, precise ? h->bgk1 : NULL, dm, gvh, 0.f, V->hsrc};
    memset(V->bmask, 0, need);
    draw_items(h, f, &tn, 0, shade);
    for (int r = 0; r < vh; r++)
        for (int x = 0; x < W; x++)
            if (h->other1[r * W + x])
                for (int yy = 0; yy < n; yy++) {
                    memset(V->hidx + (size_t)(r * n + yy) * HW + x * n, src[r * W + x], (size_t)n);
                    memset(V->hsrc + (size_t)(r * n + yy) * HW + x * n, SRC_KEPT, (size_t)n);
                }
    /* the strip below the horizon (upright only, where the precise
     * horizon is known) */
    if (precise && f->gd_ok && hold) hold_strip(h, V->hidx, V->hsrc, HW, HH, n, dm, gvh);
    else h->hold_ok = 0;
    V->serial = f->serial; V->n = n;
    if (dbg_on()) {
        int no = 0, ns = 0, nl = 0, np = 0, nu = 0;
        for (int i = 0; i < W * vh; i++) no += h->other1[i];
        for (int i = 0; i < f->ni; i++) {
            if (f->items[i].type == IT_LINE) { nl++; ns += h->skip[i]; }
            if (f->items[i].type == IT_POLY) { np++; nu += f->items[i].col == 0xFF; }
        }
        { int bk = 0, bm = 0;
          if (gbase >= 0) for (int i = 0; i < W * vh; i++) if (f->gok && f->gmask[i] && !h->kind1[i] && src[i] == f->gval[i]) { bk++; bm += src[i] == BARE(GROW(i % W + 0.5f, i / W + 0.5f)); }
          fprintf(stderr, "[hires] bare ground %d px, base %d match %.1f%%", bk, gbase, bk ? 100.0 * bm / bk : 0);
          { int unk = 0; for (int i = 0; i < W * vh; i++) unk += f->gok && f->gmask[i] && src[i] == f->gval[i] && h->bgk1[i] == BG_GAME && !h->kind1[i]; fprintf(stderr, " unknown %d", unk); }
          fprintf(stderr, "\n"); }
        { int gk = 0, gm = 0; for (int i = 0; i < W * vh; i++) if (h->kind1[i] == 1) { gk++; gm += h->exp1[i] == src[i]; }
          fprintf(stderr, "[hires] ground pixels %d match %.1f%%\n", gk, gk ? 100.0 * gm / gk : 0); }
        fprintf(stderr, "[hires] frame %llu items %d edges %d lines %d skipped %d polys %d unconfirmed %d other %d gseg %04X\n",
                (unsigned long long)f->serial, f->ni, f->ne, nl, ns, np, nu, no, f->gseg);
    }
}
static void build_job(void *v) {
    Hires *h = v;
    const HFrame *f = &h->fr[h->job];
    if (f->vw >= 16 && f->vw <= 320 && h->job_n >= 2 && h->job_n <= 8) build_view(h, h->job, h->job_n, h->job_hold);
}

int hires_compose(Hires *h, Machine *m, int n, uint32_t *out) {
    if (!h || h->found <= 0 || h->ready < 0 || n < 2 || n > 8) return 0;
    if (m->vmode != 0x13 || m->planar) return dbg_why("mode", m->vmode, m->planar);
    const HFrame *f = &h->fr[h->ready];
    if (m->time_us - f->time_us > 500000.0) return dbg_why("age", m->time_us - f->time_us, 0);
    const int vh = f->vh, W = f->vw, sx = f->sx, sy = f->sy;
    if (W < 16 || W > 320) return dbg_why("width", W, 0);
    const uint8_t *src = f->buf, *vram = m->mem + 0xA0000;
#define SCR(i) (((i) / W + sy) * 320 + (i) % W + sx)

    /* the 3D view must take a fair part of the screen, and the screen must
     * still show this frame or the one being copied (not the map or a menu) */
    const HFrame *pf = h->pend >= 0 ? &h->fr[h->pend] : NULL;
    const uint8_t *nxt = pf && pf->vw == W && pf->vh == vh && pf->sx == sx && pf->sy == sy ? pf->buf : src;
    int same = 0, live = 0;
    for (int i = 0; i < W * vh; i++)
        if (f->vmask[i]) { same++; live += vram[SCR(i)] == src[i] || vram[SCR(i)] == nxt[i]; }
    if (same < W * vh / 4) return dbg_why("same", same, W * vh);
    if (live < same / 2) return dbg_why("live", live, same);
    if (dbg_on()) fprintf(stderr, "[hires] ok serial %llu same %d\n", (unsigned long long)f->serial, same);

    int HW = W * n, HH = vh * n;
    HView *V = &h->view[h->ready];
    if (m->hires_keep && !h->worker && !h->ahead_n) h->worker = worker_create(build_job, h);
    h->ahead_n = m->hires_keep ? n : 0;
    if (h->worker && m->hires_keep) {
        /* not drawn yet: wait a little, but never hold up the game for it.
         * The last picture then stays until the next refresh; waiting here
         * made the game fall behind, and to catch up it drew more frames,
         * each waited for in turn: a hitch at every big explosion */
        int busy = !worker_done(h->worker, 0), mine = h->job == h->ready;
        if (!busy && (V->serial != f->serial || V->n != n)) { start_job(h, m, h->ready); busy = mine = 1; }
        if (busy && mine) busy = !worker_done(h->worker, 3);
        if ((busy && mine) || (busy && (V->serial != f->serial || V->n != n))) {
            if (h->look.out == out && h->look.n == n && h->look.vw == W && h->look.vh == vh && m->time_us - h->kept_us < 150000.0) return 1;
            worker_wait(h->worker);
        }
    }
    if (V->serial != f->serial || V->n != n) { worker_wait(h->worker); build_view(h, h->ready, n, m->hires_hold); }
    h->kept_us = m->time_us;
    if (V->serial != f->serial) return 0;   /* no memory */

    int dots_todo;
    /* 6. the screen: the redrawn view where the screen shows the 3D view,
     * the screen itself (cockpit) everywhere else. A pixel shows the 3D view
     * when it is part of the view (in this or the previous frame) and the
     * screen holds this frame or the next one there; anything the game draws
     * straight onto the screen (flak, the gunsight) is shown as it is, and
     * where it has gone again the redrawn view shows.
     *
     * The app asks for the picture at every refresh of the monitor, two or
     * more times per frame of the game. Only the rows where something
     * changed are drawn again (hires_keep: the picture is still in out). */
    uint8_t todo[200];
    {
        /* look: changes every pixel; the rest only the rows of the view */
        int rows = 0, inview = 0, look = !m->hires_keep, view = 0;
        uint8_t *mem = m->mem; uint32_t ds = h->ds ? data_seg(h) : 0;
        struct Look l; struct Shown v;
        memset(&l, 0, sizeof l); memset(&v, 0, sizeof v);
        l.out = out; l.n = n; l.sources = m->hires_sources; l.light = light_mode; l.mask = m->dac_mask;
        l.vw = W; l.vh = vh; l.sx = sx; l.sy = sy; l.cam = f->cam_ok;
        if (ds && light_mode) { l.hh = mem[ds + h->rel->hour]; l.mm = mem[ds + h->rel->minute]; l.ss = mem[ds + h->rel->second] / 10; }
        v.serial = f->serial; v.stamp = h->stamp; v.ready = h->ready; v.pend = h->pend;
        v.dots = m->ground_dots; v.random = m->dots_random; v.spacing = m->dots_spacing; v.no_sea = m->dots_no_sea;
        if (memcmp(&l, &h->look, sizeof l) || memcmp(h->made_pal, m->palette_rgba, sizeof h->made_pal)) look = 1;
        if (memcmp(&v, &h->shown, sizeof v)) {
            view = 1;
            /* only a next frame that is ready but not yet copied to the
             * screen (it waits for its refresh): nothing to see of it */
            struct Shown o = h->shown; o.stamp = v.stamp; o.pend = v.pend;
            if (!memcmp(&v, &o, sizeof v) && v.pend >= 0 && o.pend != h->shown.pend &&
                !memcmp(h->made_vram, vram, sizeof h->made_vram)) { view = 0; v = h->shown; }
        }
        h->look = l; h->shown = v;
        for (int Y = 0; Y < 200; Y++) {
            int in = Y >= sy && Y < sy + vh;
            todo[Y] = look || (view && in) || memcmp(h->made_vram + Y * 320, vram + Y * 320, 320);
            if (todo[Y]) { rows++; inview += in; }
        }
        if (!rows) return 1;
        /* the ground dots lie over the finished view: then all of it */
        if (inview && m->ground_dots) memset(todo + sy, 1, (size_t)vh);
        memcpy(h->made_pal, m->palette_rgba, sizeof h->made_pal);
        memcpy(h->made_vram, vram, sizeof h->made_vram);
        dots_todo = inview;
    }
    const uint32_t *pal = m->palette_rgba;
    uint8_t mask = m->dac_mask;
    const size_t OW = (size_t)320 * n;
    /* ground dots: which pixels of the view are ground (not water if the
     * ini says so, nor built-up ground) */
    int dots = m->ground_dots && h->dots_ok && f->cam_ok;
    uint8_t water[256];
    if (dots && h->dmask_size < (size_t)HW * HH) {
        free(h->dmask);
        h->dmask = malloc((size_t)HW * HH);
        h->dmask_size = h->dmask ? (size_t)HW * HH : 0;
        if (!h->dmask) dots = 0;
    }
    if (dots && dots_todo) {
        memset(h->dmask, 0, (size_t)HW * HH);
        for (int i = 0; i < 256; i++) {
            uint32_t c = pal[i & mask];
            int r = c & 255, g = (c >> 8) & 255, b = (c >> 16) & 255;
            water[i] = m->dots_no_sea && b > r + 40 && b > g + 30;
            /* the ground of towns, industry and airfields: grey (140-147)
             * and light green (148-155), where houses, sheds and runways
             * stand, and the dark green fields (124-131), where villages
             * and farms lie too; no dots there */
            if ((i >= 140 && i < 156) || (i >= 124 && i < 132)) water[i] = 1;
        }
    }
    int light = f->cam_ok && h->dots_ok && h->ds && light_begin(m, m->mem[data_seg(h) + h->rel->hour], m->mem[data_seg(h) + h->rel->minute], m->mem[data_seg(h) + h->rel->second]);
    static float lg[2][321], lz[2][321]; static int lgi[8][321], lzi[8][321]; const uint32_t *ltab[256] = {0}; uint32_t cock[256];
    if (light) { for (int i = 0; i < 256; i++) cock[i] = i >= L_SKY0 && i <= L_LAND1 ? *light_table(m, i) : light_cockpit(pal[i & mask]);   /* sky and ground in the gunsight's glass too */ }
    int lrow = -1;   /* the row whose lower corners lg[1], lz[1] hold */
    for (int Y = 0; Y < 200; Y++) {
        if (!todo[Y]) continue;
        if (light && Y >= sy && Y < sy + vh) {
            if (lrow != Y - sy - 1 || Y == sy) light_row(f, W, Y - sy, lg[1], lz[1]);
            lrow = Y - sy;
            memcpy(lg[0], lg[1], sizeof lg[0]); memcpy(lz[0], lz[1], sizeof lz[0]);
            light_row(f, W, Y - sy + 1, lg[1], lz[1]);
            for (int yy = 0; yy < n; yy++) for (int x = 0; x <= W; x++) {
                float fy = (yy + .5f) / n * 65536;
                lgi[yy][x] = (int)(lg[0][x] * 65536 + (lg[1][x] - lg[0][x]) * fy); lzi[yy][x] = (int)(lz[0][x] * 65536 + (lz[1][x] - lz[0][x]) * fy);
            }
        }
        for (int X = 0; X < 320; X++) {
            uint8_t v = vram[Y * 320 + X];
            uint32_t *o = out + (size_t)Y * n * OW + (size_t)X * n;
            int y = Y - sy, x = X - sx, inside = y >= 0 && y < vh && x >= 0 && x < W;
            int i3 = inside ? y * W + x : 0;
            /* part of the 3D view: written by the game's present routine at
             * some time, or never seen different from the 3D frame */
            int view = inside && !h->island[i3] && (h->vacc[i3] || (!NONVIEW(h, i3) && f->vmask[i3]));
            if (view && (v == src[i3] || v == nxt[i3])) {
                for (int yy = 0; yy < n; yy++) {
                    const uint8_t *hi = V->hidx + (size_t)(y * n + yy) * HW + x * n;
                    uint32_t *oo = o + (size_t)yy * OW;
                    if (light) {
                        const uint8_t *hs = V->hsrc + (size_t)(y * n + yy) * HW + x * n;
                        const int *g = &lgi[yy][x], *z = &lzi[yy][x];   /* 16.16 along this row */
                        int gs = (g[1] - g[0]) / n, zs = (z[1] - z[0]) / n, gv = g[0] + gs / 2 + 0x8000, zv = z[0] + zs / 2 + 0x8000;
                        for (int xx = 0; xx < n; xx++, gv += gs, zv += zs) {
                            int c = hi[xx];
                            /* aircraft and smoke stand in the air, not on the ground behind them */
                            int hz = hs[xx] == SRC_SPRITE || (hs[xx] == SRC_KEPT && (c < L_LAND0 || c > L_LAND1)) ? 0 : zv >> 16;
                            if (!ltab[c]) ltab[c] = light_table(m, c);
                            oo[xx] = ltab[c][hz * L_GLOW + (gv >> 16)];
                        }
                    } else
                    for (int xx = 0; xx < n; xx++) oo[xx] = pal[hi[xx] & mask];
                    if (dots) {
                        const uint8_t *hs = V->hsrc + (size_t)(y * n + yy) * HW + x * n;
                        uint8_t *dm = h->dmask + (size_t)(y * n + yy) * HW + x * n;
                        int gpx = f->gok && f->gmask[i3] && src[i3] == f->gval[i3];
                        const uint8_t *bm = V->bmask + (size_t)(y * n + yy) * HW + x * n;
                        for (int xx = 0; xx < n; xx++) {
                            int s = hs[xx];
                            if (bm[xx] && s == SRC_GROUND) { dm[xx] = 0; continue; }
                            dm[xx] = (s == SRC_BARE || s == SRC_GROUND || ((s == SRC_GAME || s == SRC_FILL) && gpx)) && !water[hi[xx]];
                        }
                    }
                    if (m->hires_sources) {
                        /* source view: half the picture, half the colour of the source */
                        const uint8_t *hs = V->hsrc + (size_t)(y * n + yy) * HW + x * n;
                        for (int xx = 0; xx < n; xx++) {
                            if (hs[xx] == SRC_GAME) continue;
                            const uint8_t *c = SRC_RGB[hs[xx] <= SRC_SPRITE ? hs[xx] : 0];
                            uint32_t p = oo[xx];
                            oo[xx] = (p & 0xFF000000u) | ((((p >> 16) & 255) + c[2]) / 2) << 16 | ((((p >> 8) & 255) + c[1]) / 2) << 8 | (((p & 255) + c[0]) / 2);
                        }
                    }
                }
            } else {
                uint32_t c = light ? cock[v] : pal[v & mask];
                for (int yy = 0; yy < n; yy++) {
                    uint32_t *oo = o + (size_t)yy * OW;
                    for (int xx = 0; xx < n; xx++) oo[xx] = c;
                }
            }
        }
    }
    if (dots && dots_todo) draw_dots(f, n, light, !m->dots_random, m->dots_spacing, out + (size_t)sy * n * OW + (size_t)sx * n, (int)OW, HW, HH, h->dmask);
#undef SCR
    return 1;
}
