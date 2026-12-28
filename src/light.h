/* SWOTL Enhanced - light that follows the mission clock. GPL-3.0-or-later. */
#ifndef LIGHT_H
#define LIGHT_H
#include <stdint.h>
#include "machine.h"
#define L_GLOW 48                 /* steps towards the sun */
#define L_HAZE 64                 /* steps into the distance */
#define L_SKY0 96                 /* the bands of the sky, from the horizon up */
#define L_SKY1 107
#define L_LAND0 108               /* ground and water, eight shades each */
#define L_LAND1 155
extern int light_mode;            /* time_of_day= : 1 = the light follows the mission clock, 0 = the game's own colours (default) */
/* reads the clock (ds = linear address of the game's data segment); 0 = off: draw
 * the picture as the game has it */
int light_begin(const Machine *m, uint32_t ds);
void light_ray(const double *dir, double height, float *glow, float *haze);  /* world: x east, y north, z up */
float light_clear(const double *dir, double height);   /* 1 = no haze on the ground in that direction .. 0 */
const uint32_t *light_table(const Machine *m, int col);                      /* [haze * L_GLOW + glow] */
uint32_t light_cockpit(uint32_t c);
#endif
