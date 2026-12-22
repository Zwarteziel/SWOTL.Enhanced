/* ZWZ.DOS.Enhanced.Core - finding the ROM files of the emulated synths by
 * their content, whatever the files and folders are called: the MT-32 and
 * CM-32L ROMs (identified by Munt, by SHA-1) and the Sound Canvas ROMs
 * (SC-55 v1.00-v2.00 and SC-55mk2 v1.01, by SHA-256, the hashes of
 * jcmoyer's Nuked-SC55). GPL-3.0-or-later. */
#ifndef ZWZ_ROMS_H
#define ZWZ_ROMS_H

enum { ROMS_MT32 = 1, ROMS_SC55 = 2 };

typedef struct {
    char dir[1024];               /* the folder the set was found in */
    char name[64];                /* "CM-32L (ctrl_cm32l_1_02)", "SC-55 v1.21" */
    /* MT-32 / CM-32L */
    char ctrl[1024], pcm[1024];
    int cm32l;
    /* Sound Canvas: rom1, rom2, wave 1-3 (mk2: 1-2), sub-CPU ROM (mk2) */
    char rom1[1024], rom2[1024], wave[3][1024], smrom[1024];
    int mk1;
    char model[32];               /* DOSBox Staging's folder name: "SC-55-v1.21" */
} RomSet;

/* A complete set of 'kind' in one folder: first the folders called as usual
 * (mt32-roms, MT-32, mt32, soundcanvas-roms, SC-55, roms ...) in each root,
 * with their subfolders, then each root itself and its subfolders two levels
 * deep. Only files of the ROMs' sizes are read; on Windows files that are
 * not on the disk (OneDrive "online only") are skipped. model: the preferred
 * set (MT-32: "mt32" or "cm32l"; Sound Canvas: "SC-55-v1.21", "SC-55mk2-v1.01"
 * ...); NULL or "" = any (CM-32L before MT-32, SC-55 v1.21 first). Returns 1
 * when found. */
int roms_find(int kind, const char *const *roots, int nroots, const char *model, RomSet *out);
/* only this folder (no subfolders): 1 when it holds a complete set */
int roms_in_dir(int kind, const char *dir, const char *model, RomSet *out);
#endif
