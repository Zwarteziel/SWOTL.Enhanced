/* SWOTL Enhanced - the high-resolution 3D view (hires.c) once more, compiled
 * for processors with SSE4.1 (nearly all since 2008): it rounds many numbers,
 * for which these have an instruction. The picture is the same, a new frame
 * takes a quarter less time. game.c chooses. GPL-3.0-or-later. */
#pragma GCC optimize("O3")
#pragma GCC target("sse4.1")
#define hires_create hires_create_sse41
#define hires_destroy hires_destroy_sse41
#define hires_scan hires_scan_sse41
#define hires_detach hires_detach_sse41
#define hires_present hires_present_sse41
#define hires_present_done hires_present_done_sse41
#define hires_breakpoint hires_breakpoint_sse41
#define hires_compose hires_compose_sse41
#define hires_debug hires_debug_sse41
#define hires_state hires_state_sse41
#include "hires.c"
