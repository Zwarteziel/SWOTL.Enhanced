/* ZWZ.DOS.Enhanced.Core - finding synth ROMs by their content (see roms.h).
 * GPL-3.0-or-later. The SC-55 hashes are those of jcmoyer's Nuked-SC55
 * (standard_romsets.cpp, GPL-2.0-or-later). */
#include "roms.h"
#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <windows.h>
#endif
#ifdef CORE_MT32
#include <mt32emu.h>
#endif

/* ------------------------------------------------------------------ SHA-256 */
static const uint32_t K256[64] = {
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
    0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
    0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
    0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
    0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
    0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
    0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))
static void sha256_block(uint32_t h[8], const uint8_t *p) {
    uint32_t w[64], a, b, c, d, e, f, g, k;
    for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[i * 4] << 24 | p[i * 4 + 1] << 16 | p[i * 4 + 2] << 8 | p[i * 4 + 3];
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = h[0]; b = h[1]; c = h[2]; d = h[3]; e = h[4]; f = h[5]; g = h[6]; k = h[7];
    for (int i = 0; i < 64; i++) {
        uint32_t t1 = k + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + K256[i] + w[i];
        uint32_t t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        k = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += k;
}
/* the hash of a file as 64 hex digits; 0 = read */
static int sha256_file(const char *path, char hex[65]) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    static uint8_t buf[65536 + 128];
    uint64_t total = 0; size_t n;
    while ((n = fread(buf, 1, 65536, f)) == 65536) { for (size_t i = 0; i < n; i += 64) sha256_block(h, buf + i); total += n; }
    fclose(f);
    total += n;
    size_t full = n & ~(size_t)63;
    for (size_t i = 0; i < full; i += 64) sha256_block(h, buf + i);
    size_t rest = n - full;
    memmove(buf, buf + full, rest);
    buf[rest++] = 0x80;
    while (rest % 64 != 56) buf[rest++] = 0;
    for (int i = 7; i >= 0; i--) buf[rest++] = (uint8_t)((total * 8) >> (i * 8));
    for (size_t i = 0; i < rest; i += 64) sha256_block(h, buf + i);
    for (int i = 0; i < 8; i++) snprintf(hex + i * 8, 9, "%08x", h[i]);
    return 0;
}

/* ------------------------------------------------------------------ files */
typedef struct { char path[1024]; long size; char hash[65]; } Cand;
#define MAXC 48

static int is_dir(const char *p) { struct stat st; return stat(p, &st) == 0 && S_ISDIR(st.st_mode); }
static int not_on_disk(const char *p) {
#ifdef _WIN32
    DWORD a = GetFileAttributesA(p);
    return a != INVALID_FILE_ATTRIBUTES && (a & (0x1000 | 0x40000 | 0x400000));   /* offline, recall on open / data access */
#else
    (void)p; return 0;
#endif
}
/* the files of a folder with one of the sizes */
static int list_files(const char *dir, const long *sizes, int nsizes, Cand *c) {
    DIR *d = opendir(dir); struct dirent *e; int n = 0, seen = 0;
    if (!d) return 0;
    while ((e = readdir(d)) && n < MAXC && seen < 2000) {
        if (e->d_name[0] == '.') continue;
        seen++;
        char p[1100]; struct stat st;
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        if (stat(p, &st) || !S_ISREG(st.st_mode)) continue;
        int ok = 0;
        for (int i = 0; i < nsizes; i++) ok |= st.st_size == sizes[i];
        if (!ok || not_on_disk(p)) continue;
        snprintf(c[n].path, sizeof c[n].path, "%s", p);
        c[n].size = (long)st.st_size; c[n].hash[0] = 0;
        n++;
    }
    closedir(d);
    return n;
}

/* ------------------------------------------------------------------ SC-55 */
static const struct {
    const char *name, *model; int mk1;
    const char *h[5];   /* mk1: rom1 rom2 wave1 wave2 wave3; mk2: rom1 rom2 wave1 wave2 smrom */
} sc_sets[] = {
#define W1 "5655509a531804f97ea2d7ef05b8fec20ebf46216b389a84c44169257a4d2007"
#define W2 "c655b159792d999b90df9e4fa782cf56411ba1eaa0bb3ac2bdaf09e1391006b1"
#define W3 "334b2d16be3c2362210fdbec1c866ad58badeb0f84fd9bf5d0ac599baf077cc2"
    {"SC-55 v1.21", "SC-55-v1.21", 1, {"7e1bacd1d7c62ed66e465ba05597dcd60dfc13fc23de0287fdbce6cf906c6544", "effc6132d68f7e300aaef915ccdd08aba93606c22d23e580daf9ea6617913af1", W1, W2, W3}},
    {"SC-55 v1.20", "SC-55-v1.20", 1, {"7e1bacd1d7c62ed66e465ba05597dcd60dfc13fc23de0287fdbce6cf906c6544", "22ce6ca59e6332143b335525e81fab501ea6fccce4b7e2f3bfc2cc8bf6612ff6", W1, W2, W3}},
    {"SC-55 v2.00", "SC-55-v2.00", 1, {"24a65c97cdbaa847d6f59193523ce63c73394b4b693a6517ee79441f2fb8a3ee", "f5dac35d450ab986570a209dff3816eec75cee669e161f54b51224b467dd0bcc", W1, W2, W3}},
    {"SC-55 v1.10", "SC-55-v1.10", 1, {"2fe88ec39f3ef4b1de8cdf74527419467975c47f7aacfcd07605e01d54bd89b5", "ec064d6c4fc70ec990911089d966043cb819fba0e26e6f6afdd0a05e5301b91b", W1, W2, W3}},
    {"SC-55 v1.00", "SC-55-v1.00", 1, {"b4ecf44bc0520322b0d114d397951d3bf92ca6fa51d0d27b2407df58a6be2efe", "014e2e21ea30de7a1e4f1cdea14dd9a719960535e257a9e40e98dbb1a5870226", W1, W2, W3}},
    {"SC-55mk2 v1.01", "SC-55mk2-v1.01", 0, {"8a1eb33c7599b746c0c50283e4349a1bb1773b5c0ec0e9661219bf6c067d2042", "a4c9fd821059054c7e7681d61f49ce6f42ed2fe407a7ec1ba0dfdc9722582ce0",
        "c6429e21b9b3a02fbd68ef0b2053668433bee0bccd537a71841bc70b8874243b", "5b753f6cef4cfc7fcafe1430fecbb94a739b874e55356246a46abe24097ee491", "b0b5f865a403f7308b4be8d0ed3ba2ed1c22db881b8a8326769dea222f6431d8"}},
};
#define NSC (int)(sizeof sc_sets / sizeof sc_sets[0])

static int model_is(const char *a, const char *b) {   /* "SC-55-v1.21" ~ "sc55 v1.21" */
    char x[64], y[64]; int i = 0, j = 0;
    for (; *a && i < 63; a++) if ((*a >= '0' && *a <= '9') || ((*a | 32) >= 'a' && (*a | 32) <= 'z')) x[i++] = (char)(*a | ((*a >= 'A' && *a <= 'Z') ? 32 : 0));
    for (; *b && j < 63; b++) if ((*b >= '0' && *b <= '9') || ((*b | 32) >= 'a' && (*b | 32) <= 'z')) y[j++] = (char)(*b | ((*b >= 'A' && *b <= 'Z') ? 32 : 0));
    x[i] = y[j] = 0;
    return i && !strcmp(x, y);
}

static int sc_in_dir(const char *dir, const char *model, RomSet *out) {
    static const long sizes[] = {4096, 32768, 65536, 131072, 262144, 524288, 1048576, 2097152};
    static Cand c[MAXC];
    int n = list_files(dir, sizes, 8, c);
    if (n < 5) return 0;
    for (int i = 0; i < n; i++) if (sha256_file(c[i].path, c[i].hash)) c[i].hash[0] = 0;
    int order[NSC + 1], no = 0;
    for (int s = 0; s < NSC; s++) if (model && model[0] && model_is(model, sc_sets[s].model)) order[no++] = s;
    for (int s = 0; s < NSC; s++) if (!(no && order[0] == s)) order[no++] = s;
    for (int k = 0; k < no; k++) {
        int s = order[k], idx[5], ok = 1;
        for (int r = 0; r < 5 && ok; r++) {
            idx[r] = -1;
            for (int i = 0; i < n; i++) if (!strcmp(c[i].hash, sc_sets[s].h[r])) {
                int used = 0;   /* one file for one place */
                for (int q = 0; q < r; q++) used |= idx[q] == i;
                if (!used) { idx[r] = i; break; }
            }
            ok = idx[r] >= 0;
        }
        if (!ok) continue;
        memset(out, 0, sizeof *out);
        snprintf(out->dir, sizeof out->dir, "%s", dir);
        snprintf(out->name, sizeof out->name, "%s", sc_sets[s].name);
        snprintf(out->model, sizeof out->model, "%s", sc_sets[s].model);
        out->mk1 = sc_sets[s].mk1;
        snprintf(out->rom1, sizeof out->rom1, "%s", c[idx[0]].path);
        snprintf(out->rom2, sizeof out->rom2, "%s", c[idx[1]].path);
        snprintf(out->wave[0], sizeof out->wave[0], "%s", c[idx[2]].path);
        snprintf(out->wave[1], sizeof out->wave[1], "%s", c[idx[3]].path);
        if (out->mk1) snprintf(out->wave[2], sizeof out->wave[2], "%s", c[idx[4]].path);
        else snprintf(out->smrom, sizeof out->smrom, "%s", c[idx[4]].path);
        return 1;
    }
    return 0;
}

/* ------------------------------------------------------------------ MT-32 */
static int mt_in_dir(const char *dir, const char *model, RomSet *out) {
#ifdef CORE_MT32
    static const long sizes[] = {32768, 65536, 131072, 524288, 1048576};
    static Cand c[MAXC];
    int n = list_files(dir, sizes, 5, c);
    if (n < 2) return 0;
    int want_mt32 = model && !strncasecmp(model, "mt32", 4);
    int best = -1, bc = -1, bp = -1; char bname[64] = "", bid[64] = "";
    for (int i = 0; i < n; i++) {
        mt32emu_rom_info ci;
        if (c[i].size > 131072 || mt32emu_identify_rom_file(&ci, c[i].path, NULL) != MT32EMU_RC_OK || !ci.control_rom_id) continue;
        int cm = strstr(ci.control_rom_id, "cm32l") != NULL;
        int score = (cm != want_mt32) ? 2 : 1;   /* the wanted model first */
        if (score <= best) continue;
        for (int j = 0; j < n; j++) {
            mt32emu_rom_info pi;
            if (c[j].size < 524288 || mt32emu_identify_rom_file(&pi, c[j].path, NULL) != MT32EMU_RC_OK || !pi.pcm_rom_id) continue;
            /* a CM-32L takes the CM-32L PCM ROM, an MT-32 the MT-32's (one file, not halves) */
            if (!strstr(pi.pcm_rom_id, cm ? "cm32l" : "mt32") || strstr(pi.pcm_rom_id, "_l") || strstr(pi.pcm_rom_id, "_h")) continue;
            /* a pair that one machine takes */
            const char *ids[64]; size_t nm = mt32emu_get_machine_ids(ids, 64), k;
            for (k = 0; k < nm; k++) {
                mt32emu_rom_info a, b;
                if (mt32emu_identify_rom_file(&a, c[i].path, ids[k]) == MT32EMU_RC_OK && a.control_rom_id &&
                    mt32emu_identify_rom_file(&b, c[j].path, ids[k]) == MT32EMU_RC_OK && b.pcm_rom_id) break;
            }
            if (k == nm) continue;
            best = score; bc = i; bp = j;
            snprintf(bname, sizeof bname, "%s", ci.control_rom_description ? ci.control_rom_description : ci.control_rom_id);
            snprintf(bid, sizeof bid, "%s", ci.control_rom_id);
            break;
        }
    }
    if (best < 0) return 0;
    memset(out, 0, sizeof *out);
    snprintf(out->dir, sizeof out->dir, "%s", dir);
    snprintf(out->name, sizeof out->name, "%s", bname);
    snprintf(out->ctrl, sizeof out->ctrl, "%s", c[bc].path);
    snprintf(out->pcm, sizeof out->pcm, "%s", c[bp].path);
    out->cm32l = strstr(bid, "cm32l") != NULL;
    snprintf(out->model, sizeof out->model, "%s", out->cm32l ? "cm32l" : "mt32");
    return 1;
#else
    (void)dir; (void)model; (void)out;
    return 0;
#endif
}

int roms_in_dir(int kind, const char *dir, const char *model, RomSet *out) {
    return kind == ROMS_SC55 ? sc_in_dir(dir, model, out) : kind == ROMS_MT32 ? mt_in_dir(dir, model, out) : 0;
}

/* ------------------------------------------------------------------ search */
typedef struct {
    int kind; const char *model;
    RomSet first, found; int have_first, done, dirs;
} Search;

static int wanted(const Search *s, const RomSet *r) {
    if (!s->model || !s->model[0]) return 1;
    if (s->kind == ROMS_MT32) return r->cm32l == (strncasecmp(s->model, "mt32", 4) != 0);
    return model_is(s->model, r->model);
}
static void visit(Search *s, const char *dir) {
    if (s->done || s->dirs++ > 600) return;
    RomSet r;
    if (!roms_in_dir(s->kind, dir, s->model, &r)) return;
    if (!s->have_first) { s->first = r; s->have_first = 1; }
    if (wanted(s, &r)) { s->found = r; s->done = 1; }
}
static void visit_tree(Search *s, const char *dir, int depth) {
    visit(s, dir);
    if (depth <= 0 || s->done) return;
    DIR *d = opendir(dir); struct dirent *e; int n = 0;
    if (!d) return;
    while (!s->done && (e = readdir(d)) && n < 300) {
        if (e->d_name[0] == '.') continue;
        char p[1100];
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        if (!is_dir(p)) continue;
        n++;
        visit_tree(s, p, depth - 1);
    }
    closedir(d);
}

int roms_find(int kind, const char *const *roots, int nroots, const char *model, RomSet *out) {
    static const char *mt_names[] = {"mt32-roms", "MT-32", "mt32", "MT32", "CM-32L", "cm32l", "roms", "ROMs", NULL};
    static const char *sc_names[] = {"soundcanvas-roms", "SC-55", "sc55", "SC55", "soundcanvas", "Sound Canvas", "roms", "ROMs", NULL};
    const char **names = kind == ROMS_SC55 ? sc_names : mt_names;
    Search s; memset(&s, 0, sizeof s); s.kind = kind; s.model = model;
    /* the usual folder names first (with their subfolders: DOSBox Staging
     * keeps one Sound Canvas model per subfolder) */
    for (int r = 0; r < nroots && !s.done; r++)
        for (int i = 0; names[i] && !s.done; i++) {
            char p[1100];
            snprintf(p, sizeof p, "%s/%s", roots[r], names[i]);
            if (is_dir(p)) visit_tree(&s, p, 1);
        }
    /* then the roots and two levels of their subfolders */
    for (int r = 0; r < nroots && !s.done; r++)
        if (is_dir(roots[r])) visit_tree(&s, roots[r], 2);
    if (s.done) { *out = s.found; return 1; }
    if (s.have_first) { *out = s.first; return 1; }
    return 0;
}
