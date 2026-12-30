/* ZWZ.DOS.Enhanced.Core - scaled and turned pictures (aircraft, smoke,
 * explosions) of the Lucasfilm flight simulators, drawn at a higher
 * resolution by a game's 3D view. GPL-3.0-or-later. */
#ifndef SPRITES_H
#define SPRITES_H
#include <stdint.h>
#include <stddef.h>

/* 0 = as the game draws them, 1 = at the high resolution, 2 = also with
 * smoothed edges (the games' ini setting hires_aircraft) */
extern int hires_aircraft;

typedef struct SpriteCache SpriteCache;
typedef struct {
    int w, h, x0, y0;      /* size; the middle lies at (-x0, y0), rows upward */
    uint8_t *px;           /* colours 0-15, 255 = clear */
    uint8_t *px4;          /* four times as large, edges smoothed (Scale2x twice) */
} SpriteImage;

/* one picture as the game draws it */
typedef struct {
    int img; uint32_t key; /* in the cache */
    float x, row;          /* the middle in game pixels, row pointing down */
    float scale;           /* game pixels per pixel of the picture */
    float c, s;            /* rotation */
    int turned, mirror;
    float ox, oy;          /* shift in pixels of the picture (smoke, fire) */
    uint8_t cmap[16];
} Sprite;

SpriteCache *sprites_create(void);
/* fn(ctx) is called before a picture is taken out of the full cache: when
 * another thread draws from it, wait for that there */
void sprites_on_evict(SpriteCache *c, void (*fn)(void *ctx), void *ctx);
void sprites_destroy(SpriteCache *c);
/* the picture whose data starts at d (at most n bytes); -1 = not valid */
int sprites_get(SpriteCache *c, const uint8_t *d, size_t n, uint32_t *key);
/* draw into a picture of W x H pixels, n per game pixel; src, if not NULL,
 * gets the value mark where a pixel is drawn */
void sprites_draw(SpriteCache *c, const Sprite *s, uint8_t *px, uint8_t *src, uint8_t mark, int W, int H, int n);
/* the same, only the rows y0 <= y < y1: bands of one picture can be drawn on
 * several threads */
void sprites_draw_rows(SpriteCache *c, const Sprite *s, uint8_t *px, uint8_t *src, uint8_t mark, int W, int H, int n, int y0, int y1);
/* the same into a map of 16-bit values: base | colour */
void sprites_draw_map(SpriteCache *c, const Sprite *s, uint16_t *map, uint16_t base, int W, int H, int n);
#endif
