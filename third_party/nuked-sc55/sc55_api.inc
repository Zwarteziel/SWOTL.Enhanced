/* ---- ZWZ.DOS.Enhanced.Core (from BloodNet Enhanced): library interface to the Nuked-SC55 core ----
 * Appended to mcu.cpp (needs its static state). Loads a ROM set from its
 * files (found by their content: sound/roms.c), takes MIDI bytes and renders
 * stereo samples at the chip's own rate. */
static short *sc55_out;
static int sc55_out_left, sc55_out_n;
static short sc55_carry[64]; static int sc55_carry_n;

static void sc55_sink(int l, int r)
{
    if (sc55_out_left > 0) {
        sc55_out[sc55_out_n * 2] = (short)l; sc55_out[sc55_out_n * 2 + 1] = (short)r;
        sc55_out_n++; sc55_out_left--;
    } else if (sc55_carry_n < 32) {
        sc55_carry[sc55_carry_n * 2] = (short)l; sc55_carry[sc55_carry_n * 2 + 1] = (short)r;
        sc55_carry_n++;
    }
}

static int sc55_read(const std::string &path, uint8_t *dst, size_t want, size_t *got)
{
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) return 0;
    size_t n = fread(dst, 1, want, f);
    fclose(f);
    if (got) *got = n;
    return got ? n > 0 : n == want;
}

extern "C" int sc55_render(short *out, int frames);
/* a ROM set by its files (sound/roms.c finds them by their content):
 * mk1 = SC-55 (rom1, rom2, three wave ROMs), else SC-55mk2 (rom1, rom2, two
 * wave ROMs and the sub-CPU's ROM) */
extern "C" int sc55_open_files(const char *f_rom1, const char *f_rom2, const char *const *f_wave, const char *f_smrom, int mk1, char *err, int errlen)
{
    memset(&mcu, 0, sizeof(mcu_t));
    mcu_mk1 = mk1; mcu_cm300 = 0; mcu_st = 0; mcu_jv880 = 0; mcu_scb55 = 0; mcu_sc155 = 0;
    romset = mk1 ? ROM_SET_MK1 : ROM_SET_MK2;
    size_t got = 0;
    if (!sc55_read(f_rom1, rom1, ROM1_SIZE, NULL)) { snprintf(err, errlen, "%s cannot be read", f_rom1); return 0; }
    if (!sc55_read(f_rom2, rom2, ROM2_SIZE, &got) || (got != ROM2_SIZE && got != ROM2_SIZE / 2)) { snprintf(err, errlen, "%s cannot be read", f_rom2); return 0; }
    rom2_mask = (int)got - 1;
    if (mk1) {
        uint8_t *dst[3] = {waverom1, waverom2, waverom3};
        for (int i = 0; i < 3; i++) {
            if (!sc55_read(f_wave[i], tempbuf, 0x100000, NULL)) { snprintf(err, errlen, "%s cannot be read", f_wave[i]); return 0; }
            unscramble(tempbuf, dst[i], 0x100000);
        }
    } else {
        if (!sc55_read(f_wave[0], tempbuf, 0x200000, NULL)) { snprintf(err, errlen, "%s cannot be read", f_wave[0]); return 0; }
        unscramble(tempbuf, waverom1, 0x200000);
        if (!sc55_read(f_wave[1], tempbuf, 0x100000, NULL)) { snprintf(err, errlen, "%s cannot be read", f_wave[1]); return 0; }
        unscramble(tempbuf, waverom2, 0x100000);
        if (!sc55_read(f_smrom, sm_rom, ROMSM_SIZE, NULL)) { snprintf(err, errlen, "%s cannot be read", f_smrom); return 0; }
    }
    LCD_Init();
    MCU_Init();
    MCU_PatchROM();
    MCU_Reset();
    SM_Reset();
    PCM_Reset();
    sc55_carry_n = 0;
    {   /* the firmware boots for about two seconds (emulated) before it reads
         * MIDI; a real unit is switched on long before the game starts, so the
         * boot runs now, without sound, and the game's first notes are not
         * late (it takes a few hundredths of a second) */
        int rate = mk1 ? 64000 : 66207;
        static short scratch[2 * 640];
        for (int n = 0; n < rate * 5 && !(dev_register[DEV_SCR] & 16); n += 640) sc55_render(scratch, 640);
        sc55_carry_n = 0;
    }
    return mk1 ? 64000 : 66207;
}

extern "C" void sc55_midi(const unsigned char *b, int n)
{
    for (int i = 0; i < n; i++) MCU_PostUART(b[i]);
}

extern "C" int sc55_render(short *out, int frames)
{
    int n = 0;
    while (sc55_carry_n && n < frames) {
        out[n * 2] = sc55_carry[0]; out[n * 2 + 1] = sc55_carry[1];
        memmove(sc55_carry, sc55_carry + 2, (size_t)(sc55_carry_n - 1) * 2 * sizeof(short));
        sc55_carry_n--; n++;
    }
    sc55_out = out + n * 2; sc55_out_left = frames - n; sc55_out_n = 0;
    while (sc55_out_left > 0) sc55_step();
    return frames;
}
