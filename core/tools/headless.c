/* Headless test runner: runs the game with a scripted input timeline and
 * writes screenshots as PPM. Usage:
 *   headless <gamedir> <total_ms> <script> [loglevel] [args]
 * The program is GAME.exe[0] (LWAC_EXE overrides). Without [args] the game
 * profile builds the command line and the start-up keys from its defaults
 * (LWAC_NO_STARTUP_KEYS=1: no start-up keys).
 * Script lines:  <ms> key <hex scancode> [ext]   (press, release after 80 ms)
 *                <ms> down|up <hex scancode> [ext]
 *                <ms> type <text>
 *                <ms> shot <name>
 *                <ms> mouse <x0..1> <y0..1>
 *                <ms> click <buttons>
 *                <ms> hold <buttons> <ms>   (mouse buttons held that long)
 *                <ms> mips <n>              (CPU speed)
 *                <ms> gkey <SDL scancode> [mods]  (a key through GameInfo.key, as
 *                                           the frontend gives it; not passed on)
 *                <ms> gpad <SDL button>     (a gamepad button through GameInfo.pad)
 *                <ms> hires 1|0             (experimental high-res 3D view)
 *                <ms> hshot <name> <n>      (screenshot at 320n x 200n)
 * LWAC_SET="key=value;key=value": game settings (as in the ini file's
 * [game] section, read by the game profile) for GameInfo.start. */
#include "../pc/machine.h"
#include "../pc/hle.h"
#include "../game.h"
#include "../host/host.h"

/* the frontend's services for game code (host.h): nothing to show here */
static Config host_cfg;
static Machine *host_m;
void host_status(const char *msg) { fprintf(stderr, "[status] %s\n", msg); }
void host_ini_set(const char *section, const char *key, const char *value) { (void)section; (void)key; (void)value; }
void host_send_key(int xt, int down) { if (host_m) machine_key(host_m, xt & 0xFF, (xt & 0x100) != 0, down); }
Config *host_config(void) { return &host_cfg; }
void host_title(void) {}
void host_mouse_buttons(int buttons) { if (host_m) machine_mouse_buttons(host_m, buttons); }
int host_pad_layer(void) { return 0; }
void host_warp_pointer(double fx, double fy) { (void)fx; (void)fy; }
void host_toggle_monitor(void) {}
void host_path(const char *name, char *out, size_t n) { snprintf(out, n, "%s", name); }
void host_ini_set_file(const char *name, const char *section, const char *key, const char *value) { (void)name; (void)section; (void)key; (void)value; }
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <time.h>

typedef struct { double t; char cmd[16]; char arg[128]; } Ev;

/* LWAC_SET: the game's settings, as GameInfo.ini_read reads them */
static void apply_set(Config *c) {
    if (!getenv("LWAC_SET") || !GAME.ini_read) return;
    char buf[512]; snprintf(buf, sizeof buf, "%s", getenv("LWAC_SET"));
    char *save = NULL;   /* not strtok: ini_read may use it */
    for (char *kv = strtok_r(buf, ";", &save); kv; kv = strtok_r(NULL, ";", &save)) {
        char *eq = strchr(kv, '='); if (!eq) continue;
        *eq = 0;
        const char *v = eq + 1;
        if (!strcmp(kv, "sound")) c->sound = !strcmp(v, "speaker") || !strcmp(v, "pcspeaker") ? 3 : !strcmp(v, "sb") ? 2 : !strcmp(v, "off") || !strcmp(v, "0") ? 0 : 1;
        else GAME.ini_read(c, kv, v);
    }
}

static int ascii_to_scan(char ch, int *shift) {
    static const char *row = "\x1b" "1234567890-=\b\tqwertyuiop[]\r\0asdfghjkl;'`\0\\zxcvbnm,./";
    *shift = 0;
    if (isupper((unsigned char)ch)) { *shift = 1; ch = (char)tolower((unsigned char)ch); }
    if (ch == ' ') return 0x39;
    for (int i = 0; i < 0x35; i++) if (row[i] == ch && ch) return i + 1;
    return 0;
}

static void shot(Machine *m, const char *name) {
    static uint32_t buf[640 * 480];
    int w, h;
    machine_render(m, buf, &w, &h);
    char fn[256]; snprintf(fn, sizeof fn, "%s.ppm", name);
    FILE *f = fopen(fn, "wb");
    fprintf(f, "P6 %d %d 255\n", w, h);
    for (int i = 0; i < w * h; i++) { uint32_t p = buf[i]; fputc(p & 255, f); fputc((p >> 8) & 255, f); fputc((p >> 16) & 255, f); }
    fclose(f);
    fprintf(stderr, "[shot] %s (%dx%d) mode %02X t=%.0fms CS:IP=%04X:%04X DS=%04X\n", fn, w, h, m->vmode, m->time_us / 1000, m->cpu.s[CS], m->cpu.ip, m->cpu.s[DS]);
}

static void hshot(Machine *m, const char *arg) {
    char name[128]; int n = 4;
    if (sscanf(arg, "%127s %d", name, &n) < 1) return;
    uint32_t *buf = malloc((size_t)320 * n * 200 * n * 4);
    clock_t t0 = clock();
    int ok = 0;
    for (int i = 0; i < 10; i++) ok = machine_render_hires(m, n, buf);
    double ms = (double)(clock() - t0) * 1000.0 / CLOCKS_PER_SEC / 10;
    if (ok) {
        char fn[256]; snprintf(fn, sizeof fn, "%s.ppm", name);
        FILE *f = fopen(fn, "wb");
        fprintf(f, "P6 %d %d 255\n", 320 * n, 200 * n);
        for (int i = 0; i < 320 * n * 200 * n; i++) { uint32_t p = buf[i]; fputc(p & 255, f); fputc((p >> 8) & 255, f); fputc((p >> 16) & 255, f); }
        fclose(f);
    }
    machine_hires_debug(m, stderr);
    fprintf(stderr, "[hshot] %s n=%d %s state='%s' t=%.0fms compose %.2f ms\n", name, n, ok ? "ok" : "not available", machine_hires_state(m), m->time_us / 1000, ms);
    free(buf);
}

static double point_x, point_y;
int main(int argc, char **argv) {
    if (argc < 4) { fprintf(stderr, "usage\n"); return 1; }
    /* args: as given, otherwise what the game builds from its default settings */
    char dargs[128] = "";
    if (argc <= 5 && GAME.build_args) {
        static Config c;
        c.sound = 1; c.detail = 5; c.joystick = 1;
        snprintf(c.gamedir, sizeof c.gamedir, "%s", argv[1]);
        if (GAME.defaults) GAME.defaults(&c);
        apply_set(&c);
        GAME.build_args(&c, 1, dargs, sizeof dargs);
    }
    const char *args = argc > 5 ? argv[5] : dargs;
    const char *exe = getenv("LWAC_EXE") ? getenv("LWAC_EXE") : GAME.exe[0];
    Machine *m = machine_create(argv[1], exe, args);
    if (!m) return 1;
    host_m = m;
    if (GAME.default_mips > 0) m->ips = GAME.default_mips;
    if (argc <= 5 && GAME.startup_keys && !getenv("LWAC_NO_STARTUP_KEYS")) {
        static Config c;
        c.sound = 1; c.detail = 5; c.joystick = 1;
        if (GAME.defaults) GAME.defaults(&c);
        uint8_t codes[16] = {0};
        GAME.startup_keys(&c, 1, codes);
        if (codes[0]) machine_queue_keys(m, codes, GAME.startup_delay_ms);
    }
    if (argc > 4) m->log_level = atoi(argv[4]);
    double total = atof(argv[2]);
    FILE *wav = NULL; long wav_frames = 0;
    if (getenv("LWAC_WAV")) { wav = fopen(getenv("LWAC_WAV"), "wb"); machine_set_audio_rate(m, 44100); fseek(wav, 44, SEEK_SET); }
    if (getenv("LWAC_SPEAKER") && !strcmp(getenv("LWAC_SPEAKER"), "adlib")) machine_set_speaker_mode(m, 1);
    if (getenv("LWAC_SPEAKER") && !strcmp(getenv("LWAC_SPEAKER"), "tandy")) machine_set_speaker_mode(m, 2);
    if (getenv("LWAC_SKY")) m->post_fx = atoi(getenv("LWAC_SKY"));
    if (GAME.frame_by_retrace && GAME.default_fps > 0) machine_set_retrace(m, GAME.default_fps, 1);
    if (getenv("LWAC_FPS")) { if (GAME.frame_by_retrace) machine_set_retrace(m, atof(getenv("LWAC_FPS")), 1); else machine_set_frame_rate(m, atof(getenv("LWAC_FPS"))); }
    if (GAME.start) {
        static Config c;
        c.sound = 1; c.detail = 5; c.joystick = 1; c.mips = m->ips; c.frame_rate = GAME.default_fps; c.volume = 100;
        if (GAME.defaults) GAME.defaults(&c);
        apply_set(&c);
        host_cfg = c;   /* what host_config() gives the game profile */
        GAME.start(m, &c);
    }
    static Ev ev[8192]; int nev = 0;
    FILE *sf = fopen(argv[3], "r");
    char line[256];
    while (sf && fgets(line, sizeof line, sf) && nev < 8192) {
        if (line[0] == '#' || line[0] == '\n') continue;
        Ev *e = &ev[nev];
        e->arg[0] = 0;
        int n = 0;
        if (sscanf(line, "%lf %15s %n", &e->t, e->cmd, &n) >= 2) {
            snprintf(e->arg, sizeof e->arg, "%s", line + n);
            size_t l = strlen(e->arg); while (l && (e->arg[l - 1] == '\n' || e->arg[l - 1] == '\r')) e->arg[--l] = 0;
            nev++;
        }
    }
    if (sf) fclose(sf);
    int ei = 0;
    double step = 5.0; /* ms */
    for (double t = 0; t < total && !m->exited; t += step) {
        while (ei < nev && ev[ei].t <= t) {
            Ev *e = &ev[ei++];
            if (!strcmp(e->cmd, "shot")) shot(m, e->arg);
            else if (!strcmp(e->cmd, "hires")) machine_set_hires(m, atoi(e->arg));
            else if (!strcmp(e->cmd, "hshot")) hshot(m, e->arg);
            else if (!strcmp(e->cmd, "hsrc")) machine_set_hires_sources(m, atoi(e->arg));
            else if (!strcmp(e->cmd, "hhold")) m->hires_hold = atoi(e->arg);
            else if (!strcmp(e->cmd, "dots")) m->ground_dots = atoi(e->arg);
            else if (!strcmp(e->cmd, "dotsrandom")) m->dots_random = atoi(e->arg);
            else if (!strcmp(e->cmd, "dotsspacing")) m->dots_spacing = atoi(e->arg);
            else if (!strcmp(e->cmd, "dotsnosea")) m->dots_no_sea = atoi(e->arg);
            else if (!strcmp(e->cmd, "fps")) {
                /* sample the framebuffer every 2 ms for N ms and count changes */
                double dur = atof(e->arg); uint32_t last = 0; int changes = 0; uint32_t b0 = m->cpu.vram_blits, by0 = m->cpu.vram_bytes;
                for (double tt = 0; tt < dur; tt += 2) {
                    machine_run(m, 2000);
                    uint32_t h = 2166136261u;
                    for (int i = 0; i < 64000; i += 7) h = (h ^ m->mem[0xA0000 + i]) * 16777619u;
                    if (h != last) changes++;
                    last = h;
                }
                t += dur;
                fprintf(stderr, "[fps] %d frame changes, %u blits in %.0f ms, %.0f KB (mips %.0f)\n", changes, m->cpu.vram_blits - b0, dur, (m->cpu.vram_bytes - by0) / 1024.0, m->ips);
            }
            else if (!strcmp(e->cmd, "mips")) m->ips = atof(e->arg);
            else if (!strcmp(e->cmd, "typ")) { double r, d; sscanf(e->arg, "%lf %lf", &r, &d); m->typ_rate_hz = r; m->typ_delay_us = d * 1000; }
            else if (!strcmp(e->cmd, "stats")) {
                uint64_t f0 = machine_frames(m), j0 = m->joy_triggers, w0 = m->cpu.vram_writes, s0 = m->stat_3da, d0 = m->stat_dac, i16 = m->int_count[0x16];
                double dur = atof(e->arg); machine_run(m, dur * 1000); t += dur;
                fprintf(stderr, "[stats] t=%.0f %.0fms: vram %llu bytes/s, 3DA %llu/s, DAC %llu/s, int16 %llu/s joy %.1f/s FRAMES %.1f/s\n", m->time_us / 1000, dur, (unsigned long long)((m->cpu.vram_writes - w0) * 1000 / dur), (unsigned long long)((m->stat_3da - s0) * 1000 / dur), (unsigned long long)((m->stat_dac - d0) * 1000 / dur), (unsigned long long)((m->int_count[0x16] - i16) * 1000 / dur), (m->joy_triggers - j0) * 1000.0 / dur, (machine_frames(m) - f0) * 1000.0 / dur);
            }
            else if (!strcmp(e->cmd, "pace")) machine_set_frame_rate(m, atof(e->arg));
            else if (!strcmp(e->cmd, "ticks")) { fprintf(stderr, "[ticks] t=%.0f raised=%llu lost=%llu wall=%.2fs\n", m->time_us/1000, (unsigned long long)m->ticks_raised, (unsigned long long)m->lost_ticks, (double)clock()/CLOCKS_PER_SEC); }
            else if (!strcmp(e->cmd, "thr")) fprintf(stderr, "[thr] t=%.0f %d cs=%04X ds=%04X\n", m->time_us / 1000, machine_throttle(m), m->thr_cs, m->thr_ds);
            else if (!strcmp(e->cmd, "joy4")) { float x, y, x2, y2; int b = 0; sscanf(e->arg, "%f %f %f %f %d", &x, &y, &x2, &y2, &b); machine_joystick(m, x, y, x2, y2, b); }
            else if (!strcmp(e->cmd, "joy")) { float x, y; int b = 0; sscanf(e->arg, "%f %f %d", &x, &y, &b); machine_joystick(m, x, y, -2, -2, b); }
            else if (!strcmp(e->cmd, "key") || !strcmp(e->cmd, "down") || !strcmp(e->cmd, "up")) {
                unsigned sc; char ext[8] = "";
                sscanf(e->arg, "%x %7s", &sc, ext);
                int x = !strcmp(ext, "ext");
                if (strcmp(e->cmd, "up")) machine_key(m, (int)sc, x, 1);
                if (!strcmp(e->cmd, "key")) {
                    /* schedule release by running a little first */
                    machine_run(m, 80000);
                    t += 80;
                    machine_key(m, (int)sc, x, 0);
                } else if (!strcmp(e->cmd, "up")) machine_key(m, (int)sc, x, 0);
            } else if (!strcmp(e->cmd, "type")) {
                for (char *p = e->arg; *p; p++) {
                    int sh; int sc = ascii_to_scan(*p, &sh);
                    if (!sc) continue;
                    if (sh) machine_key(m, 0x2A, 0, 1);
                    machine_key(m, sc, 0, 1); machine_run(m, 60000); machine_key(m, sc, 0, 0);
                    if (sh) machine_key(m, 0x2A, 0, 0);
                    machine_run(m, 60000); t += 120;
                }
            } else if (!strcmp(e->cmd, "mouse")) {
                double x, y; sscanf(e->arg, "%lf %lf", &x, &y); if (GAME.mouse_menu && GAME.mouse_menu(m)) { point_x = x; point_y = y; GAME.mouse_at(m, x, y, 0); } else machine_mouse_abs(m, x, y);
            } else if (!strcmp(e->cmd, "gkey") && GAME.key) {
                int sc = 0, mods = 0; sscanf(e->arg, "%d %x", &sc, &mods);
                GAME.key(m, sc, 1, 0, mods); machine_run(m, 80000); t += 80; GAME.key(m, sc, 0, 0, mods);
            } else if (!strcmp(e->cmd, "gpad") && GAME.pad) {
                int b = atoi(e->arg);
                GAME.pad(m, b, 1); machine_run(m, 80000); t += 80; GAME.pad(m, b, 0);
            } else if (!strcmp(e->cmd, "hold")) {
                int b = 0, ms = 100; sscanf(e->arg, "%d %d", &b, &ms); machine_mouse_buttons(m, b); machine_run(m, ms * 1000.0); t += ms; machine_mouse_buttons(m, 0);
            } else if (!strcmp(e->cmd, "click")) {
                int b = atoi(e->arg); machine_mouse_buttons(m, b); machine_run(m, 100000); t += 100; machine_mouse_buttons(m, 0);
            } else if (!strcmp(e->cmd, "mbtn")) {
                if (GAME.mouse_menu && GAME.mouse_menu(m)) GAME.mouse_at(m, point_x, point_y, atoi(e->arg)); else machine_mouse_buttons(m, atoi(e->arg));
            } else if (!strcmp(e->cmd, "rel")) {
                int dx, dy; sscanf(e->arg, "%d %d", &dx, &dy); machine_mouse_move(m, dx, dy);
            } else if (!strcmp(e->cmd, "dump")) {
                FILE *df = fopen(e->arg, "wb"); fwrite(m->mem, 1, 0x100000, df); fclose(df);
            } else if (!strcmp(e->cmd, "poke")) {   /* poke <linear hex> <word hex> */
                unsigned a, v; sscanf(e->arg, "%x %x", &a, &v); m->mem[a] = v & 0xFF; m->mem[a + 1] = v >> 8;
            } else if (!strcmp(e->cmd, "mickey")) {
                int dx, dy; sscanf(e->arg, "%d %d", &dx, &dy); m->mouse_mickey_x += dx; m->mouse_mickey_y += dy;
            }
        }
        if (!(GAME.paused && GAME.paused(m))) machine_run(m, step * 1000);
        if (GAME.frame) GAME.frame(m);
        if (wav) { int16_t ab[4096 * 2]; int n; while ((n = machine_audio_pull(m, ab, 4096)) > 0) { fwrite(ab, 4, (size_t)n, wav); wav_frames += n; } }
    }
    if (wav) {
        uint32_t data = (uint32_t)wav_frames * 4, riff = 36 + data, sr = 44100, br = 44100 * 4, fmt = 16; uint16_t pcm = 1, ch = 2, ba = 4, bps = 16;
        fseek(wav, 0, SEEK_SET);
        fwrite("RIFF", 1, 4, wav); fwrite(&riff, 4, 1, wav); fwrite("WAVEfmt ", 1, 8, wav); fwrite(&fmt, 4, 1, wav);
        fwrite(&pcm, 2, 1, wav); fwrite(&ch, 2, 1, wav); fwrite(&sr, 4, 1, wav); fwrite(&br, 4, 1, wav); fwrite(&ba, 2, 1, wav); fwrite(&bps, 2, 1, wav);
        fwrite("data", 1, 4, wav); fwrite(&data, 4, 1, wav); fclose(wav);
        fprintf(stderr, "wav: %ld frames\n", wav_frames);
    }
    fprintf(stderr, "done at t=%.0fms CS:IP=%04X:%04X exited=%d icount=%llu\n", m->time_us / 1000, m->cpu.s[CS], m->cpu.ip, m->exited, (unsigned long long)m->cpu.icount);
    fprintf(stderr, "joy reads %llu triggers %llu\n", (unsigned long long)m->joy_reads, (unsigned long long)m->joy_triggers);
    fprintf(stderr, "mouse_active=%d in_3d=%d\n", machine_mouse_active(m), machine_in_3d(m));
    for (int v = 8; v <= 9; v++) fprintf(stderr, "vec %02X = %04X:%04X\n", v, m->mem[v*4+2] | m->mem[v*4+3] << 8, m->mem[v*4] | m->mem[v*4+1] << 8);
    fprintf(stderr, "ints:");
    for (int i = 0; i < 256; i++) if (m->int_count[i]) fprintf(stderr, " %02X:%llu", i, (unsigned long long)m->int_count[i]);
    fprintf(stderr, "\n");
    shot(m, "final");
    machine_destroy(m);
    return 0;
}
