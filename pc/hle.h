/* Lucasfilm WW2 Air Combat core - high-level emulation of BIOS and DOS services. GPL-3.0-or-later. */
#ifndef LWAC_HLE_H
#define LWAC_HLE_H
#include "machine.h"

void hle_init(Machine *m);
/* load and start the first program (e.g. "GAME.EXE", on drive C:) */
int hle_load_program(Machine *m, const char *exe, const char *args);
/* close files, the CD image, free expanded memory */
void hle_destroy(Machine *m);

#define ROM_SEG 0xF000
#define EMS_SEG 0xF100   /* "device driver" segment of the EMS manager */
void ems_init(Machine *m);
void ems_int67(Machine *m);

/* shared helpers implemented in machine.c */
void vga_set_mode(Machine *m, int mode, int clear);
void vga_set_dac(Machine *m, int i, uint8_t r, uint8_t g, uint8_t b);
const uint8_t *machine_font8x8(void);
void machine_set_audio_rate(Machine *m, int rate);

/* a DOS path on drive C: (relative to the current directory, or with a
 * leading '\\') to the host file, matched without regard to case;
 * *exists = the file is there. -1 = a folder on the way is missing. */
int host_resolve(Machine *m, const char *dospath, char *out, size_t outsz, int *exists);

#endif
