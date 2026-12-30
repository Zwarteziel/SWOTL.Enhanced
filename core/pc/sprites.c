/* ZWZ.DOS.Enhanced.Core - scaled and turned pictures of the Lucasfilm flight
 * simulators at a higher resolution (see sprites.h). GPL-3.0-or-later.
 *
 * The format (*.PAC): five bytes: left of the middle (signed), rows below
 * it, right of it (signed), rows above it, the clear colour; then rows from the
 * bottom up: number of runs, clear pixels left, clear pixels right, runs (high
 * nibble the colour, low nibble the length - 1); FFh ends the picture. */
#include "sprites.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

int hires_aircraft = 2;

#define SLOTS 512
typedef struct { uint32_t key, used; SpriteImage im; } Slot;
struct SpriteCache { Slot s[SLOTS]; uint32_t clock; void (*evict)(void *); void *ctx; };

void sprites_on_evict(SpriteCache *c, void (*fn)(void *), void *ctx) { c->evict = fn; c->ctx = ctx; }

SpriteCache *sprites_create(void) { return calloc(1, sizeof(SpriteCache)); }
static void drop(Slot *s) { free(s->im.px); free(s->im.px4); memset(s, 0, sizeof *s); }
void sprites_destroy(SpriteCache *c) {
    if (!c) return;
    for (int i = 0; i < SLOTS; i++) drop(&c->s[i]);
    free(c);
}

/* Scale2x: a pixel's corner takes the colour of the two neighbours that
 * meet there when they agree; colours are never mixed */
static uint8_t *scale2x(const uint8_t *a, int w, int h) {
    uint8_t *o = malloc((size_t)w * h * 4);
    if (!o) return NULL;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            uint8_t e = a[y * w + x];
            uint8_t b = y ? a[(y - 1) * w + x] : 255, v = y < h - 1 ? a[(y + 1) * w + x] : 255;
            uint8_t d = x ? a[y * w + x - 1] : 255, f = x < w - 1 ? a[y * w + x + 1] : 255;
            uint8_t *q = o + (size_t)y * 2 * w * 2 + x * 2;
            int c = b != v && d != f;
            q[0] = c && d == b ? d : e; q[1] = c && b == f ? f : e;
            q[2 * w] = c && d == v ? d : e; q[2 * w + 1] = c && v == f ? f : e;
        }
    return o;
}

int sprites_get(SpriteCache *c, const uint8_t *d, size_t n, uint32_t *key) {
    if (n < 7) return -1;
    int w = (int8_t)d[2] - (int8_t)d[0] + 1, rows = 0;
    size_t p = 5;
    if (w < 1 || w > 256) return -1;
    while (p + 3 < n && d[p] != 0xFF) { p += 3u + d[p]; rows++; }
    if (p >= n || d[p] != 0xFF || rows < 1 || rows > 256) return -1;
    uint32_t k = 2166136261u;
    for (size_t i = 0; i <= p; i++) k = (k ^ d[i]) * 16777619u;
    if (!k) k = 1;
    *key = k;
    c->clock++;
    int old = 0;
    for (int i = 0; i < 8; i++) {
        int j = (int)((k + (uint32_t)i) % SLOTS);
        if (c->s[j].key == k) { c->s[j].used = c->clock; return j; }
        if (!i || c->s[j].used < c->s[old].used) old = j;
    }
    Slot *s = &c->s[old];
    if (s->key && c->evict) c->evict(c->ctx);
    drop(s);
    uint8_t *px = malloc((size_t)w * rows);
    if (!px) return -1;
    memset(px, 255, (size_t)w * rows);
    p = 5;
    for (int r = 0; r < rows; r++) {
        int cnt = d[p], x = d[p + 1];
        for (int i = 0; i < cnt; i++) {
            uint8_t b = d[p + 3 + i], col = b >> 4;
            for (int l = (b & 15) + 1; l > 0; l--, x++) if (x < w && col != d[4]) px[r * w + x] = col;
        }
        p += 3u + (size_t)cnt;
    }
    uint8_t *t = scale2x(px, w, rows);
    s->im.px4 = t ? scale2x(t, w * 2, rows * 2) : NULL;
    free(t);
    if (!s->im.px4) { free(px); return -1; }
    s->im.w = w; s->im.h = rows; s->im.x0 = (int8_t)d[0]; s->im.y0 = d[1]; s->im.px = px;
    s->key = k; s->used = c->clock;
    return old;
}

typedef struct { uint8_t *out, *src; uint8_t mark; uint16_t *map; uint16_t base; } Out;
static inline void put(const Out *o, size_t i, uint8_t col) {
    if (o->map) o->map[i] = (uint16_t)(o->base | col);
    if (o->out) o->out[i] = col;
    if (o->src) o->src[i] = o->mark;
}

static inline int ifloor(float v) { int i = (int)v; return i - (v < (float)i); }

static void draw(SpriteCache *c, const Sprite *s, const Out *o, int W, int H, int n, int ya, int yb) {
    if (s->img < 0 || c->s[s->img].key != s->key || s->scale <= 0) return;
    const SpriteImage *im = &c->s[s->img].im;
    /* pixels of a VGA screen are not square: a turned picture is worked
     * out in square ones, as the game does */
    const float asp = s->turned ? 233.f / 256.f : 1.f;
    float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
    for (int k = 0; k < 4; k++) {
        float u = (k & 1 ? im->x0 + im->w : im->x0) - 0.5f, v = (k & 2 ? im->h - im->y0 : -im->y0) - 0.5f;
        if (s->mirror) u = -u;
        u = (u + s->ox) * s->scale; v = (v + s->oy) * s->scale / asp;
        float dx = s->c * u - s->s * v, dy = (s->s * u + s->c * v) * asp;
        x0 = fminf(x0, s->x + dx); x1 = fmaxf(x1, s->x + dx);
        y0 = fminf(y0, s->row - dy); y1 = fmaxf(y1, s->row - dy);
    }
    int px0 = (int)floorf(x0 * n) - 1, px1 = (int)ceilf(x1 * n) + 1, py0 = (int)floorf(y0 * n) - 1, py1 = (int)ceilf(y1 * n) + 1;
    if (px0 < 0) px0 = 0;
    if (py0 < 0) py0 = 0;
    if (px1 > W) px1 = W;
    if (py1 > H) py1 = H;
    const float inv = 1.f / s->scale, stp = inv / n; /* picture pixels per pixel drawn */
    const int fine = hires_aircraft > 1 ? 4 : 1;
    const uint8_t *px = fine > 1 ? im->px4 : im->px;
    const int w = im->w * fine, h = im->h * fine;
    /* smaller than the picture: the colour most of the pixel shows, so
     * that far aircraft do not sparkle; thin parts count a little more */
    int ss = stp > 1.f / fine ? (int)ceilf(stp * fine) : 1;
    if (ss > 6) ss = 6;
    /* how much of a pixel has to be covered. Less for far aircraft: seen
     * from behind, the wings are thinner than a pixel, and the game shows
     * them as a line of whole pixels all the way */
    float part = 0.4f - 0.14f * (stp - 1.f);
    part = part > 0.4f ? 0.4f : part < 0.12f ? 0.12f : part;
    const int need = (int)ceilf(part * ss * ss);
    int drawn = 0;
    /* (a speck is worked out whole, to know whether anything of it shows) */
    const int speck = im->w * s->scale < 2.f && im->h * s->scale < 2.f;
    if (!speck) { if (py0 < ya) py0 = ya; if (py1 > yb) py1 = yb; }
    /* Along a row the place in the picture moves by the same step per pixel:
     * only the part of the row that can lie in the picture is looked at (a
     * pixel or two more; each sample is checked all the same). A cloud of
     * smoke close by fills the view many times over. */
    const float ux = s->c * inv / n * (s->mirror ? -1.f : 1.f), vx = -s->s * asp * inv / n;
    const float lim_u = im->w, lim_v = im->h;
    for (int y = py0; y < py1; y++) {
        int xa = px0, xb = px1;
        {
            float dx = (px0 + 0.5f) / n - s->x, dy = (s->row - (y + 0.5f) / n) / asp;
            float u = (s->c * dx + s->s * dy) * inv - s->ox, v = (-s->s * dx + s->c * dy) * asp * inv - s->oy;
            if (s->mirror) u = -u;
            float at[2] = {u - im->x0 + 0.5f, v + im->y0 + 0.5f}, d[2] = {ux, vx}, lim[2] = {lim_u, lim_v};
            /* the other samples of the pixel lie within one pixel of the middle one */
            float mar = fabsf(ux) + fabsf(vx) + (fabsf(s->s) + fabsf(s->c)) * inv / n / asp + 0.01f;
            for (int k = 0; k < 2 && xa < xb; k++) {
                float lo = -mar - at[k], hi = lim[k] + mar - at[k];   /* lo <= d * t <= hi, t = x - px0 */
                if (fabsf(d[k]) < 1e-6f) { if (lo > 0 || hi < 0) xb = xa; continue; }
                float t0 = lo / d[k], t1 = hi / d[k];
                if (t0 > t1) { float q = t0; t0 = t1; t1 = q; }
                if (t0 > 1e6f || t1 < -1e6f) { xb = xa; continue; }
                if (t0 > -1e6f && px0 + ifloor(t0) - 1 > xa) xa = px0 + ifloor(t0) - 1;
                if (t1 < 1e6f && px0 + ifloor(t1) + 3 < xb) xb = px0 + ifloor(t1) + 3;
            }
        }
        if (ss == 1) {   /* as large as the picture or larger: one sample, one colour */
            const float dy = (s->row - (y + 0.5f) / n) / asp;
            for (int x = xa; x < xb; x++) {
                float dx = (x + 0.5f) / n - s->x;
                float u = (s->c * dx + s->s * dy) * inv - s->ox, v = (-s->s * dx + s->c * dy) * asp * inv - s->oy;
                if (s->mirror) u = -u;
                int a = ifloor((u - im->x0 + 0.5f) * fine), b = ifloor((v + im->y0 + 0.5f) * fine);
                if ((unsigned)a >= (unsigned)w || (unsigned)b >= (unsigned)h) continue;
                uint8_t col = px[b * w + a];
                if (col == 255) continue;
                if (y >= ya && y < yb) put(o, (size_t)y * W + x, s->cmap[col]);
                drawn++;
            }
            continue;
        }
        for (int x = xa; x < xb; x++) {
            uint8_t cnt[16] = {0}; int best = -1, hit = 0;
            for (int j = 0; j < ss; j++)
                for (int i = 0; i < ss; i++) {
                    float dx = (x + (i + 0.5f) / ss) / n - s->x, dy = (s->row - (y + (j + 0.5f) / ss) / n) / asp;
                    float u = (s->c * dx + s->s * dy) * inv - s->ox, v = (-s->s * dx + s->c * dy) * asp * inv - s->oy;
                    if (s->mirror) u = -u;
                    int a = ifloor((u - im->x0 + 0.5f) * fine), b = ifloor((v + im->y0 + 0.5f) * fine);
                    if (a < 0 || b < 0 || a >= w || b >= h) continue;
                    uint8_t col = px[b * w + a];
                    if (col == 255) continue;
                    hit++;
                    cnt[col]++;
                    if (best < 0 || cnt[col] > cnt[best]) best = col;
                }
            if (best < 0 || hit < need) continue;
            if (y >= ya && y < yb) put(o, (size_t)y * W + x, s->cmap[best]);
            drawn++;
        }
    }
    /* a speck in the distance never disappears: half a game pixel */
    if (!drawn && speck) {
        int cnt[16] = {0}, best = 0, e = n > 1 ? n / 2 : 1;
        for (int i = 0; i < im->w * im->h; i++) if (im->px[i] < 16 && ++cnt[im->px[i]] > cnt[best]) best = im->px[i];
        int cx = (int)floorf(s->x * n), cy = (int)floorf(s->row * n);
        for (int y = cy; y < cy + e; y++)
            for (int x = cx; x < cx + e; x++)
                if (x >= 0 && y >= ya && x < W && y < yb) put(o, (size_t)y * W + x, s->cmap[best]);
    }
}

void sprites_draw(SpriteCache *c, const Sprite *s, uint8_t *px, uint8_t *src, uint8_t mark, int W, int H, int n) {
    Out o = {px, src, mark, NULL, 0};
    draw(c, s, &o, W, H, n, 0, H);
}

void sprites_draw_rows(SpriteCache *c, const Sprite *s, uint8_t *px, uint8_t *src, uint8_t mark, int W, int H, int n, int y0, int y1) {
    Out o = {px, src, mark, NULL, 0};
    draw(c, s, &o, W, H, n, y0 < 0 ? 0 : y0, y1 > H ? H : y1);
}

void sprites_draw_map(SpriteCache *c, const Sprite *s, uint16_t *map, uint16_t base, int W, int H, int n) {
    Out o = {NULL, NULL, 0, map, base};
    draw(c, s, &o, W, H, n, 0, H);
}
