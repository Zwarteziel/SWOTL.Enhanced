/* ZWZ.DOS.Enhanced.Core (from BloodNet Enhanced) - read-only access to an ISO 9660 CD image.
 * GPL-3.0-or-later. */
#include "iso9660.h"
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#define SECTOR 2048

static int strncasecmp_iso(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        int x = tolower((unsigned char)a[i]), y = tolower((unsigned char)b[i]);
        if (x != y || !x) return x - y;
    }
    return 0;
}

static int raw_read(FILE *f, uint64_t off, void *buf, size_t n) {
#ifdef _WIN32
    if (_fseeki64(f, (long long)off, SEEK_SET)) return -1;
#else
    if (fseeko(f, (off_t)off, SEEK_SET)) return -1;
#endif
    return fread(buf, 1, n, f) == n ? 0 : -1;
}
/* read n bytes at logical (2048-byte sector) offset off */
static int read_at(Iso *iso, uint64_t off, void *buf, size_t n) {
    if (iso->sector == SECTOR) return raw_read(iso->f, off, buf, n);
    uint8_t *b = buf;
    while (n) {
        uint64_t sec = off / SECTOR; uint32_t in = (uint32_t)(off % SECTOR);
        size_t k = SECTOR - in; if (k > n) k = n;
        if (raw_read(iso->f, sec * iso->sector + iso->data_off + in, b, k)) return -1;
        b += k; off += k; n -= k;
    }
    return 0;
}

/* a cue sheet: the image file of the first track and its mode */
static int parse_cue(const char *cuepath, char *img, size_t imgsz, uint32_t *sector, uint32_t *data_off) {
    FILE *f = fopen(cuepath, "rb");
    if (!f) return -1;
    char line[1024], file[900] = ""; int ok = 0;
    *sector = 2048; *data_off = 0;
    while (fgets(line, sizeof line, f)) {
        char *p = line; while (*p == ' ' || *p == '\t') p++;
        if (!strncasecmp_iso(p, "FILE", 4) && !file[0]) {
            char *q = strchr(p, '"'), *e;
            if (q && (e = strchr(q + 1, '"'))) { *e = 0; snprintf(file, sizeof file, "%s", q + 1); }
            else { q = p + 4; while (*q == ' ') q++; e = q; while (*e && *e != ' ' && *e != '\r' && *e != '\n') e++; *e = 0; snprintf(file, sizeof file, "%s", q); }
        } else if (!strncasecmp_iso(p, "TRACK", 5) && file[0] && !ok) {
            if (strstr(p, "MODE1/2352")) { *sector = 2352; *data_off = 16; ok = 1; }
            else if (strstr(p, "MODE2/2352")) { *sector = 2352; *data_off = 24; ok = 1; }
            else if (strstr(p, "MODE2/2336")) { *sector = 2336; *data_off = 8; ok = 1; }
            else if (strstr(p, "MODE1/2048")) { ok = 1; }
        }
    }
    fclose(f);
    if (!ok || !file[0]) return -1;
    /* the image is named relative to the cue sheet */
    const char *slash = strrchr(cuepath, '/'), *bs = strrchr(cuepath, '\\');
    if (bs && (!slash || bs > slash)) slash = bs;
    if (file[0] == '/' || file[0] == '\\' || (file[0] && file[1] == ':') || !slash) snprintf(img, imgsz, "%s", file);
    else snprintf(img, imgsz, "%.*s/%s", (int)(slash - cuepath), cuepath, file);
    return 0;
}

static int add(Iso *iso, const char *path, int parent, uint32_t lba, uint32_t size, int isdir, const uint8_t *date) {
    if (iso->n == iso->cap) {
        iso->cap = iso->cap ? iso->cap * 2 : 256;
        iso->e = realloc(iso->e, (size_t)iso->cap * sizeof *iso->e);
    }
    IsoEntry *e = &iso->e[iso->n];
    memset(e, 0, sizeof *e);
    snprintf(e->path, sizeof e->path, "%s", path);
    const char *b = strrchr(e->path, '\\');
    e->name = b ? b + 1 : e->path;
    e->parent = parent; e->lba = lba; e->size = size; e->isdir = isdir;
    if (date) memcpy(e->date, date, 7);
    return iso->n++;
}

static void scan_dir(Iso *iso, int self, const char *prefix, uint32_t lba, uint32_t size, int depth) {
    if (depth > 8 || size > 4u << 20) return;
    uint8_t *buf = malloc(size);
    if (!buf || read_at(iso, (uint64_t)lba * SECTOR, buf, size)) { free(buf); return; }
    uint32_t p = 0;
    while (p < size) {
        uint8_t len = buf[p];
        if (!len) { p = (p / SECTOR + 1) * SECTOR; continue; }
        if (p + len > size || len < 34) break;
        const uint8_t *r = buf + p;
        uint32_t elba = r[2] | (r[3] << 8) | (r[4] << 16) | ((uint32_t)r[5] << 24);
        uint32_t esize = r[10] | (r[11] << 8) | (r[12] << 16) | ((uint32_t)r[13] << 24);
        int flags = r[25], nl = r[32];
        const char *nm = (const char *)r + 33;
        if (!(nl == 1 && (nm[0] == 0 || nm[0] == 1)) && 33 + nl <= len) {
            char name[64]; int k = 0;
            for (int i = 0; i < nl && k < 63; i++) { if (nm[i] == ';') break; name[k++] = (char)toupper((unsigned char)nm[i]); }
            name[k] = 0;
            if (k && name[k - 1] == '.') name[--k] = 0;
            char path[160];
            if (prefix[0]) snprintf(path, sizeof path, "%s\\%s", prefix, name); else snprintf(path, sizeof path, "%s", name);
            int isdir = (flags & 2) != 0;
            int idx = add(iso, path, self, elba, esize, isdir, r + 18);
            if (isdir) scan_dir(iso, idx, iso->e[idx].path, elba, esize, depth + 1);
        }
        p += len;
    }
    free(buf);
}

int iso_open(Iso *iso, const char *hostpath) {
    memset(iso, 0, sizeof *iso);
    char img[1200]; uint32_t cs = 0, co = 0;
    const char *ext = strrchr(hostpath, '.');
    int cue = ext && (!strncasecmp_iso(ext, ".cue", 5) || !strncasecmp_iso(ext, ".bdn", 5));
    if (cue) { if (parse_cue(hostpath, img, sizeof img, &cs, &co)) return -1; hostpath = img; }
    iso->f = fopen(hostpath, "rb");
    if (!iso->f) return -1;
    /* the sector layout: from the cue sheet, else where the volume descriptor is */
    static const uint32_t lay[4][2] = {{2048, 0}, {2352, 16}, {2352, 24}, {2336, 8}};
    uint8_t pvd[SECTOR]; int found = 0;
    for (int i = 0; i < 4 && !found; i++) {
        if (cue && (lay[i][0] != cs || lay[i][1] != co)) continue;
        iso->sector = lay[i][0]; iso->data_off = lay[i][1];
        found = !read_at(iso, 16 * SECTOR, pvd, SECTOR) && pvd[0] == 1 && !memcmp(pvd + 1, "CD001", 5);
    }
    if (!found) { fclose(iso->f); iso->f = NULL; return -1; }
    memcpy(iso->label, pvd + 40, 32); iso->label[32] = 0;
    for (int i = 31; i >= 0 && iso->label[i] == ' '; i--) iso->label[i] = 0;
    const uint8_t *root = pvd + 156;
    uint32_t lba = root[2] | (root[3] << 8) | (root[4] << 16) | ((uint32_t)root[5] << 24);
    uint32_t size = root[10] | (root[11] << 8) | (root[12] << 16) | ((uint32_t)root[13] << 24);
    scan_dir(iso, -1, "", lba, size, 0);
    return 0;
}

void iso_close(Iso *iso) {
    if (iso->f) fclose(iso->f);
    free(iso->e);
    memset(iso, 0, sizeof *iso);
}

int iso_find(const Iso *iso, const char *path) {
    char p[160]; int k = 0;
    while (*path == '\\' || *path == '/') path++;
    for (; *path && k < 159; path++) p[k++] = *path == '/' ? '\\' : (char)toupper((unsigned char)*path);
    while (k && p[k - 1] == '\\') k--;
    p[k] = 0;
    if (!k) return -2;
    for (int i = 0; i < iso->n; i++) if (!strcmp(iso->e[i].path, p)) return i;
    return -1;
}

uint32_t iso_read(Iso *iso, int entry, uint32_t pos, void *buf, uint32_t n) {
    if (entry < 0 || entry >= iso->n) return 0;
    const IsoEntry *e = &iso->e[entry];
    if (pos >= e->size) return 0;
    if (n > e->size - pos) n = e->size - pos;
    if (read_at(iso, (uint64_t)e->lba * SECTOR + pos, buf, n)) return 0;
    return n;
}
