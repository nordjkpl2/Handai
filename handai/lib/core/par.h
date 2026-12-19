/* hn: thread pool for `parfor`. Copied into a program only when it has a parfor. Plain C and C++ (GCC/clang atomics).
 *
 * hn_par_for(fn, ctx, n) runs fn(ctx, lo, hi) over [0, n) cut in chunks, on the calling thread and the pool.
 * - Workers start at the first parfor big enough (see HN_PAR_WORK), one per core minus one (HN_THREADS=k overrides).
 * - The range is cut into about HN_PAR_CHUNKS (32) chunks per thread; a thread takes the next chunk with one compare-and-swap, so a
 *   body that costs more for some i evens out by itself. Cost per parfor with spinning workers: one release store,
 *   one wake counter, a few CAS. No allocation, no lock on the hot path.
 * - Idle workers spin about 20 us and then sleep; the next parfor wakes them.
 * - A parfor inside a parfor, or one started while another runs on a different thread, runs serially.
 * - The workers are never joined: the process leaves with them.
 * The job state is one 64-bit word (24 bits of job number, 40 of next index), so a thread late to the party can only
 * take a chunk of the job that is open now; `fn`, `ctx`, `n` are read between loading and swapping that word.
 */
#ifndef HN_PAR_H
#define HN_PAR_H
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#ifdef _WIN32
#include <windows.h>
#include <process.h>
#else
#include <pthread.h>
#include <sched.h>
#include <unistd.h>
#endif

#ifndef HN_PAR_WORK
#define HN_PAR_WORK 20000   /* n * the compiler's guess of cycles per iteration below this: serial (waking the pool costs ~1 us) */
#endif
#ifndef HN_PAR_CHUNKS
#define HN_PAR_CHUNKS 32   /* chunks per thread: more evens out uneven bodies, fewer costs less */
#endif
#ifndef HN_PAR_SPIN
#define HN_PAR_SPIN 4000
#endif
#if defined(__x86_64__) || defined(__i386__)
#define HN_PAUSE() __builtin_ia32_pause()
#elif defined(__aarch64__) || defined(__arm__)
#define HN_PAUSE() __asm__ __volatile__("yield")
#else
#define HN_PAUSE() ((void)0)
#endif

typedef void (*hn_par_fn)(void*, size_t, size_t);

#define HN_PAR_BITS 40
#define HN_PAR_MASK (((uint64_t)1 << HN_PAR_BITS) - 1)

static struct {
    uint64_t state;   /* job number << 40 | next index; next = HN_PAR_MASK while the job is being replaced */
    size_t n, chunk, nchunks;
    hn_par_fn fn;
    void* ctx;
    size_t done;      /* chunks finished */
    unsigned posted;  /* jobs posted: what a sleeping or spinning worker watches */
    int sleeping, busy, ready, workers;
#ifdef _WIN32
    SRWLOCK lock;
    CONDITION_VARIABLE cv;
#else
    pthread_mutex_t lock;
    pthread_cond_t cv;
#endif
} hn_pp;

/* Takes chunks of the open job until none is left. */
static void hn_par_work(void) {
    for (;;) {
        uint64_t s = __atomic_load_n(&hn_pp.state, __ATOMIC_ACQUIRE);
        const size_t lo = (size_t)(s & HN_PAR_MASK), n = __atomic_load_n(&hn_pp.n, __ATOMIC_RELAXED),
                     chunk = __atomic_load_n(&hn_pp.chunk, __ATOMIC_RELAXED);
        if (lo >= n) return;
        hn_par_fn fn = __atomic_load_n(&hn_pp.fn, __ATOMIC_RELAXED);
        void* ctx = __atomic_load_n(&hn_pp.ctx, __ATOMIC_RELAXED);
        if (!__atomic_compare_exchange_n(&hn_pp.state, &s, s + chunk, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) continue;
        fn(ctx, lo, lo + chunk < n ? lo + chunk : n);
        __atomic_add_fetch(&hn_pp.done, 1, __ATOMIC_RELEASE);
    }
}

#ifdef _WIN32
static unsigned __stdcall hn_par_worker(void* arg) {
#else
static void* hn_par_worker(void* arg) {
#endif
    unsigned seen = __atomic_load_n(&hn_pp.posted, __ATOMIC_ACQUIRE);
    (void)arg;
    for (;;) {
        int spins = 0;
        while (__atomic_load_n(&hn_pp.posted, __ATOMIC_ACQUIRE) == seen) {
            if (++spins < HN_PAR_SPIN) { HN_PAUSE(); continue; }
            spins = 0;
#ifdef _WIN32
            AcquireSRWLockExclusive(&hn_pp.lock);
            __atomic_add_fetch(&hn_pp.sleeping, 1, __ATOMIC_SEQ_CST);
            if (__atomic_load_n(&hn_pp.posted, __ATOMIC_SEQ_CST) == seen)
                SleepConditionVariableSRW(&hn_pp.cv, &hn_pp.lock, INFINITE, 0);
            __atomic_sub_fetch(&hn_pp.sleeping, 1, __ATOMIC_SEQ_CST);
            ReleaseSRWLockExclusive(&hn_pp.lock);
#else
            pthread_mutex_lock(&hn_pp.lock);
            __atomic_add_fetch(&hn_pp.sleeping, 1, __ATOMIC_SEQ_CST);
            if (__atomic_load_n(&hn_pp.posted, __ATOMIC_SEQ_CST) == seen) pthread_cond_wait(&hn_pp.cv, &hn_pp.lock);
            __atomic_sub_fetch(&hn_pp.sleeping, 1, __ATOMIC_SEQ_CST);
            pthread_mutex_unlock(&hn_pp.lock);
#endif
        }
        seen = __atomic_load_n(&hn_pp.posted, __ATOMIC_ACQUIRE);
        hn_par_work();
    }
    return 0;
}

static void hn_par_start(void) {
    int cores = 1;
    const char* env = getenv("HN_THREADS");
    if (env && *env) {
        cores = atoi(env);
    } else {
#ifdef _WIN32
        SYSTEM_INFO si;
        GetSystemInfo(&si);
        cores = (int)si.dwNumberOfProcessors;
#else
        cores = (int)sysconf(_SC_NPROCESSORS_ONLN);
#endif
    }
    if (cores > 256) cores = 256;
    if (cores < 1) cores = 1;
#ifdef _WIN32
    InitializeSRWLock(&hn_pp.lock);
    InitializeConditionVariable(&hn_pp.cv);
#else
    pthread_mutex_init(&hn_pp.lock, 0);
    pthread_cond_init(&hn_pp.cv, 0);
#endif
    for (int i = 1; i < cores; i++) {
#ifdef _WIN32
        uintptr_t h = _beginthreadex(0, 0, hn_par_worker, 0, 0, 0);
        if (!h) break;
        CloseHandle((HANDLE)h);
#else
        pthread_t t;
        if (pthread_create(&t, 0, hn_par_worker, 0)) break;
        pthread_detach(t);
#endif
        hn_pp.workers++;
    }
    hn_pp.ready = 1;
}

static void hn_par_for(hn_par_fn fn, void* ctx, size_t n, long long work) {
    if (n < 2 || (long long)(n < ((size_t)1 << 40) ? n : ((size_t)1 << 40)) * work < HN_PAR_WORK || n >= HN_PAR_MASK || __atomic_exchange_n(&hn_pp.busy, 1, __ATOMIC_ACQUIRE)) {
        fn(ctx, 0, n);
        return;
    }
    if (!hn_pp.ready) hn_par_start();
    if (!hn_pp.workers) {
        __atomic_store_n(&hn_pp.busy, 0, __ATOMIC_RELEASE);
        fn(ctx, 0, n);
        return;
    }
    const size_t threads = (size_t)hn_pp.workers + 1;
    size_t chunk = (n + threads * HN_PAR_CHUNKS - 1) / (threads * HN_PAR_CHUNKS);
    if (chunk < 1) chunk = 1;
    const uint64_t last = __atomic_load_n(&hn_pp.state, __ATOMIC_RELAXED) >> HN_PAR_BITS, job = (last + 1) & 0xFFFFFF;
    __atomic_store_n(&hn_pp.state, (last << HN_PAR_BITS) | HN_PAR_MASK, __ATOMIC_SEQ_CST);  /* closed while it is rewritten */
    __atomic_store_n(&hn_pp.n, n, __ATOMIC_RELAXED);
    __atomic_store_n(&hn_pp.chunk, chunk, __ATOMIC_RELAXED);
    hn_pp.nchunks = (n + chunk - 1) / chunk;
    __atomic_store_n(&hn_pp.fn, fn, __ATOMIC_RELAXED);
    __atomic_store_n(&hn_pp.ctx, ctx, __ATOMIC_RELAXED);
    __atomic_store_n(&hn_pp.done, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&hn_pp.state, (job << HN_PAR_BITS), __ATOMIC_SEQ_CST);  /* open at index 0 */
    __atomic_add_fetch(&hn_pp.posted, 1, __ATOMIC_SEQ_CST);
    if (__atomic_load_n(&hn_pp.sleeping, __ATOMIC_SEQ_CST)) {
#ifdef _WIN32
        AcquireSRWLockExclusive(&hn_pp.lock);
        WakeAllConditionVariable(&hn_pp.cv);
        ReleaseSRWLockExclusive(&hn_pp.lock);
#else
        pthread_mutex_lock(&hn_pp.lock);
        pthread_cond_broadcast(&hn_pp.cv);
        pthread_mutex_unlock(&hn_pp.lock);
#endif
    }
    hn_par_work();
    for (int spins = 0; __atomic_load_n(&hn_pp.done, __ATOMIC_ACQUIRE) != hn_pp.nchunks; spins++) {
        HN_PAUSE();
        if (spins > 20000) {
#ifdef _WIN32
            SwitchToThread();
#else
            sched_yield();
#endif
        }
    }
    __atomic_store_n(&hn_pp.busy, 0, __ATOMIC_RELEASE);
}
#endif
