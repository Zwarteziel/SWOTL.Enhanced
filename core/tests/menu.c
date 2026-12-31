/* Test of the settings menu without a window: random keys and clicks, with
 * every value it passes on checked against its item.
 *   cc -g -fsanitize=address,undefined -DMENU_TABLE=kots_menu -Icore -Icore/host -Icore/pc -Isrc -o /tmp/menu core/tests/menu.c core/host/menu.c src/menu.c && /tmp/menu
 * src/menu.c is the table of a game, MENU_TABLE its name.
 * GPL-3.0-or-later. */
#include <stdlib.h>
#include <string.h>
#include "game.h"
extern const MenuItem MENU_TABLE[];
static const GameView view;
const GameInfo GAME = {.name = "A Game With a Long Name Enhanced", .menu = MENU_TABLE, .view = &view, .dots_help = "", .dots_spacing = 100,
    .default_fps = 60, .menu_theme = "custom", .menu_custom = "window=#102030 title=yellow nonsense=1 text"};
static int sets;
static void set(const char *s, const char *k, const char *v) {
    sets++;
    if ((!*v && strcmp(k, "device")) || strchr(v, '|') || strchr(v, '=')) { printf("bad value [%s] %s=%s\n", s, k, v); exit(1); }
    if (!strcmp(s, "menu")) menu_ini_read(k, v);
}
int main(void) {
    static uint32_t px[MENU_W * MENU_H];
    menu_init(set);
    FILE *f = tmpfile();
    fputs("[game]\nvolume=47\nsmooth=1\n[display]\nshader=something-else\nground_dots_spacing=99999\n", f);
    menu_ini_write(f); rewind(f); menu_values(f, 0); rewind(f); menu_values(f, 1); menu_started();
    srand(1);
    for (int i = 0; i < 20000; i++) {
        int r = rand() % 14;
        if (r <= MENU_DEFAULT && r) menu_do(r);
        else menu_mouse(rand() % 800 - 80, rand() % 500 - 50, rand() % 3, rand() % 3 - 1);
        if (i % 7 == 0) menu_back();
        if (i % 11 == 0 && menu_waits()) menu_bind(menu_waits() == MENU_KEY ? "CTRL+F5" : "7");
        if (i % 90 == 0) menu_stick_device(rand() & 1 ? "A Stick With a Name That Is Much Too Long For Its Line" : NULL, rand() % 40, 8, "|A Stick=A Stick");
        if (i % 50 == 0) { menu_pad(rand() & 1); menu_has(rand() & 3); menu_draw(px); }
    }
    printf("menu: %d changes, ok\n", sets);
    return 0;
}
