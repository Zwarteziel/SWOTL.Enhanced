/* ZWZ.DOS.Enhanced.Core - one thread beside that of the emulation, for work a
 * game profile can do ahead (drawing the next picture). GPL-3.0-or-later. */
#ifndef CORE_WORKER_H
#define CORE_WORKER_H
typedef struct Worker Worker;
/* fn(ctx) is run on the thread each time worker_start is called; NULL when no
 * thread could be made */
Worker *worker_create(void (*fn)(void *ctx), void *ctx);
void worker_destroy(Worker *w);
/* waits for the work under way, if any, then begins anew */
void worker_start(Worker *w);
/* waits until the work is done; NULL is allowed */
void worker_wait(Worker *w);
/* the same for at most ms milliseconds (0: only look); returns 1 when done */
int worker_done(Worker *w, int ms);
#endif
