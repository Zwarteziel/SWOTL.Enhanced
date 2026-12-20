/* ZWZ.DOS.Enhanced.Core - ground dots (see dots.h). GPL-3.0-or-later. */
#include "dots.h"
#include <math.h>
#include <stddef.h>

void dots_defaults(DotsCfg *c, double unit_ft) {
    double u = 1.0 / unit_ft;   /* world units per foot */
    c->spacing = 120 * u;
    c->size = 4 * u;
    c->full = 700 * u;
    c->range = 8000 * u;
    c->alt_max = 5000 * u;
    c->jitter = 0.9;   /* the profile sets 0 for a neat grid (Machine.dots_random off) */
    c->dark = 0.55f;
}

static uint32_t hash2(int64_t i, int64_t j, uint32_t k) {
    uint32_t h = (uint32_t)i * 0x9E3779B1u ^ (uint32_t)j * 0x85EBCA77u ^ k * 0xC2B2AE3Du;
    h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 12; h *= 0x297A2D39u; h ^= h >> 15;
    return h;
}

void dots_ground(const DotsCfg *c, double cx, double cy, double h, DotsEmit emit, void *ctx) {
    if (c->spacing <= 0 || c->range <= 0 || h >= c->alt_max) return;
    double ah = h < 0 ? 0 : h;
    double alt_a = ah < 0.75 * c->alt_max ? 1.0 : (c->alt_max - ah) / (0.25 * c->alt_max);
    double s = c->spacing;
    int64_t i0 = (int64_t)floor((cx - c->range) / s), i1 = (int64_t)ceil((cx + c->range) / s);
    int64_t j0 = (int64_t)floor((cy - c->range) / s), j1 = (int64_t)ceil((cy + c->range) / s);
    double jit = c->jitter * 0.5 * s;
    for (int64_t i = i0; i <= i1; i++)
        for (int64_t j = j0; j <= j1; j++) {
            double px = i * s, py = j * s, d0 = hypot(px - cx, py - cy);
            if (d0 > c->range + s) continue;
            /* thinned out with the distance: every 2nd, then every 4th */
            if (d0 > 0.3 * c->range && ((i | j) & 1)) continue;
            if (d0 > 0.55 * c->range && ((i | j) & 3)) continue;
            uint32_t r1 = hash2(i, j, 1), r2 = hash2(i, j, 2);
            px += jit * ((r1 & 0xFFFF) / 32767.5 - 1.0);
            py += jit * ((r2 & 0xFFFF) / 32767.5 - 1.0);
            double dist = hypot(px - cx, py - cy);
            if (dist > c->range) continue;
            double a = dist < 0.6 * c->range ? 1.0 : (c->range - dist) / (0.4 * c->range);
            a *= alt_a;
            double slant = hypot(dist, ah);
            double r = c->size * (slant >= c->full ? 1.0 : 0.25 + 0.75 * slant / c->full);
            if (a > 0.01) emit(ctx, px, py, r, a);
        }
}

void dots_disc(uint32_t *px, int stride, int w, int h, const uint8_t *mask,
               float x, float y, float r, float a, float dark) {
    if (r <= 0 || a <= 0) return;
    /* a point smaller than a pixel: still a pixel, a little weaker (far
     * points would vanish otherwise, in a narrow view such as SWOTL's) */
    float rr = r < 0.9f ? 0.9f : r;
    if (r < 0.9f) a *= r > 0.45f ? sqrtf(r / 0.9f) : 0.7f;
    int x0 = (int)floorf(x - rr - 0.5f), x1 = (int)ceilf(x + rr + 0.5f);
    int y0 = (int)floorf(y - rr - 0.5f), y1 = (int)ceilf(y + rr + 0.5f);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > w - 1) x1 = w - 1;
    if (y1 > h - 1) y1 = h - 1;
    for (int yy = y0; yy <= y1; yy++)
        for (int xx = x0; xx <= x1; xx++) {
            if (mask && !mask[yy * w + xx]) continue;
            float dx = xx + 0.5f - x, dy = yy + 0.5f - y, d = sqrtf(dx * dx + dy * dy);
            float cov = rr + 0.5f - d;
            if (cov <= 0) continue;
            if (cov > 1) cov = 1;
            float k = 1.0f - dark * a * cov;
            uint32_t *p = px + (size_t)yy * stride + xx, c = *p;
            uint32_t rch = (uint32_t)((c & 0xFF) * k), g = (uint32_t)(((c >> 8) & 0xFF) * k), b = (uint32_t)(((c >> 16) & 0xFF) * k);
            *p = (c & 0xFF000000u) | b << 16 | g << 8 | rch;
        }
}
