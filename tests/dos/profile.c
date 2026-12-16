/* Game profile for the DOS test: no game code, only the DOS set-up the
 * test needs (EMS, a CD image as D:, an overlay folder over C:).
 * GPL-3.0-or-later. */
#include "game.h"
#include "machine.h"
#include <stdlib.h>
static void dos_setup(Machine *m) {
    if (getenv("DOSTEST_EMS")) machine_enable_ems(m);
    if (getenv("DOSTEST_ISO")) machine_mount_cd(m, getenv("DOSTEST_ISO"), 3);
    if (getenv("DOSTEST_OVERLAY")) machine_set_overlay(m, getenv("DOSTEST_OVERLAY"));
}
const GameInfo GAME = {
    .name = "DOS test", .short_name = "dostest",
    .exe = {"DOSTEST.COM", NULL},
    .dos_setup = dos_setup,
    .mcb_first = 0x00C0, .env_paras = -1,
#ifdef DOSTEST_8086
    .cpu_model = CPU_8086,
#endif
};
