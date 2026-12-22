/* Minimal stand-in for the SDL2 headers used by the Nuked-SC55 core
 * (BloodNet Enhanced runs the core without SDL2). */
#pragma once
#include <stdint.h>
typedef struct { int value; } SDL_atomic_t;
static inline int SDL_AtomicGet(SDL_atomic_t *a) { return a->value; }
static inline int SDL_AtomicSet(SDL_atomic_t *a, int v) { int o = a->value; a->value = v; return o; }
