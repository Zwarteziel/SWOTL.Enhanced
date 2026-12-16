/* ZWZ.DOS.Enhanced.Core - read-only access to an ISO 9660 CD image (from
 * BloodNet Enhanced).
 * GPL-3.0-or-later. */
#ifndef ZWZ_ISO9660_H
#define ZWZ_ISO9660_H
#include <stdint.h>
#include <stdio.h>

typedef struct {
    char path[128];       /* upper case, '\\' separated, no ";1", no leading '\\' */
    const char *name;     /* last component (points into path) */
    int parent;           /* index of the parent directory, -1 for the root */
    uint32_t lba, size;
    int isdir;
    uint8_t date[7];      /* ISO recording date: year-1900, month, day, h, m, s, tz */
} IsoEntry;

typedef struct {
    FILE *f;
    uint32_t sector, data_off;   /* bytes per sector in the file and where its 2048 data bytes start:
                                    2048/0 (.iso), 2352/16 (raw MODE1), 2352/24 (raw MODE2), 2336/8 */
    char label[33];
    IsoEntry *e; int n, cap;
} Iso;

/* 0 on success. hostpath is an .iso, a raw image (.bin, GOG's .gog) or a cue
 * sheet (.cue, GOG's .bdn) naming the image of its first data track. */
int iso_open(Iso *iso, const char *hostpath);
void iso_close(Iso *iso);
/* look up a path ('\\' or '/' separated, any case, leading '\\' optional).
 * Returns the entry index, -1 if not found. "" is the root (-2). */
int iso_find(const Iso *iso, const char *path);
/* read n bytes at byte offset 'pos' of the file; returns bytes read */
uint32_t iso_read(Iso *iso, int entry, uint32_t pos, void *buf, uint32_t n);

#endif
