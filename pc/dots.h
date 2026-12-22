/* ZWZ.DOS.Enhanced.Core - ground dots: points fixed on the ground, drawn
 * over a game's 3D view to show the height above the ground (an addition,
 * not in the original games; off unless the ini says ground_dots=1).
 * GPL-3.0-or-later.
 *
 * The game's profile knows where the camera is and how it projects; this
 * module chooses the points and draws them:
 *   dots_ground()  calls back for every point near the camera (world units
 *                  of the game, ground level), with its size and strength;
 *   dots_disc()    draws one point, projected by the game, on the pixels a
 *                  mask allows (the bare ground, not aircraft or buildings). */
#ifndef DOTS_H
#define DOTS_H
#include <stdint.h>

typedef struct {
    double spacing;     /* between the points (world units) */
    double size;        /* radius of a point at full size (world units) */
    double full;        /* points nearer than this get smaller, down to a quarter */
    double range;       /* no points further away than this (it grows with the
                         * height: ten times it, up to four times this) */
    double alt_max;     /* no points when the camera is higher than this */
    double jitter;      /* off the grid: part of half the spacing (0..1); 0 = a neat grid */
    float dark;         /* a point darkens what is under it by this much (0..1) */
} DotsCfg;

/* defaults for a game whose world unit is unit_ft feet (e.g. 1/12: inches) */
void dots_defaults(DotsCfg *c, double unit_ft);

/* every point within range of the camera at (cx, cy), height h above the
 * ground: emit(ctx, x, y, radius, alpha) with alpha 0..1 (fading out
 * towards the range and towards alt_max). Far points are thinned out (every 2nd, then
 * every 4th, those larger): they lie close together on the screen. */
typedef void (*DotsEmit)(void *ctx, double x, double y, double r, double alpha);
void dots_ground(const DotsCfg *c, double cx, double cy, double h, DotsEmit emit, void *ctx);

/* one point at (x, y) (pixel centres at .5), radius r pixels, strength a:
 * smooth edge; only pixels with mask[y * w + x] != 0 (mask may be NULL) */
void dots_disc(uint32_t *px, int stride, int w, int h, const uint8_t *mask,
               float x, float y, float r, float a, float dark);
#endif
