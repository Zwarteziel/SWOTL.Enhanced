/* Lucasfilm WW2 Air Combat core - settings from the ini file. GPL-3.0-or-later. */
#ifndef LWAC_CONFIG_H
#define LWAC_CONFIG_H

#define STK_BUTTONS 12

typedef struct Config {
    char gamedir[1024];
    char args[128];
    double mips;
    double frame_rate;   /* frames per second in the 3D view, 0 = as fast as the CPU allows */
    int frame_pacing;    /* 1 = frame_rate fitted to the monitor (a rate that divides its refresh rate);
                          * 2 = (fps_by_clock) frame_rate kept, only fitted to the game's timer */
    int fullscreen;
    int width, height;
    int scale_mode;      /* 0 nearest, 1 linear, 2 sharp (integer prescale + linear) */
    int aspect;          /* 1 = 4:3 correction */
    int integer_only;    /* integer scaling only */
    int sound;           /* 0 off, 1 AdLib, 2 Sound Blaster (where the game has it), 3 PC speaker */
    int speaker;         /* 0 = PC speaker sounds as a speaker, 1 = played on the AdLib, 2 = Tandy sound chip as well */
    int joystick;        /* -1 auto, 0 off, 1 on */
    int detail;          /* ground detail, range per game */
    int advanced;        /* SWOTL: advanced flight controls */
    int graphics;        /* 0 = VGA/MCGA, 1 = EGA (games that offer both) */
    int volume;          /* 0..100 */
    float deadzone;
    int kb_flight;       /* 1 = arrow keys drive a smooth virtual stick, 0 = classic keys */
    float kb_ramp, kb_return; /* seconds to full deflection / back to centre */
    float stick_curve;   /* 1 = linear (like the original joystick), higher = calmer centre */
    float stick_range;   /* deflection at full stick, 0.3..1 */
    float mouse_speed;
    float pointer_speed; /* PAD_ACTION: speed of the pointer on the right stick */
    int white_point;     /* kelvin of white with the CRT shader, 0 = as the monitor */
    double key_rate, key_delay;
    int show_fps;
    int shader;          /* SHADER_* (crt_gl.h) */
    int monitor;         /* -1 auto (as the game), 0 VGA monitor, 1 EGA monitor */
    int renderer_sdl;    /* 1 = SDL renderer (no shaders) */
    int sky_bands;       /* GameInfo.post_render on (e.g. bands of colour in the sky) */
    int ground_dots;     /* ground dots (GameInfo.dots_help), 0 = off (default) */
    int ground_dots_randomize; /* 0 = a neat grid (default), 1 = scattered around it */
    int ground_dots_spacing; /* feet between them (GameInfo.dots_spacing) */
    int ground_dots_sea; /* 1 = on water too (default), 0 = only on land */
    int hires;           /* experimental high-resolution 3D view: 0 off, 2..4 = factor */
    char pad[32][32];    /* gamepad button mapping strings, by SDL_GamepadButton */
    char pad_lt[32], pad_rt[32];
    char pad_layer[32][32]; /* buttons while a 'layer' button is held ([gamepad_layer]) */
    int rstick_views;
    int diag_keys;       /* Ctrl+F2, Ctrl+F3 and Ctrl+F5 (for testing) */
    /* flight stick: any joystick that is not a gamepad */
    char stk[STK_BUTTONS][32]; /* button1..button12 */
    int stk_ax_x, stk_ax_y, stk_ax_thr, stk_ax_rud; /* axis numbers, -1 = not used */
    int stk_thr_invert, stk_hat_views;
    float stk_deadzone;
    char stk_device[64]; /* part of the name of the stick to use; empty = first one, "none" = off */
} Config;

#endif
