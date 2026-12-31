/* Lucasfilm WW2 Air Combat core - emulated PC: memory, BIOS/DOS services, timer, keyboard,
 * VGA, AdLib/OPL2, joystick and mouse. GPL-3.0-or-later. */
#ifndef LWAC_MACHINE_H
#define LWAC_MACHINE_H
#include <stdint.h>
#include <stdio.h>
#include "cpu.h"
#include "../third_party/opl3.h"
#include "iso9660.h"
#include "../sound/midi.h"

#define MAX_FILES 40
#define MAX_PROCS 8            /* programs started with EXEC, nested */
#define EMS_PAGES 512          /* 8 MB of expanded memory (when switched on) */
#define EMS_HANDLES 64
#define EMS_FRAME 0xE000       /* page frame segment */

/* an open DOS file: on the host, on the CD image or a character device */
typedef struct {
    int used, iso_entry;      /* iso_entry >= 0: a file on the CD */
    FILE *f;
    uint32_t pos;             /* position for CD files */
    uint16_t owner;           /* PSP of the program that opened it */
    int refs;
    int device;               /* 1 = character device (EMMXXXX0, NUL, CON, MSCD001) */
    int cow;                  /* opened for writing but read from the game folder: copied to the overlay on the first write */
    char name[160];           /* canonical, e.g. "C:\\SAVE\\GAME1.DAT" */
    char dosname[160];        /* the name as the program gave it (for GAME.file_event) */
    uint32_t nread, nwritten; /* bytes, for FILE_CLOSED */
} DosFile;

/* a program that started another with EXEC */
typedef struct {
    uint16_t psp;
    uint16_t ret_ss, ret_sp;  /* its stack inside the EXEC call */
    uint16_t regs[8], ds, es; /* its registers, restored when the child ends (as DOS 5 does) */
} Proc;
#define AUDIO_RING 32768


typedef struct Machine {
    CPU cpu;
    uint8_t *mem;
    char gamedir[1024];
    int log_level;
    FILE *log;

    /* time (virtual, microseconds) */
    double time_us;
    /* the one clock the DOS program sees: real time (seconds since 1970) when
     * the emulated clock started, plus the emulated time; see machine_clock */
    double clock_base;
    double ips;              /* instructions per microsecond */
    /* Frame pacing (machine_set_frame_rate): in the 3D view the CPU runs
     * pace_boost times faster and waits after each frame until the next is
     * due, so the frame rate (= game speed in these games) stays constant */
    double pace_fps, pace_boost, ips_run, pace_next_us, pace_until;
    /* the work of the last frames in the 3D view: emulated time from the end
     * of the wait for one frame to the next frame (machine_pace_work) */
    double pace_free_us, pace_work[64]; int pace_nwork;
    /* frames locked to the timer (machine_set_tick_lock): the timer (PIT
     * channel 0) runs tick_scale times its rate, and each paced frame comes
     * exactly pace_ticks ticks after the last; 0 = off */
    double tick_scale; int pace_ticks;
    int pace_stall; uint32_t pace_lin; uint16_t pace_sp;
    uint64_t pace_waits, pace_late;
    /* frames put on the screen at even refreshes (machine_set_show_lock):
     * the refresh now emulated, that of the last picture and of when it was
     * ready, and how many frames in a row were ready early */
    double show_step_us, show_t0, show_held; int show_n, show_wait, show_ahead;
    uint64_t show_slot, show_last, show_ready; int show_early, show_count;
    uint32_t show_gaps[8], ready_gaps[8];   /* refreshes between two frames: as shown, and as ready (tests) */
    int post_fx;             /* GAME.post_render on */
    int ground_dots;         /* ground dots on (GAME.dots_help, pc/dots.h) */
    int dots_random;         /* ... scattered around the grid, else in a neat grid (ini ground_dots_randomize=1) */
    int dots_spacing;        /* ... this many feet apart (ini ground_dots_spacing, only if GAME.dots_spacing; 0 = the profile's own) */
    int dots_no_sea;         /* ... not on water (ini ground_dots_sea=0; the profile knows what is water) */
    uint16_t present_ds;     /* DS at the last call of the frame-present routine (the game's data) */
    double slice_t0;         /* time at start of the current CPU slice */
    uint64_t slice_ic0;
    int in_slice;
    double slice_deadline;

    /* PIC */
    uint8_t pic_imr, pic_irr, pic_isr, pic_icw_step;

    /* PIT */
    uint16_t pit_reload[3];
    uint8_t pit_mode[3], pit_rw[3], pit_wstate[3], pit_rstate[3];
    uint16_t pit_latch[3]; int pit_latched[3];
    double pit_start_us[3];
    double next_irq0_us;
    uint8_t port61;

    /* keyboard */
    uint8_t kbq[256]; int kbq_head, kbq_tail;
    uint8_t kb_data;
    double kb_next_us;

    /* VGA */
    int vmode;
    uint8_t dac[256][3];
    uint8_t dac_widx, dac_ridx, dac_wcomp, dac_rcomp, dac_mask, dac_state;
    uint8_t seq_idx, seq[8];
    uint8_t gc_idx, gc[16];
    uint8_t crtc_idx, crtc[32];
    uint8_t attr_idx, attr[32]; int attr_flip;
    uint8_t misc;
    uint8_t latch[4];
    uint8_t *vram;           /* 4 planes x 64K, used when unchained */
    int planar;
    int frame_count;
    uint32_t palette_rgba[256];

    /* mouse */
    int mouse_present;
    int mouse_x, mouse_y, mouse_buttons, mouse_shown;
    /* mouse_click_once: a press is shown to the game until it has acted on
     * it (for games whose menus act on every frame a button is down);
     * mouse_keep_on_reset: a driver reset does not centre the pointer (for
     * games that reset the driver after every menu choice). Both 0 = as a
     * real driver. */
    int mouse_click_once, mouse_keep_on_reset, mouse_reset_done;
    /* key_once: keys (scancode, 0x100 + code for an extended key; 0 =
     * unused) that act once per press, for games that act on every frame in
     * which a key is down (Blade Warrior's menus and Enter): the game sees
     * the key down until the first frame after it got it, however long it
     * is held, and no key repeat. The list may change at any time (e.g. per
 * screen): a key pressed before it was on the list is released as usual.
 * key_once_delay_us: how long after the
     * start of that frame's retrace the release comes (default 8 ms). */
    int key_once[4];
    double key_once_delay_us;
    int ko_code, ko_state, ko_held; uint64_t ko_rc; double ko_release_at;
    int mouse_phys;            /* buttons really held */
    int mouse_shown_btn;       /* buttons the game may see (mouse_click_once) */
    int mouse_seen[3];
    uint64_t mouse_seen_ic[3], mouse_seen_frame[3], mouse_seen_dos[3];
    uint64_t dos_calls;        /* INT 21h calls other than the time and date */
    uint8_t cga_mode, cga_color; /* CGA mode and colour select registers (3D8h, 3D9h) */
    int mouse_minx, mouse_maxx, mouse_miny, mouse_maxy;
    int mouse_press_cnt[3], mouse_rel_cnt[3];
    int mouse_press_x[3], mouse_press_y[3], mouse_rel_x[3], mouse_rel_y[3];
    int mouse_mickey_x, mouse_mickey_y;
    double mouse_last_poll_us;   /* when the game last asked for the mouse */
    /* GameInfo.mouse_screen: the motion counters follow the position on the
     * 320x200 screen (mouse_gx/gy, mouse_gfx/gfy as fractions of pixels) */
    int mouse_screen, mouse_gx, mouse_gy, mouse_gmax_x, mouse_gmax_y, mouse_resync;
    double mouse_gfx, mouse_gfy;

    /* joystick (axes in -1..1) */
    float joy_axis[4];
    uint8_t joy_buttons;     /* bit set = pressed */
    double joy_trigger_us;
    uint64_t joy_reads, joy_triggers, joy_reads_at_trigger;
    /* Menus driven by the joystick (GameInfo.menu_joystick): a deflection
     * is shown to the game as short taps with key-like repeat, see port 201h */
    int joy_menu_taps;
    int jm_dir[2], jm_left;
    double jm_next_us;
    float jm_axis[2];
    /* automatic answer to the game's start-up joystick calibration */
    int joy_autocal, joy_cal_step;
    double joy_cal_t; uint64_t joy_cal_trig;
    float joy_cal_x, joy_cal_y; int joy_cal_btn;

    /* OPL2 (OPL3 with its second register bank at 38Ah/38Bh: machine_enable_opl3) */
    opl3_chip opl;
    uint8_t opl_index;
    int opl3_on; uint8_t opl_index2;
    uint8_t opl_timer1, opl_timer2, opl_ctrl;
    double opl_t1_start, opl_t2_start;
    int16_t audio_ring[AUDIO_RING * 2];
    uint32_t audio_wpos, audio_rpos;
    double audio_rate;
    double audio_gen_pos;    /* samples generated (fractional bookkeeping) */
    double tick_next;        /* audio_gen_pos of the next GameInfo.audio_tick */
    int in_tick;             /* inside audio_tick: OPL writes need no sync */
    /* MPU-401 at 330h (machine_enable_mpu): UART mode, and the "want to
     * send data" of intelligent mode that some AIL drivers use. The MIDI
     * goes to synth (machine_set_synth), rendered in step with the
     * emulation, at music_volume percent. */
    /* the monitor's picture (GAME.scan_display): the last whole one, the
     * one being scanned, the page it shows */
    uint32_t *disp, *disp_work; int disp_w, disp_h, disp_ok;
    uint32_t disp_start; double disp_next_us; int disp_band;
    int mpu_on, mpu_uart, mpu_wsd, mpu_param;
    uint8_t mpu_out[16]; int mpu_out_n;
    uint8_t midi_msg[520]; int midi_len, midi_need, midi_sysex; uint8_t midi_status;
    uint64_t midi_count;
    Synth *synth;
    int music_volume;
    /* the DMA controller (channels 0-3) and a Sound Blaster Pro (DSP 3.02,
     * 8-bit DMA) at sb_base (machine_enable_sb) */
    uint16_t dma_addr[4], dma_count[4], dma_base_addr[4], dma_base_count[4];
    uint8_t dma_page[4], dma_mode[4], dma_mask, dma_ff;
    int sb_on; uint16_t sb_base; int sb_irq, sb_dma;
    int sb_reset_state, sb_speaker, sb_dma_on, sb_paused, sb_autoinit, sb_stereo, sb_irq_pending;
    uint8_t sb_cmd, sb_args[4], sb_nargs, sb_need, sb_tc, sb_test;
    uint8_t sb_out[64]; int sb_out_r, sb_out_n;
    uint32_t sb_block, sb_left;
    uint8_t sb_mixer[256], sb_mixer_idx;
    double sb_rate, sb_t;
    int16_t *sb_ring; uint32_t sb_wpos, sb_rpos_i; double sb_rpos_f;
    /* PC speaker */
    int spk_on;
    /* Tandy/PCjr sound chip (SN76496 at port C0h), sounded in speaker mode 2 */
    uint16_t sn_tone[3]; uint8_t sn_vol[4], sn_noise, sn_latch;
    int sn_cnt[4], sn_out[4]; uint32_t sn_lfsr; double sn_acc, sn_hx, sn_hy; /* + DC blocker state */
    double spk_phase;        /* phase of the PIT channel 2 square wave, 0..1 */
    int spk_mode;            /* 0 = PC speaker, 1 = speaker tones played on AdLib channel 9 */
    int spk_opl_ready, spk_opl_on, spk_opl_fb, spk_opl_band; /* instrument loaded, key on, block/fnum sent, sound kind (-1 = not known yet, 0/1 = low/high tone, 2 = noise) */
    int spk_opl_tb, spk_opl_wait; /* timbre loaded, first count of a sound seen */
    unsigned spk_opl_count, spk_opl_jumps; /* last count, big pitch jumps among the last 4 changes (bits) */
    int spk_noise;           /* AdLib mode: a noise effect plays on the softened speaker */
    double spk_lp;           /* low-pass filter state of that speaker */
    double run_target_us;    /* where machine_run should have ended (see there) */

    /* DOS. Drive C: is the game folder (gamedir), optionally with an overlay
     * folder on top that takes every write (GOG's cloud_saves); a CD image
     * can be mounted as a drive (machine_mount_cd). */
    DosFile files[MAX_FILES];
    Proc procs[MAX_PROCS]; int nprocs;
    uint16_t child_exit;      /* AX for INT 21h/4Dh */
    uint16_t psp_seg, env_seg;
    uint16_t dta_seg, dta_off;
    char overlay[1024];
    Iso iso; int have_iso;
    int cd_drive;             /* 0 = A ... 3 = D */
    int cur_drive;            /* 2 = C */
    char cwd[26][128];        /* current directory per drive, without the drive or leading '\\', e.g. "" or "FE" */
    uint16_t last_error;
    uint8_t dos_ext_pending;  /* scan code owed after a 0 from INT 21h input */
    double kb_wait_us;        /* the last time the program waited for a typed key (INT 16h/00h, DOS input) */
    int exited, exit_code;
    /* find first/next */
    char find_pattern[260];
    char find_dir[260];       /* canonical, on find_drive */
    int find_drive;
    int find_index;
    uint8_t find_attr;
    /* expanded memory (LIM EMS 4.0), when switched on (machine_enable_ems) */
    int ems_on;
    uint8_t *ems;                     /* EMS_PAGES * 16K */
    int ems_owner[EMS_PAGES];         /* handle owning each page, -1 free */
    int ems_handle_used[EMS_HANDLES];
    int ems_handle_pages[EMS_HANDLES];
    int *ems_handle_map[EMS_HANDLES]; /* logical page -> physical EMS page */
    char ems_handle_name[EMS_HANDLES][8];
    int ems_map[4];                   /* frame page -> EMS page (-1 = none) */
    int ems_saved[EMS_HANDLES][4]; int ems_saved_valid[EMS_HANDLES];
    /* mouse event handler set with INT 33h/0Ch or 14h; called like an
     * interrupt (vector 74h, a ROM stub) */
    uint16_t mouse_cb_mask, mouse_cb_seg, mouse_cb_off;
    int mouse_cb_pending, mouse_cb_busy; uint16_t mouse_cb_cond;

    /* stats */
    uint64_t int_count[256];
    uint64_t lost_ticks, ticks_raised;
    uint64_t stat_3da, stat_dac;
    /* vertical retrace: at retrace_hz (0 = the monitor's 70 Hz). Games that
     * wait for it once per frame then run at that frame rate
     * (GameInfo.frame_by_retrace). With retrace_idle the CPU sleeps through a
     * tight loop that waits for the retrace instead of running every turn. */
    double retrace_hz;
    int retrace_idle;
    /* a speed of its own for a phase of the game (e.g. a start-up at the
     * speed of an old PC), set by the game profile: > 0 = the CPU runs at
     * this many million instructions per second and the retrace comes at the
     * monitor's 70 Hz, whatever ips and retrace_hz say. 0 = off. */
    double phase_ips;
    uint64_t retrace_count;   /* retraces seen by the game */
    int saw_retrace, poll_3da_run;
    uint64_t last_3da_ic;
    double idle_until;
    uint64_t idle_skipped_us;
    double sig_scan_us;      /* last call of GAME.scan */
    uint64_t frames_seen; double last_frame_us;
    uint16_t thr_cs, thr_ds; double thr_scan_us; /* for GAME.throttle: where the game keeps its throttles */

    /* BIOS-style key repeat (typematic) for the most recently pressed key */
    int typ_code;            /* scancode | 0x100 for E0 keys, 0 = none */
    double typ_next_us, typ_rate_hz, typ_delay_us;

    /* experimental high-resolution 3D view (NULL = off) */
    uint8_t su_codes[16]; int su_n, su_i, su_down; double su_next_us; /* start-up keys */
    void *hires;             /* the game's high-resolution view (GAME.view), or NULL */
    int hires_keep;          /* the caller keeps the picture of machine_render_hires between two calls:
                              * only what changed needs to be drawn again */
    int hires_sources;       /* source view of the high-resolution 3D view (Ctrl+F3) */
    int hires_hold;          /* steady strip below the horizon (Ctrl+F2), default on */
} Machine;

Machine *machine_create(const char *gamedir, const char *exe, const char *args);
/* DOS set-up, for GAME.dos_setup (runs before the program is loaded):
 * mount a CD image (.iso, .bin/.gog raw, .cue/.bdn) as drive 'drive' (3 = D:)
 * with MSCDEX; an overlay folder over drive C: that takes every write;
 * expanded memory (EMS 4.0, 8 MB, page frame at E000h). 0 = done. */
int machine_mount_cd(Machine *m, const char *image, int drive);
void machine_set_overlay(Machine *m, const char *dir);
void machine_enable_ems(Machine *m);
/* sound hardware, also for GAME.dos_setup: the OPL3's second bank, an
 * MPU-401 at 330h, a Sound Blaster Pro (e.g. 0x220, IRQ 7, DMA 1) */
void machine_enable_opl3(Machine *m);
void machine_enable_mpu(Machine *m);
void machine_enable_sb(Machine *m, int base, int irq, int dma);
/* where the MIDI of the MPU-401 goes (NULL = nowhere); the machine closes
 * it when replaced or destroyed */
void machine_set_synth(Machine *m, Synth *s);
/* The time of day the DOS program sees, in seconds since 1970: the emulator's
 * clock, started at the real time when the machine was created (or at
 * LWAC_CLOCK, for repeatable tests). It runs at the emulated speed, so
 * everything the game times with it scales with the emulation, and seconds
 * and hundredths always come from the same clock. */
double machine_clock(Machine *m);
void machine_destroy(Machine *m);
/* run for 'us' microseconds of emulated time */
void machine_run(Machine *m, double us);

/* input (XT set-1 scancodes; for extended keys pass 0xE0 prefix as 'ext') */
void machine_key(Machine *m, int scancode, int ext, int down);
/* types the scancodes (0 ends, at most 16) after delay_ms of emulated time,
 * each pressed for 80 ms and 300 ms apart */
void machine_queue_keys(Machine *m, const uint8_t *codes, double delay_ms);
void machine_mouse_move(Machine *m, int dx, int dy);
void machine_mouse_abs(Machine *m, double fx, double fy); /* 0..1 */
void machine_mouse_buttons(Machine *m, int buttons);
int machine_mouse_visible(Machine *m);   /* the buttons as the game sees them */
void machine_joystick(Machine *m, float x, float y, float x2, float y2, int buttons);

/* render the current display into rgba (room for 640 x 480 pixels: text screens
 * are 720 x 400, 640 x 350 or 640 x 200); returns 1 if valid */
int machine_render(Machine *m, uint32_t *rgba, int *w, int *h);
extern int machine_raw_render;   /* tests: the memory as it is now, not the monitor's picture (GAME.scan_display) */
/* pull audio frames (stereo s16); returns frames written */
int machine_audio_pull(Machine *m, int16_t *out, int frames);
/* 0 = PC speaker as on the original PC; 1 = the tones the game sends to the
 * speaker are played with an FM instrument on the last AdLib channel (for
 * games without AdLib support; the game's own AdLib use is not touched,
 * but such games rarely use the speaker at the same time) */
void machine_set_speaker_mode(Machine *m, int mode);

void machine_logf(Machine *m, int level, const char *fmt, ...);
/* 1 while the game is using the mouse (menus, map), 0 in flight */
int machine_mouse_active(Machine *m);
/* number of 3D frames the game has presented so far: calls of the routine
 * at cpu.watch_lin, which GAME.scan sets to the game's frame-present routine */
uint64_t machine_frames(Machine *m);
/* 1 while the 3D view is running (flight or replay): the game presented a
 * 3D frame in the last half second. Always 0 when the game profile does not
 * find a present routine. The games also poll the mouse in flight (mouse
 * flying), so mouse polling cannot tell menus from flight. */
int machine_in_3d(Machine *m);
/* the player's throttle as the game holds it, 0-255 (one key press is 8), or
 * -1 when not in flight or not found */
int machine_throttle(Machine *m);
/* frames per second in the 3D view, 0 = off (the CPU speed sets the pace) */
void machine_set_frame_rate(Machine *m, double fps);
/* the time (us) within which the game drew 95% of its last 64 frames in the
 * 3D view while paced, 0 = not known yet */
double machine_pace_work(Machine *m);
/* another CPU speed (m->ips) in the middle of the game: machine_pace_work goes
 * on with what the last frames would have taken at it */
void machine_set_speed(Machine *m, double ips);
/* lock the paced frames to the game's timer: the timer runs scale times as
 * fast (close to 1), and every frame is exactly ticks timer ticks long;
 * ticks 0 = off (scale 1) */
void machine_set_tick_lock(Machine *m, double scale, int ticks);
/* Put the paced frames on the screen at even refreshes. A frame is shown at
 * the first refresh after the game copied it to the screen, and that moment
 * moves with the work it took: frames that are paced evenly still come 2, 3
 * or 4 refreshes apart. With this the copy waits for the refresh that is
 * refreshes after that of the last frame. A frame that comes too late moves
 * the later ones along; after some seconds of frames ready early they move
 * back. Each machine_run call must be one refresh of step_us (or some whole
 * number of them). refreshes 0 = off. ahead = 1: a frame is shown at the
 * earliest one refresh after it is ready, so that a thread can draw it at a
 * high resolution in the meantime (GameView) */
void machine_set_show_lock(Machine *m, double step_us, int refreshes, int ahead);
/* the rate the game has set for its timer (PIT channel 0), in Hz */
double machine_timer_hz(Machine *m);
/* the vertical retrace at hz (0 = 70 Hz); idle = sleep through retrace waits */
void machine_set_retrace(Machine *m, double hz, int idle);
/* write an OPL register (0x000-0x1FF; 0x100+ = the OPL3's second bank) from
 * game code: the sound so far is made first, so the change starts now */
void machine_opl_write(Machine *m, int reg, uint8_t v);
/* make the sound up to now (so that audio_gen_pos is the present) */
void machine_audio_sync(Machine *m);

/* 1 when the game profile has a high-resolution 3D view (GAME.view) */
int machine_has_hires(void);
/* Experimental high-resolution 3D view: on/off. */
void machine_set_hires(Machine *m, int on);
/* Draws the screen at 320*n x 200*n into out when the 3D view can be redrawn
 * at that resolution; returns 0 otherwise (use machine_render). */
int machine_render_hires(Machine *m, int n, uint32_t *out);
/* Source view: tints every pixel of the high-resolution 3D view by where it
 * comes from (debugging). Not saved. */
void machine_set_hires_sources(Machine *m, int on);
/* "" when working or off, otherwise a short reason */
const char *machine_hires_state(Machine *m);
void machine_hires_debug(Machine *m, FILE *out);
/* 1 when p matches sig, except where any[i] is set (any may be NULL) */
int machine_sig_match(const uint8_t *p, const uint8_t *sig, const uint8_t *any, size_t n);

#endif
