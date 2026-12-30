/* ZWZ.DOS.Enhanced.Core - see worker.h. GPL-3.0-or-later. */
#include "worker.h"
#include <stdlib.h>
#ifdef _WIN32
#ifdef _WIN32_WINNT
#undef _WIN32_WINNT
#endif
#define _WIN32_WINNT 0x0601
#include <windows.h>
typedef SRWLOCK Lock; typedef CONDITION_VARIABLE Cond;
#define LOCK(w) AcquireSRWLockExclusive(&(w)->lock)
#define UNLOCK(w) ReleaseSRWLockExclusive(&(w)->lock)
#define WAIT(w) SleepConditionVariableSRW(&(w)->cond, &(w)->lock, INFINITE, 0)
#define WAKE(w) WakeAllConditionVariable(&(w)->cond)
#else
#include <pthread.h>
#include <time.h>
typedef pthread_mutex_t Lock; typedef pthread_cond_t Cond;
#define LOCK(w) pthread_mutex_lock(&(w)->lock)
#define UNLOCK(w) pthread_mutex_unlock(&(w)->lock)
#define WAIT(w) pthread_cond_wait(&(w)->cond, &(w)->lock)
#define WAKE(w) pthread_cond_broadcast(&(w)->cond)
#endif

struct Worker {
    void (*fn)(void *); void *ctx;
    Lock lock; Cond cond;
    int busy, quit;          /* under lock */
#ifdef _WIN32
    HANDLE thread;
#else
    pthread_t thread;
#endif
};

#ifdef _WIN32
static DWORD WINAPI run(LPVOID p) {
#else
static void *run(void *p) {
#endif
    Worker *w = p;
    LOCK(w);
    for (;;) {
        while (!w->busy && !w->quit) WAIT(w);
        if (w->quit) break;
        UNLOCK(w);
        w->fn(w->ctx);
        LOCK(w);
        w->busy = 0;
        WAKE(w);
    }
    UNLOCK(w);
    return 0;
}

Worker *worker_create(void (*fn)(void *), void *ctx) {
    Worker *w = calloc(1, sizeof *w);
    if (!w) return NULL;
    w->fn = fn; w->ctx = ctx;
#ifdef _WIN32
    InitializeSRWLock(&w->lock); InitializeConditionVariable(&w->cond);
    w->thread = CreateThread(NULL, 0, run, w, 0, NULL);
    if (!w->thread) { free(w); return NULL; }
    SetThreadPriority(w->thread, THREAD_PRIORITY_ABOVE_NORMAL);   /* the emulation waits for it */
#else
    pthread_mutex_init(&w->lock, NULL); pthread_cond_init(&w->cond, NULL);
    if (pthread_create(&w->thread, NULL, run, w)) { free(w); return NULL; }
#endif
    return w;
}

void worker_wait(Worker *w) {
    if (!w) return;
    LOCK(w);
    while (w->busy) WAIT(w);
    UNLOCK(w);
}

int worker_done(Worker *w, int ms) {
    if (!w) return 1;
    LOCK(w);
#ifdef _WIN32
    if (w->busy && ms > 0) {
        ULONGLONG end = GetTickCount64() + (ULONGLONG)ms;
        while (w->busy && GetTickCount64() <= end) if (!SleepConditionVariableSRW(&w->cond, &w->lock, (DWORD)ms, 0)) break;
    }
#else
    if (w->busy && ms > 0) {
        struct timespec t; clock_gettime(CLOCK_REALTIME, &t);
        t.tv_nsec += ms * 1000000L; t.tv_sec += t.tv_nsec / 1000000000L; t.tv_nsec %= 1000000000L;
        while (w->busy) if (pthread_cond_timedwait(&w->cond, &w->lock, &t)) break;
    }
#endif
    int done = !w->busy;
    UNLOCK(w);
    return done;
}

void worker_start(Worker *w) {
    if (!w) return;
    LOCK(w);
    while (w->busy) WAIT(w);
    w->busy = 1;
    WAKE(w);
    UNLOCK(w);
}

void worker_destroy(Worker *w) {
    if (!w) return;
    LOCK(w);
    while (w->busy) WAIT(w);
    w->quit = 1;
    WAKE(w);
    UNLOCK(w);
#ifdef _WIN32
    WaitForSingleObject(w->thread, INFINITE); CloseHandle(w->thread);
#else
    pthread_join(w->thread, NULL); pthread_mutex_destroy(&w->lock); pthread_cond_destroy(&w->cond);
#endif
    free(w);
}
