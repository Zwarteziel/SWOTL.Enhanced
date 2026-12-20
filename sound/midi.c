/* ZWZ.DOS.Enhanced.Core - MIDI synthesizers: Munt (MT-32), Nuked-SC55 (Sound
 * Canvas), real MIDI ports (Windows, winmm) and the game's own. From
 * BloodNet Enhanced. GPL-3.0-or-later. */
#include "midi.h"
#include "roms.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#ifdef CORE_MT32
#include <mt32emu.h>
#endif
#ifdef _WIN32
#include <windows.h>
#include <mmsystem.h>
#endif

#ifdef CORE_SC55
/* the Nuked-SC55 core (third_party/nuked-sc55, C++ with C linkage) */
int sc55_open_files(const char *rom1, const char *rom2, const char *const *wave, const char *smrom, int mk1, char *err, int errlen);
void sc55_midi(const unsigned char *b, int n);
int sc55_render(short *out, int frames);
#endif

#define QUEUE 4096
typedef struct { double t; int len; uint8_t data[512]; } Event;

struct Synth {
    int kind;
    char name[160];
    int rate;
#ifdef CORE_MT32
    /* Munt */
    mt32emu_context mt;
#endif
    /* SC-55: Nuked-SC55 gives twice the real unit's 32 kHz rate; resampled
     * with a windowed-sinc low-pass at the real unit's 16 kHz limit (and below
     * the output's own), then the analog output filter (first order, as
     * DOSBox Staging) */
    int src_rate; double src_pos;
    float *sinc; int taps, phases;                  /* sinc[phase * taps + k] */
    float hist[2][512]; int hist_n;                 /* last input frames, newest at the end */
    double lpf_a, lpf_y[2];
    double dc_r, dc_x[2], dc_y[2];                  /* the output's coupling capacitor: no DC */
    int sc55_started;
    /* the game's own */
    SynthGame game; void *game_ctx;
#ifdef _WIN32
    /* real port */
    HMIDIOUT out;
    HANDLE thread; CRITICAL_SECTION lock; volatile int quit;
    Event *q; int q_head, q_tail;
    double emu_ref, wall_ref;     /* emulated us <-> wall ms */
    int rev0; int sysex_delay_ms;
    uint8_t long_buf[1024];
#endif
};

int synth_kind(const Synth *s) { return s ? s->kind : SYNTH_NONE; }
const char *synth_name(const Synth *s) { return s ? s->name : ""; }
void *synth_game_ctx(const Synth *s) { return s && s->kind == SYNTH_GAME ? s->game_ctx : NULL; }

Synth *synth_open_game(const SynthGame *g, void *ctx, const char *name, int rate) {
    Synth *s = calloc(1, sizeof *s);
    s->kind = SYNTH_GAME; s->rate = rate; s->game = *g; s->game_ctx = ctx;
    snprintf(s->name, sizeof s->name, "%s", name ? name : "game synthesizer");
    return s;
}

#ifdef _WIN32
static double wall_ms(void) {
    static LARGE_INTEGER f; LARGE_INTEGER c;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1000.0 / (double)f.QuadPart;
}
static void port_send(Synth *s, const Event *e) {
    if (e->data[0] == 0xF0) {
        MIDIHDR h; memset(&h, 0, sizeof h);
        memcpy(s->long_buf, e->data, (size_t)e->len);
        h.lpData = (LPSTR)s->long_buf; h.dwBufferLength = (DWORD)e->len;
        if (midiOutPrepareHeader(s->out, &h, sizeof h) == MMSYSERR_NOERROR) {
            midiOutLongMsg(s->out, &h, sizeof h);
            for (int i = 0; i < 500 && !(h.dwFlags & MHDR_DONE); i++) Sleep(1);
            midiOutUnprepareHeader(s->out, &h, sizeof h);
        }
        /* a first-generation MT-32 needs time to digest a SysEx message;
         * without it: "Exc. Buffer overflow" and wrong sounds */
        if (s->rev0) Sleep((DWORD)s->sysex_delay_ms);
    } else {
        DWORD m = e->data[0] | (e->len > 1 ? e->data[1] << 8 : 0) | (e->len > 2 ? e->data[2] << 16 : 0);
        midiOutShortMsg(s->out, m);
    }
}
static DWORD WINAPI port_thread(LPVOID arg) {
    Synth *s = arg;
    const double latency = 40.0;   /* ms: smooths out the emulation running in bursts */
    while (!s->quit) {
        EnterCriticalSection(&s->lock);
        if (s->q_head == s->q_tail) { LeaveCriticalSection(&s->lock); Sleep(1); continue; }
        Event e = s->q[s->q_head];
        double due = s->wall_ref + (e.t - s->emu_ref) / 1000.0 + latency;
        double now = wall_ms();
        if (now < due && due - now < 1000.0) { LeaveCriticalSection(&s->lock); Sleep(due - now > 2 ? 2 : 1); continue; }
        s->q_head = (s->q_head + 1) % QUEUE;
        LeaveCriticalSection(&s->lock);
        port_send(s, &e);
    }
    return 0;
}
#endif

void synth_list_ports(char *out, int outsz) {
    out[0] = 0;
#ifdef _WIN32
    UINT n = midiOutGetNumDevs();
    int o = 0;
    for (UINT i = 0; i < n; i++) {
        MIDIOUTCAPSA caps;
        if (midiOutGetDevCapsA(i, &caps, sizeof caps) == MMSYSERR_NOERROR)
            o += snprintf(out + o, (size_t)(outsz - o > 0 ? outsz - o : 0), "%s\"%s\"", o ? ", " : "", caps.szPname);
    }
#endif
}

static int contains_ci(const char *hay, const char *needle) {
    size_t n = strlen(needle);
    for (; *hay; hay++) {
        size_t i = 0;
        while (i < n && hay[i] && ((hay[i] | 32) == (needle[i] | 32))) i++;
        if (i == n) return 1;
    }
    return 0;
}

static int sc55_filter_hz = 11000;
void synth_set_sc55_filter(int hz) { sc55_filter_hz = hz < 0 ? 0 : hz; }
static int mt32_model_pref;   /* 0 = CM-32L if present, 1 = MT-32 */
void synth_set_mt32_model(int mt32) { mt32_model_pref = mt32 ? 1 : 0; }
static char sc55_model_pref[32] = "SC-55-v1.21";
void synth_set_sc55_model(const char *model) { snprintf(sc55_model_pref, sizeof sc55_model_pref, "%s", model ? model : ""); }
/* the ROM set in a folder (or below it): by content, whatever the files are called */
static int find_set(int kind, const char *dir, const char *model, RomSet *r) {
    return roms_in_dir(kind, dir, model, r) || roms_find(kind, &dir, 1, model, r);
}

Synth *synth_open(int kind, const char *arg, int rate, int rev0, char *err, int errlen) {
    Synth *s = calloc(1, sizeof *s);
    s->kind = kind; s->rate = rate;
    err[0] = 0;
    if (kind == SYNTH_MT32EMU) {
#ifndef CORE_MT32
        snprintf(err, (size_t)errlen, "MT-32 emulation not built in (CORE_SOUND mt32)"); free(s); return NULL;
#else
        mt32emu_report_handler_i rh = {0};
        s->mt = mt32emu_create_context(rh, NULL);
        int ok = 1;
        /* a matching pair: CM-32L (= LAPC-I, what most games were written for) or MT-32 */
        RomSet r;
        if (!find_set(ROMS_MT32, arg, mt32_model_pref == 1 ? "mt32" : "cm32l", &r)) { snprintf(err, (size_t)errlen, "MT-32 ROMs not found in %s", arg); ok = 0; }
        else if (mt32emu_add_rom_file(s->mt, r.ctrl) != MT32EMU_RC_ADDED_CONTROL_ROM || mt32emu_add_rom_file(s->mt, r.pcm) != MT32EMU_RC_ADDED_PCM_ROM) { snprintf(err, (size_t)errlen, "MT-32 ROMs in %s could not be loaded", r.dir); ok = 0; }
        if (ok) {
            mt32emu_set_stereo_output_samplerate(s->mt, rate);
            mt32emu_set_samplerate_conversion_quality(s->mt, MT32EMU_SRCQ_GOOD);
            if (mt32emu_open_synth(s->mt) != MT32EMU_RC_OK) { snprintf(err, (size_t)errlen, "MT-32 emulation could not start"); ok = 0; }
        }
        if (!ok) { mt32emu_free_context(s->mt); free(s); return NULL; }
        mt32emu_rom_info ri; mt32emu_get_rom_info(s->mt, &ri);
        const char *rd = ri.control_rom_description ? ri.control_rom_description : "MT-32";
        snprintf(s->name, sizeof s->name, "%s emulation (Munt, %s)", ri.control_rom_id && strstr(ri.control_rom_id, "cm32l") ? "CM-32L" : "MT-32", rd);
        return s;
#endif
    }
    if (kind == SYNTH_SC55) {
#ifndef CORE_SC55
        snprintf(err, (size_t)errlen, "Sound Canvas emulation not built in (CORE_SOUND sc55)"); free(s); return NULL;
#else
        static int sc55_in_use;
        if (sc55_in_use) { snprintf(err, (size_t)errlen, "Sound Canvas emulation already in use"); free(s); return NULL; }
        RomSet r;
        if (!find_set(ROMS_SC55, arg, sc55_model_pref, &r)) { snprintf(err, (size_t)errlen, "Sound Canvas ROMs not found in %s", arg); free(s); return NULL; }
        const char *wave[3] = {r.wave[0], r.wave[1], r.wave[2]};
        s->src_rate = sc55_open_files(r.rom1, r.rom2, wave, r.smrom, r.mk1, err, errlen);
        if (!s->src_rate) { free(s); return NULL; }
        sc55_in_use = 1;
        {   /* kernel in input samples: cut-off just below the output's Nyquist */
            double hz = s->src_rate / 4.0 - 1000; if (hz > 0.46 * rate - 1000) hz = 0.46 * rate - 1000;
            double fc = hz / s->src_rate;   /* cycles per input sample */
            int half = 64; s->taps = 2 * half; s->phases = 256;
            s->sinc = malloc(sizeof(float) * (size_t)s->taps * (size_t)(s->phases + 1));
            for (int ph = 0; ph <= s->phases; ph++) {
                double frac = (double)ph / s->phases, sum = 0;
                float *row = s->sinc + ph * s->taps;
                for (int k = 0; k < s->taps; k++) {
                    double x = (k - (half - 1)) - frac;          /* distance of tap k from the output point */
                    double w = x / half; w = fabs(w) >= 1 ? 0 : 0.42 + 0.5 * cos(M_PI * w) + 0.08 * cos(2 * M_PI * w);   /* Blackman */
                    double v = (x == 0 ? 2 * fc : sin(2 * M_PI * fc * x) / (M_PI * x)) * w;
                    row[k] = (float)v; sum += v;
                }
                for (int k = 0; k < s->taps; k++) row[k] = (float)(row[k] / sum);
            }
            s->lpf_a = sc55_filter_hz > 0 ? 1.0 - exp(-2 * M_PI * sc55_filter_hz / rate) : 1.0;
            s->dc_r = 1.0 - 2 * M_PI * 5.0 / rate;     /* high-pass at 5 Hz */
        }
        snprintf(s->name, sizeof s->name, "Sound Canvas emulation (Nuked-SC55, %s)", r.name);
        return s;
#endif
    }
#ifdef _WIN32
    if (kind == SYNTH_PORT) {
        UINT n = midiOutGetNumDevs(), id = (UINT)-1;
        for (UINT i = 0; i < n; i++) {
            MIDIOUTCAPSA caps;
            if (midiOutGetDevCapsA(i, &caps, sizeof caps) == MMSYSERR_NOERROR && contains_ci(caps.szPname, arg)) {
                id = i; snprintf(s->name, sizeof s->name, "MIDI port \"%s\"", caps.szPname); break;
            }
        }
        if (id == (UINT)-1) { snprintf(err, (size_t)errlen, "MIDI port \"%s\" not found", arg); free(s); return NULL; }
        if (midiOutOpen(&s->out, id, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) { snprintf(err, (size_t)errlen, "MIDI port \"%s\" could not be opened (in use?)", arg); free(s); return NULL; }
        s->rev0 = rev0; s->sysex_delay_ms = 40;
        s->q = calloc(QUEUE, sizeof(Event));
        InitializeCriticalSection(&s->lock);
        s->wall_ref = wall_ms(); s->emu_ref = 0;
        s->thread = CreateThread(NULL, 0, port_thread, s, 0, NULL);
        return s;
    }
#else
    (void)contains_ci; (void)rev0;
    (void)mt32_model_pref;
    if (kind == SYNTH_PORT) { snprintf(err, (size_t)errlen, "MIDI ports are only available on Windows"); free(s); return NULL; }
#endif
    snprintf(err, (size_t)errlen, "no synthesizer");
    free(s);
    return NULL;
}

void synth_msg(Synth *s, const uint8_t *msg, int len, double t_us) {
    if (!s || len <= 0) return;
    switch (s->kind) {
#ifdef CORE_MT32
    case SYNTH_MT32EMU:
        if (msg[0] == 0xF0) mt32emu_play_sysex(s->mt, msg, (mt32emu_bit32u)len);
        else mt32emu_play_msg(s->mt, (mt32emu_bit32u)(msg[0] | (len > 1 ? msg[1] << 8 : 0) | (len > 2 ? msg[2] << 16 : 0)));
        break;
#endif
#ifdef CORE_SC55
    case SYNTH_SC55:
        sc55_midi(msg, len);
        break;
#endif
    case SYNTH_GAME:
        if (s->game.msg) s->game.msg(s->game_ctx, msg, len, t_us);
        break;
#ifdef _WIN32
    case SYNTH_PORT: {
        if (len > 512) return;
        EnterCriticalSection(&s->lock);
        int nt = (s->q_tail + 1) % QUEUE;
        if (nt != s->q_head) {
            Event *e = &s->q[s->q_tail];
            e->t = t_us; e->len = len; memcpy(e->data, msg, (size_t)len);
            s->q_tail = nt;
        }
        LeaveCriticalSection(&s->lock);
        break;
    }
#endif
    default: (void)t_us; break;
    }
}

void synth_render(Synth *s, int32_t *mix, int n, int vol) {
    if (!s || n <= 0) return;
    if (s->kind == SYNTH_GAME) { if (s->game.render) s->game.render(s->game_ctx, mix, n, vol); return; }
#ifdef CORE_MT32
    static short buf[8192 * 2];
    if (s->kind == SYNTH_MT32EMU) {
        while (n > 0) {
            int k = n > 8192 ? 8192 : n;
            mt32emu_render_bit16s(s->mt, buf, (mt32emu_bit32u)k);
            for (int i = 0; i < k * 2; i++) mix[i] += buf[i] * vol / 100;
            mix += k * 2; n -= k;
        }
        return;
    }
#endif
#ifdef CORE_SC55
    if (s->kind == SYNTH_SC55) {
        double step = (double)s->src_rate / s->rate;
        int T = s->taps, half = T / 2;
        for (int i = 0; i < n; i++) {
            s->src_pos += step;
            while (s->src_pos >= 1.0) {      /* one more input frame */
                short f[2];
                s->src_pos -= 1.0;
                sc55_render(f, 1);
                if (!s->sc55_started) {   /* the filters start where the output is: no thump */
                    s->sc55_started = 1;
                    for (int c = 0; c < 2; c++) {
                        for (int k = 0; k < T; k++) s->hist[c][k] = f[c];
                        s->lpf_y[c] = s->dc_x[c] = f[c]; s->dc_y[c] = 0;
                    }
                    s->hist_n = T;
                }
                if (s->hist_n == 512) { for (int c = 0; c < 2; c++) memmove(s->hist[c], s->hist[c] + 512 - T, sizeof(float) * (size_t)T); s->hist_n = T; }
                s->hist[0][s->hist_n] = f[0]; s->hist[1][s->hist_n] = f[1]; s->hist_n++;
            }
            /* output point: src_pos input samples after the frame 'half' from the end */
            int ph = (int)(s->src_pos * s->phases + 0.5);
            const float *row = s->sinc + ph * T;
            int base = s->hist_n - T;
            double acc[2] = {0, 0};
            if (base >= 0)
                for (int k = 0; k < T; k++) { acc[0] += row[k] * s->hist[0][base + k]; acc[1] += row[k] * s->hist[1][base + k]; }
            (void)half;
            for (int c = 0; c < 2; c++) {
                s->lpf_y[c] += s->lpf_a * (acc[c] - s->lpf_y[c]);
                double v = s->lpf_y[c] - s->dc_x[c] + s->dc_r * s->dc_y[c];
                s->dc_x[c] = s->lpf_y[c]; s->dc_y[c] = v;
                mix[i * 2 + c] += (int32_t)lrint(v * vol / 100);
            }
        }
    }
#endif
}

void synth_sync_clock(Synth *s, double t_us) {
#ifdef _WIN32
    if (s && s->kind == SYNTH_PORT) {
        EnterCriticalSection(&s->lock);
        s->emu_ref = t_us; s->wall_ref = wall_ms();
        LeaveCriticalSection(&s->lock);
    }
#else
    (void)s; (void)t_us;
#endif
}

void synth_silence(Synth *s, double t_us) {
    if (!s) return;
    for (int ch = 0; ch < 16; ch++) {
        uint8_t m1[3] = {(uint8_t)(0xB0 | ch), 123, 0}, m2[3] = {(uint8_t)(0xB0 | ch), 120, 0};
        synth_msg(s, m1, 3, t_us); synth_msg(s, m2, 3, t_us);
    }
}

void synth_close(Synth *s) {
    if (!s) return;
#ifdef CORE_MT32
    if (s->kind == SYNTH_MT32EMU) { mt32emu_close_synth(s->mt); mt32emu_free_context(s->mt); }
#endif
    if (s->kind == SYNTH_GAME && s->game.close) s->game.close(s->game_ctx);
    free(s->sinc);
#ifdef _WIN32
    if (s->kind == SYNTH_PORT) {
        for (int i = 0; i < 300 && s->q_head != s->q_tail; i++) Sleep(1);   /* let the last messages go out */
        s->quit = 1;
        WaitForSingleObject(s->thread, 1000);
        midiOutReset(s->out);
        midiOutClose(s->out);
        DeleteCriticalSection(&s->lock);
        free(s->q);
    }
#endif
    free(s);
}

