/* SWOTL Enhanced - light that follows the mission clock. GPL-3.0-or-later.
 *
 * The game keeps the time of the mission: hour DS:639E, minute DS:6461,
 * second DS:66A0; it shows in the cockpit's clock. From 6 to 21 hours it also
 * draws a sun that moves from east to west: angle 1456 + 29855 * (minutes
 * since six) / 900 of 65536 (8 degrees at six, overhead at half past one, 172
 * degrees at nine), east = cos, up = sin. The light here goes with that sun.
 * Around noon the colours are exactly the game's own. Only what is seen
 * changes. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "light.h"

int light_mode = 1;

typedef struct {
    float at;                                    /* hours */
    float day;                                   /* 1 = the game's own colours */
    float sky[4][3];                             /* horizon, low, middle, top */
    float hor[3], glow[3], land[3], thing[3];
    float sat, haze, cockpit, strength;
} Key;
#define DAY(h) {.at = h, .day = 1, .land = {1, 1, 1}, .thing = {1, 1, 1}, .hor = {.78f, .97f, .97f}, .glow = {1, 1, .95f}, .sat = 1, .cockpit = 1}
#define NIGHT(h) {h, 0, {{.13f, .17f, .27f}, {.09f, .13f, .23f}, {.06f, .09f, .18f}, {.04f, .06f, .14f}}, \
    {.12f, .16f, .25f}, {.16f, .19f, .28f}, {.26f, .32f, .48f}, {.34f, .39f, .52f}, .50f, .55f, .50f, .3f}
static const Key keys[] = {
    NIGHT(0), NIGHT(4.25f),
    /* first light */
    {5.25f, 0, {{.60f, .46f, .46f}, {.42f, .39f, .50f}, {.24f, .29f, .46f}, {.13f, .19f, .36f}},
     {.42f, .37f, .44f}, {.95f, .60f, .42f}, {.42f, .44f, .56f}, {.50f, .50f, .60f}, .62f, .70f, .62f, .75f},
    /* sunrise */
    {6.15f, 0, {{.98f, .74f, .52f}, {.90f, .70f, .60f}, {.66f, .64f, .70f}, {.42f, .54f, .72f}},
     {.88f, .70f, .58f}, {1.f, .84f, .50f}, {.86f, .74f, .70f}, {.95f, .82f, .74f}, .78f, .75f, .86f, .85f},
    {7.25f, 0, {{.98f, .90f, .74f}, {.88f, .87f, .80f}, {.62f, .78f, .86f}, {.40f, .69f, .88f}},
     {.92f, .87f, .76f}, {1.f, .94f, .72f}, {1.00f, .92f, .82f}, {1.02f, .94f, .85f}, .90f, .55f, .95f, .65f},
    DAY(10), DAY(17),
    {19.25f, 0, {{1.f, .90f, .68f}, {.92f, .87f, .74f}, {.64f, .78f, .84f}, {.38f, .66f, .87f}},
     {.94f, .85f, .68f}, {1.f, .92f, .62f}, {1.06f, .93f, .74f}, {1.06f, .94f, .78f}, .95f, .50f, .95f, .70f},
    {20.35f, 0, {{1.f, .70f, .36f}, {.94f, .62f, .42f}, {.68f, .54f, .56f}, {.36f, .43f, .62f}},
     {.88f, .60f, .42f}, {1.f, .76f, .32f}, {.88f, .68f, .56f}, {.96f, .74f, .58f}, .82f, .65f, .84f, .85f},
    /* sunset, dusk */
    {21.f, 0, {{.90f, .46f, .24f}, {.76f, .38f, .32f}, {.46f, .32f, .42f}, {.22f, .25f, .44f}},
     {.62f, .37f, .33f}, {1.f, .58f, .22f}, {.56f, .48f, .54f}, {.68f, .55f, .56f}, .70f, .70f, .70f, .85f},
    {21.75f, 0, {{.48f, .29f, .31f}, {.34f, .25f, .35f}, {.19f, .20f, .34f}, {.10f, .13f, .26f}},
     {.31f, .25f, .32f}, {.80f, .42f, .26f}, {.36f, .37f, .49f}, {.44f, .43f, .53f}, .56f, .65f, .57f, .60f},
    NIGHT(23), NIGHT(24.01f),
};
#define NK ((int)(sizeof keys / sizeof *keys))

static Key K; static const Key *ka, *kb; static float kt;
static float sun[3]; static int sun_up;
static int serial, minute = -1;
static uint32_t *table[256], of_table[256]; static int built[256];

static float mix(float a, float b, float t) { return a + (b - a) * t; }
static float ch(uint32_t c, int i) { return (float)(c >> (i * 8) & 255) / 255; }
static uint32_t pack(const float *o) {
    uint32_t q = 0xFF000000u;
    for (int i = 0; i < 3; i++) { int v = (int)(o[i] * 255 + .5f); q |= (uint32_t)(v < 0 ? 0 : v > 255 ? 255 : v) << (i * 8); }
    return q;
}

int light_begin(const Machine *m, uint32_t ds) {
    if (!light_mode) return 0;
    int hh = m->mem[ds + 0x639E], mm = m->mem[ds + 0x6461], ss = m->mem[ds + 0x66A0];
    if (hh > 23 || mm > 59 || ss > 59) return 0;
    int now = (hh * 60 + mm) * 6 + ss / 10;                  /* steps of ten seconds */
    if (now != minute) {
        minute = now; serial++;
        float h = (float)now / 360;
        int i = 0; while (i < NK - 2 && keys[i + 1].at <= h) i++;
        ka = &keys[i]; kb = &keys[i + 1]; kt = (h - ka->at) / (kb->at - ka->at);
        kt = kt * kt * (3 - 2 * kt);
        const float *a = (const float *)ka, *b = (const float *)kb; float *o = (float *)&K;
        for (size_t j = 0; j < sizeof K / sizeof(float); j++) o[j] = mix(a[j], b[j], kt);
        double an = (1456 + 29855 * (h * 60 - 360) / 900) * 2 * 3.14159265358979 / 65536;
        sun_up = h >= 6 && h < 21;
        if (h < 6 && h > 2) an = .02; else if (!sun_up) an = 3.12;
        sun[0] = (float)cos(an); sun[1] = 0; sun[2] = (float)sin(an);
    }
    return ka->day != 1 || kb->day != 1;
}

void light_ray(const double *d, double height, float *glow, float *haze) {
    double l = 1 / sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    double x = d[0] * l, z = d[2] * l, c = sun[0] > 0 ? x : -x;
    c = c > 0 ? c * c : 0;                                    /* the side of the sun along the horizon */
    double s = x * sun[0] + z * sun[2];                       /* and round the sun itself */
    s = sun_up && s > 0 ? pow(s, 60) * .6 : 0;
    double g = c * c * c * exp(-fabs(z) * 5);
    g = g + s - g * s;
    *glow = (float)(g * (L_GLOW - 1));
    double e = z < -1e-6 ? height / (-z * 1.5e6) : 99;        /* the world is in inches: 38 km to 63% */
    *haze = (float)((e > 12 ? 1 : 1 - exp(-e)) * (L_HAZE - 1));
}

static uint32_t shade(uint32_t c, int col, float haze, float glow) {
    float o[3]; glow *= K.strength;
    if (col >= L_SKY0 && col <= L_SKY1) {
        float p = (float)(col - L_SKY0) / (L_SKY1 - L_SKY0) * 3; int b = p >= 3 ? 2 : (int)p; p -= (float)b;
        for (int i = 0; i < 3; i++) {
            float a1 = ka->day == 1 ? ch(c, i) : mix(ka->sky[b][i], ka->sky[b + 1][i], p);
            float b1 = kb->day == 1 ? ch(c, i) : mix(kb->sky[b][i], kb->sky[b + 1][i], p);
            o[i] = mix(a1, b1, kt); o[i] = mix(o[i], K.glow[i], glow);
        }
        return pack(o);
    }
    if (col == 87) {   /* the disc of the low sun (and fire): it gives light itself */
        for (int i = 0; i < 3; i++) o[i] = mix(ch(c, i), mix(K.glow[i], 1, .45f), 1 - K.day);
        return pack(o);
    }
    const float *t = col >= L_LAND0 && col <= L_LAND1 ? K.land : K.thing;
    float lum = .3f * ch(c, 0) + .59f * ch(c, 1) + .11f * ch(c, 2);
    for (int i = 0; i < 3; i++) {
        o[i] = mix(lum, ch(c, i), K.sat) * t[i];
        o[i] = mix(o[i], mix(K.hor[i], K.glow[i], glow), haze * K.haze);
    }
    return pack(o);
}

const uint32_t *light_table(const Machine *m, int col) {
    uint32_t c = m->palette_rgba[col & m->dac_mask];
    if (built[col] == serial && of_table[col] == c) return table[col];
    if (!table[col] && !(table[col] = malloc(L_HAZE * L_GLOW * sizeof(uint32_t)))) abort();
    for (int f = 0; f < L_HAZE; f++) for (int g = 0; g < L_GLOW; g++)
        table[col][f * L_GLOW + g] = shade(c, col, (float)f / (L_HAZE - 1), (float)g / (L_GLOW - 1));
    built[col] = serial; of_table[col] = c;
    return table[col];
}

uint32_t light_cockpit(uint32_t c) {
    float o[3];
    for (int i = 0; i < 3; i++) o[i] = ch(c, i) * K.cockpit * mix(1, K.thing[i] / K.thing[1], .4f);
    return pack(o);
}
