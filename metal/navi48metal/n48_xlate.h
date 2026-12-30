// n48_xlate.h - bundle 14: in-process shader translation for sandboxed applications.
// Pure C: no Metal, no Foundation, no IOKit. Host test test-xlate.c compiles this very header and drives the very functions the bundle sources call; test-xlate-corpus.c drives the real
// reader and translator through the real engine over the shader corpus.
//
// What it does. A pipeline whose SPIR-V is in neither the bundle's spvcache nor the cache directories is, in an ADMITTED APPLICATION (or an N48M_ALLOW root tool with N48M_TEST_INPROC=1), translated INSIDE
// the process: the AIR bitcode is turned into LLVM text by the operating system's own LLVM (GPUCompiler.framework's libLLVM, loaded with dlopen on the first miss only, ten functions), the text goes to
// Resources/libn48xlate.dylib (the LGPL translator, a C ABI), and the SPIR-V plus its trimmed meta are installed in the user's cache directory. WindowServer never applies: it keeps the precompiled
// spvcache plus the daemon. Nothing here starts a process, and nothing is written outside the cache directory.
//
// Safety shape (section 1.6/1.7): a gate (n48x_applies), a crash marker per translation (<sha>.inflight, O_EXCL, holding the pid; a leftover marker whose process is dead becomes <sha>.crash and that sha is
// never translated again under this key), a negative cache (<sha>.fail), size caps, one worker thread on a 64 MiB stack, jobs one at a time, and every failure falling back to today's behaviour.
#ifndef N48_XLATE_H
#define N48_XLATE_H

#include <os/log.h>
#include <stdbool.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <errno.h>
#include <limits.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <dlfcn.h>
#include <pthread.h>
#include <signal.h>
#include <time.h>
#include <sys/time.h>
#include <sys/stat.h>
#include <sys/file.h>
#include <sys/wait.h>
#include <sys/sysctl.h>
#include <uuid/uuid.h>
#include "n48_spvcheck.h"   // roadmap-4k160 Metal 35 (B2)
#include <sys/types.h>
#include <mach-o/loader.h>
#include <mach-o/dyld.h>
#include <CommonCrypto/CommonDigest.h>
#include "n48_gate.h"
#include "n48_xmem.h"   // The memory-only store for a process that may write no file

extern bool _dyld_get_shared_cache_uuid(uuid_t uuid);

// ---- constants ----
#define N48X_KEY_TAG       "n48x-1"
#define N48X_ABI_VERSION   2u   // build 18 (P3): 2 = n48x_translate_linked added (n48x_translate unchanged)
#define N48X_MAX_DEPS      64u   // linked dependencies one pipeline stage may carry (more = no linked translation)
#define N48X_MAX_DEP_AIR   (8u * 1024u * 1024u)   // total bitcode of all dependencies of one stage
#define N48X_MAX_AIR       (4u * 1024u * 1024u)        // bitcode: the daemon's cap
#define N48X_MAX_LL        (64u * 1024u * 1024u)       // LLVM text
#define N48X_MAX_SPV       (16u * 1024u * 1024u)       // SPIR-V
#define N48X_MAX_META      (8u * 1024u * 1024u)        // trimmed meta JSON
// 256 MiB was too small for one game. Rise of the Tomb Raider's translated shaders need more than that, so every
// run trimmed away about a thousand shaders the next run needed again: 300 - 700 translations of 0.3 - 1.5 s each at every start (the game
// stood still for minutes) and no end to it. 4 GiB per application.
#define N48X_CACHE_CAP     (4096ull * 1024ull * 1024ull)   // per application; trimmed to 80% when exceeded
#define N48X_WORKER_STACK  ((size_t)64u * 1024u * 1024u)   // a default secondary thread has 512 KiB; the command-line tool's 8 MiB main stack is the only depth anyone has measured
#define N48X_KILL_FILE     "/private/tmp/n48m-noinproc"
// Section 4.2: physically isolate v2 lock-safe cache parent from legacy "com.navi48.xlate" swept by older builds (21bbd8b/4553977/Build 56).
#define N48X_CACHE_SUB_LEGACY "com.navi48.xlate"
#define N48X_CACHE_SUB     "com.navi48.xlate-v2"
#define N48X_ENV_PREFIX    "METAL2VULKAN_"
#define N48X_LIB_NAME      "libn48xlate.dylib"
#define N48X_GPUC_BASE     "/System/Library/PrivateFrameworks/GPUCompiler.framework/Versions"
#define N48X_PATH_MAX      1024

// ---- result codes of one job ----
#define N48X_OK            0
#define N48X_E_CAP         1    // bitcode empty / too large, LLVM text / SPIR-V / meta over its cap
#define N48X_E_SKIP_CRASH  2    // <sha>.crash exists (or a dead process left <sha>.inflight): never translated again under this key
#define N48X_E_SKIP_FAIL   3    // <sha>.fail exists: refused before, retried only when the key changes
#define N48X_E_SKIP_LIVE   4    // <sha>.inflight belongs to a LIVE process (another instance is translating it right now)
#define N48X_E_READER      5    // the bitcode reader refused the module
#define N48X_E_REFUSED     6    // the translator refused (code 1) or panicked (code 2) or rejected its arguments (code 3)
#define N48X_E_IO          7    // could not create the marker / write the result
#define N48X_E_UNAVAILABLE  8    // the reader or the translator library could not be loaded
#define N48X_E_TIMEOUT      9    // the caller stopped waiting; the worker finishes and installs the result
#define N48X_E_SKIP_BACKOFF 10   // temporary retry backoff is active for this sha (retryable later; never .fail or .crash)
#define N48X_E_STALE_GEN    11   // publish refused: a newer generation was already published for this sha

// Unified user-cache atomic pair reader status codes
#define N48X_READ_OK          0
#define N48X_READ_MISS        1
#define N48X_READ_QUARANTINED 2
#define N48X_READ_CORRUPT     3
#define N48X_READ_CONTENDED   4

#define N48X_VER_LOCKS_DIR         ".ver-locks"
#define N48X_FG_LOCK_TIMEOUT_MS    50     // bounded foreground wait on lock contention (ms)
#define N48X_VER_SETUP_TIMEOUT_MS  1000   // bounded process-init wait for Level-1 version LOCK_SH (ms)
#define N48X_GC_DEFAULT_KEEP       2u     // default total version dirs kept by background GC
#define N48X_TRIM_RECONCILE_EVERY  256u   // periodic full-dir reconciliation interval for tracked disk bytes
#define N48X_ORPHAN_SWEEP_BUDGET   64u    // max orphan gen unlinks per trim pass

// ======================================================================================================================================================================
// 1. The gate (section 1.6)
// ======================================================================================================================================================================
// isWs        WindowServer: NEVER (it keeps the precompiled spvcache plus the daemon and never loads either library).
// admitted    the kernel admitted this (class OTHER) process as an allow-listed application.
// rootAllow   an N48M_ALLOW=1 root tool; it applies only with N48M_TEST_INPROC=1 (this retires the add-air.py seeding root probes needed).
// killed      /private/tmp/n48m-noinproc exists or could not be read (fail closed), read once per process.
// envDirty    a METAL2VULKAN_* variable is present: several change the translator's output (RELOOPER_MAX_BLOCKS, WHOLE_PART, TIR_ONLY, ...), and the cache is keyed without them.
static inline int n48x_applies(int isWs, int admitted, int rootAllow, int testInproc, int killed, int envDirty) {
    if (isWs) return 0;
    if (killed) return 0;
    if (envDirty) return 0;
    if (rootAllow) return testInproc ? 1 : 0;
    return admitted ? 1 : 0;
}
// 1 when any variable in envp (NULL-terminated, like environ) starts with METAL2VULKAN_.
static inline int n48x_env_dirty(char *const *envp) {
    if (!envp) return 0;
    for (; *envp; envp++) if (strncmp(*envp, N48X_ENV_PREFIX, sizeof N48X_ENV_PREFIX - 1) == 0) return 1;
    return 0;
}
// The kill file, with n48_gate.h's states: anything but a clean "absent" is killed (fail closed).
static inline int n48x_killed_from_stat(int statRc, int err) { return n48g_kill_state(statRc, err) != N48G_KILL_ABSENT; }
// The side directory /private/var/tmp/n48m-spv is read by WindowServer's sandbox profile and by root tools; a sandboxed application is denied it (deny-log spam), so it is skipped there.
static inline int n48x_skip_side_dir(int isWs, int sandboxed) { return !isWs && sandboxed; }

// ======================================================================================================================================================================
// 2. The --local override table (matches autotranslate/overrides.txt; test-xlate.c compares them)
// ======================================================================================================================================================================
typedef struct { const char *name; uint32_t xyz[3]; } n48x_override;
static const n48x_override n48x_overrides[] = {
    { "sum_rgba_columns", { 32, 1, 1 } },
    { "sum_rgba_rows",    { 32, 1, 1 } },
    { "write_tex",        {  8, 8, 1 } },
};
#define N48X_NOVERRIDES (sizeof n48x_overrides / sizeof n48x_overrides[0])
// The nominal threadgroup size for the kernel named `name`, or NULL (the translator's default 64,1,1).
static inline const uint32_t *n48x_local_for(const char *name) {
    if (!name) return NULL;
    for (size_t i = 0; i < N48X_NOVERRIDES; i++) if (strcmp(n48x_overrides[i].name, name) == 0) return n48x_overrides[i].xyz;
    return NULL;
}

// ======================================================================================================================================================================
// 3. The cache key and the paths (section 1.4)
// ======================================================================================================================================================================
static inline void n48x_hex(char *out, const uint8_t *p, size_t n) {
    static const char d[] = "0123456789abcdef";
    for (size_t i = 0; i < n; i++) { out[2 * i] = d[p[i] >> 4]; out[2 * i + 1] = d[p[i] & 15]; }
    out[2 * n] = 0;
}
// sha256 over the override table as the lines "name=x,y,z\n" in table order: a change to the table is a new key.
static inline void n48x_override_hash(uint8_t out[CC_SHA256_DIGEST_LENGTH]) {
    CC_SHA256_CTX c; CC_SHA256_Init(&c);
    for (size_t i = 0; i < N48X_NOVERRIDES; i++) {
        char l[160]; const int n = snprintf(l, sizeof l, "%s=%u,%u,%u\n", n48x_overrides[i].name, n48x_overrides[i].xyz[0], n48x_overrides[i].xyz[1], n48x_overrides[i].xyz[2]);
        CC_SHA256_Update(&c, l, (CC_LONG)n);
    }
    CC_SHA256_Final(out, &c);
}
// K: the first 16 hex digits of sha256 over: "n48x-1", the build UUID of libn48xlate, the identity of the reader library, the hash of the override table, kern.osversion.
// readerId is the reader's LC_UUID when it is known from a loaded image, or (a reader in the dyld shared cache has no file and is not loaded at lookup time) the shared cache's UUID, which pins
// every library in it, GPUCompiler's included. out needs 17 bytes.
static inline void n48x_key(char out[17], const uint8_t xlUuid[16], const uint8_t readerId[16], const uint8_t ovHash[32], const char *osversion) {
    CC_SHA256_CTX c; CC_SHA256_Init(&c);
    CC_SHA256_Update(&c, N48X_KEY_TAG, (CC_LONG)(sizeof N48X_KEY_TAG));   // includes the NUL: a fixed delimiter
    CC_SHA256_Update(&c, xlUuid, 16);
    CC_SHA256_Update(&c, readerId, 16);
    CC_SHA256_Update(&c, ovHash, 32);
    const char *os = osversion ? osversion : "";
    CC_SHA256_Update(&c, os, (CC_LONG)strlen(os));
    uint8_t d[CC_SHA256_DIGEST_LENGTH]; CC_SHA256_Final(d, &c);
    n48x_hex(out, d, 8);
}
static inline int n48x_sha_ok(const char *s) {
    if (!s) return 0;
    for (int i = 0; i < 64; i++) { const char c = s[i]; if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return 0; }
    return s[64] == 0;
}
static inline int n48x_key_ok(const char *k) {
    if (!k) return 0;
    for (int i = 0; i < 16; i++) { const char c = k[i]; if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return 0; }
    return k[16] == 0;
}
// ---- build 18 (P3): the cache key of a LINKED translation ----
// The same entry function linked to different functions is a different program (the dependency decides the output: n48xlate/tests/linked.rs), so the key is
//   sha256( "n48x-link-1\n" + entrySha(64 hex) + "\n" + for each dependency, sorted by (symbol, sha) with exact duplicates dropped: symbol + "\0" + sha(64 hex) + "\n" ).
// The order the client listed the functions in, and a function listed twice, do not change the key; a different function, a different name, an added or a removed dependency do. 0 = ok, else out is empty.
typedef struct { const char *sym; const char *sha; } n48x_lkpair;
static inline int n48x_link_cmp(const void *a, const void *b) {
    const n48x_lkpair *x = (const n48x_lkpair *)a, *y = (const n48x_lkpair *)b;
    const int c = strcmp(x->sym, y->sym);
    return c ? c : strcmp(x->sha, y->sha);
}
static inline int n48x_link_sha(char out[65], const char *entrySha, size_t n, const char *const *syms, const char *const *shas) {
    out[0] = 0;
    if (!n48x_sha_ok(entrySha) || n > 4096) return -1;
    n48x_lkpair *v = (n48x_lkpair *)calloc(n ? n : 1, sizeof *v);
    if (!v) return -1;
    for (size_t i = 0; i < n; i++) { if (!syms[i] || !syms[i][0] || !n48x_sha_ok(shas[i])) { free(v); return -1; } v[i].sym = syms[i]; v[i].sha = shas[i]; }
    qsort(v, n, sizeof *v, n48x_link_cmp);
    CC_SHA256_CTX c; CC_SHA256_Init(&c);
    CC_SHA256_Update(&c, "n48x-link-1\n", 12);
    CC_SHA256_Update(&c, entrySha, 64); CC_SHA256_Update(&c, "\n", 1);
    for (size_t i = 0; i < n; i++) {
        if (i && !n48x_link_cmp(&v[i], &v[i - 1])) continue;
        CC_SHA256_Update(&c, v[i].sym, (CC_LONG)strlen(v[i].sym)); CC_SHA256_Update(&c, "\0", 1); CC_SHA256_Update(&c, v[i].sha, 64); CC_SHA256_Update(&c, "\n", 1);
    }
    uint8_t d[CC_SHA256_DIGEST_LENGTH]; CC_SHA256_Final(d, &c);
    n48x_hex(out, d, 32);
    free(v);
    return 0;
}
// <userCacheDir>/com.navi48.xlate-v2  (userCacheDir is confstr(_CS_DARWIN_USER_CACHE_DIR), which ends with '/')
#include "n48_xlate_paths.inc"

// ======================================================================================================================================================================
// 5. The crash-marker state machine (section 1.7) — per-key <sha>.lock + flock, unique attempt tokens, backoff, and quarantine-preserving reverify
// ======================================================================================================================================================================
#define N48X_PL_TRANSLATE          0   // nothing is known against this sha (or backoff elapsed): claim .inflight and translate
#define N48X_PL_SKIP_CRASH         1   // <sha>.crash: automatic retries stopped under this key
#define N48X_PL_SKIP_FAIL          2   // <sha>.fail: the translator refused it before
#define N48X_PL_SKIP_LIVE          3   // <sha>.inflight is held by a live process right now
#define N48X_PL_PROMOTE_THEN_SKIP  4   // <sha>.inflight of a DEAD process reached the 3rd termination (or legacy .retry) -> promoted to <sha>.crash
#define N48X_PL_SKIP_BACKOFF       5   // temporary retry backoff active (first/second dead marker discovery, active window, or truncated/half-written marker)

#define N48X_MARKER_BUF            512
#define N48X_TOK_MAX               192
#define N48X_ACTIVE_SLOTS          32
#define N48X_KLOCK_SLOTS           64
#define N48X_BACKOFF_1_SEC         5LL
#define N48X_BACKOFF_2_SEC         30LL
#define N48X_CRASH_MSG_3TOK        "stopped automatic retries after 3 unexplained terminations under this key"
#define N48X_CRASH_MSG_LEGACY      "stopped automatic retries: legacy retry marker without token count"

typedef struct {
    int used;
    int fd;
    int ver_fd;
    pid_t owner_pid;
    char dir[N48X_PATH_MAX];
    char sha[65];
    char tok[N48X_TOK_MAX];
} n48x_active_marker_t;

typedef struct {
    int used;
    pid_t owner_pid;
    int key_fd;
    int ver_fd;
} n48x_klock_slot_t;

typedef struct {
    pthread_mutex_t mu;
    int hooks_registered;
    uint64_t seq;
    uint64_t proc_start_ns;
    int use_test_clock;
    int64_t test_now_sec;
    void (*rv_hook)(int stage, void *ctx);
    void *rv_hook_ctx;
    n48x_active_marker_t slots[N48X_ACTIVE_SLOTS];
    n48x_klock_slot_t klocks[N48X_KLOCK_SLOTS];
    pthread_mutex_t trim_mu;
    char trim_dir[N48X_PATH_MAX];
    uint64_t trim_total;
    uint64_t trim_ops;
    int trim_valid;
    _Atomic uint64_t trim_readdirs;
} n48x_proc_state_t;

#define N48X_PROC_STATE_INIT { PTHREAD_MUTEX_INITIALIZER, 0, 0, 0, 0, 0, NULL, NULL, { { 0 } }, { { 0 } }, PTHREAD_MUTEX_INITIALIZER, { 0 }, 0, 0, 0, 0 }
#ifdef N48_SHARED   /* inside the bundle: one copy for every part, defined in Navi48Pipelines.m */
N48_SHARED extern n48x_proc_state_t n48x_pstate;
N48_SHARED extern _Atomic uint64_t n48x_test_publish_readdirs;
#else
static n48x_proc_state_t n48x_pstate = N48X_PROC_STATE_INIT;
static _Atomic uint64_t n48x_test_publish_readdirs = 0;
#endif

static inline void n48x_test_set_clock(int64_t nowSec) {
    pthread_mutex_lock(&n48x_pstate.mu);
    n48x_pstate.use_test_clock = 1;
    n48x_pstate.test_now_sec = nowSec;
    pthread_mutex_unlock(&n48x_pstate.mu);
}
static inline void n48x_test_clear_clock(void) {
    pthread_mutex_lock(&n48x_pstate.mu);
    n48x_pstate.use_test_clock = 0;
    n48x_pstate.test_now_sec = 0;
    pthread_mutex_unlock(&n48x_pstate.mu);
}
static inline int64_t n48x_now_sec(void) {
    pthread_mutex_lock(&n48x_pstate.mu);
    const int use = n48x_pstate.use_test_clock;
    const int64_t tv = n48x_pstate.test_now_sec;
    pthread_mutex_unlock(&n48x_pstate.mu);
    if (use) return tv;
    struct timespec ts;
    if (clock_gettime(CLOCK_REALTIME, &ts) == 0) return (int64_t)ts.tv_sec;
    return (int64_t)time(NULL);
}

static inline int n48x_plan(int hasCrash, int hasFail, int hasInflight, int inflightAlive) {
    if (hasCrash) return N48X_PL_SKIP_CRASH;
    if (hasInflight) return inflightAlive ? N48X_PL_SKIP_LIVE : N48X_PL_PROMOTE_THEN_SKIP;
    if (hasFail) return N48X_PL_SKIP_FAIL;
    return N48X_PL_TRANSLATE;
}
static inline int n48x_pid_alive(long pid) {
    if (pid <= 0) return 0;
    if (kill((pid_t)pid, 0) == 0) return 1;
    return errno == EPERM;   // exists, not ours
}
static inline int n48x_exists(const char *path) { struct stat st; return lstat(path, &st) == 0; }
static inline int n48x_is_reg_file(const char *path) { struct stat st; return lstat(path, &st) == 0 && S_ISREG(st.st_mode); }

static inline void n48x_atfork_child(void);
static inline void n48x_atexit_cleanup(void);
static inline void n48x_ensure_hooks(void) {
    pthread_mutex_lock(&n48x_pstate.mu);
    if (!n48x_pstate.hooks_registered) {
        n48x_pstate.hooks_registered = 1;
        (void)pthread_atfork(NULL, NULL, n48x_atfork_child);
        (void)atexit(n48x_atexit_cleanup);
    }
    pthread_mutex_unlock(&n48x_pstate.mu);
}
static inline int n48x_klock_track(int key_fd, int ver_fd) {
    if (ver_fd < 0) return 0;
    const pid_t me = getpid();
    int stale_ver_fd = -1;
    int ok = 0;
    pthread_mutex_lock(&n48x_pstate.mu);
    int freeIdx = -1;
    for (size_t i = 0; i < N48X_KLOCK_SLOTS; i++) {
        if (n48x_pstate.klocks[i].used && n48x_pstate.klocks[i].owner_pid == me && n48x_pstate.klocks[i].key_fd == key_fd) {
            stale_ver_fd = n48x_pstate.klocks[i].ver_fd;
            n48x_pstate.klocks[i].ver_fd = ver_fd;
            ok = 1;
            break;
        }
        if (!n48x_pstate.klocks[i].used && freeIdx < 0) freeIdx = (int)i;
    }
    if (!ok && freeIdx >= 0) {
        n48x_pstate.klocks[freeIdx].used = 1;
        n48x_pstate.klocks[freeIdx].owner_pid = me;
        n48x_pstate.klocks[freeIdx].key_fd = key_fd;
        n48x_pstate.klocks[freeIdx].ver_fd = ver_fd;
        ok = 1;
    }
    pthread_mutex_unlock(&n48x_pstate.mu);
    if (stale_ver_fd >= 0) n48x_ver_unlock(stale_ver_fd);
    return ok ? 0 : -1;
}
static inline int n48x_klock_untrack(int key_fd) {
    const pid_t me = getpid();
    int ver_fd = -1;
    pthread_mutex_lock(&n48x_pstate.mu);
    for (size_t i = 0; i < N48X_KLOCK_SLOTS; i++) {
        if (n48x_pstate.klocks[i].used && n48x_pstate.klocks[i].owner_pid == me && n48x_pstate.klocks[i].key_fd == key_fd) {
            ver_fd = n48x_pstate.klocks[i].ver_fd;
            n48x_pstate.klocks[i].used = 0;
            n48x_pstate.klocks[i].key_fd = -1;
            n48x_pstate.klocks[i].ver_fd = -1;
            break;
        }
    }
    pthread_mutex_unlock(&n48x_pstate.mu);
    return ver_fd;
}

// Two-level lock acquisition (STRICT lock order: Level 1 <parent>/.ver-locks/<ver>.lock LOCK_SH -> Level 2 <dir>/<sha>.lock LOCK_EX/LOCK_SH).
// Includes fstat(fd) vs lstat(path) + st_nlink > 0 inode-identity verification loop so an unlinked lock file is never silently treated as live.
static inline int n48x_key_lock_mode(const char *dir, const char *sha, int shared, int timeoutMs) {
    char canonDir[N48X_PATH_MAX];
    const char *useDir = dir;
    int haveCanon = 0;
    if (n48x_canonical_dir(dir, canonDir)) {
        useDir = canonDir;
        haveCanon = 1;
    } else if (errno != ENOENT) {
        return -1;
    }
    char lp[N48X_PATH_MAX];
    if (!n48x_file_path(lp, sizeof lp, useDir, sha, N48X_EXT_LOCK)) { errno = EINVAL; return -1; }
    n48x_ensure_hooks();
    int ver_fd = -1;
    char vpar[N48X_PATH_MAX], vkey[17];
    const int hasVer = haveCanon ? n48x_split_canonical_ver_path(canonDir, vpar, vkey)
                                 : n48x_split_ver_dir(useDir, vpar, vkey);
    if (hasVer) {
        ver_fd = n48x_ver_lock_acquire(vpar, vkey, 0, timeoutMs);
        if (ver_fd < 0) return -1;
    }
    for (int attempt = 0; attempt < 32; attempt++) {
        int fd = open(lp, O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (fd < 0 && errno == ENOENT && n48x_mkdir_checked(useDir) == 0)
            fd = open(lp, O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (fd < 0) {
            const int e = errno;
            n48x_ver_unlock(ver_fd);
            errno = e;
            return -1;
        }
        struct stat fst, lst;
        if (fstat(fd, &fst) != 0 || !S_ISREG(fst.st_mode)) {
            close(fd);
            n48x_ver_unlock(ver_fd);
            errno = EINVAL;
            return -1;
        }
        if (n48x_flock_bounded(fd, shared ? LOCK_SH : LOCK_EX, timeoutMs) != 0) {
            const int e = errno;
            close(fd);
            n48x_ver_unlock(ver_fd);
            errno = e;
            return -1;
        }
        if (fstat(fd, &fst) == 0 && fst.st_nlink > 0 &&
            lstat(lp, &lst) == 0 && S_ISREG(lst.st_mode) &&
            fst.st_dev == lst.st_dev && fst.st_ino == lst.st_ino) {
            if (n48x_klock_track(fd, ver_fd) != 0) {
                (void)flock(fd, LOCK_UN);
                close(fd);
                n48x_ver_unlock(ver_fd);
                errno = EMFILE;
                return -1;
            }
            return fd;
        }
        (void)flock(fd, LOCK_UN);
        close(fd);
    }
    n48x_ver_unlock(ver_fd);
    errno = EAGAIN;
    return -1;
}
// Persistent per-key mutex (<dir>/<sha>.lock): acquires Level-1 version LOCK_SH then Level-2 flock(LOCK_EX) with inode verification.
static inline int n48x_key_lock(const char *dir, const char *sha) {
    return n48x_key_lock_mode(dir, sha, 0, -1);
}
static inline int n48x_key_lock_sh(const char *dir, const char *sha) {
    return n48x_key_lock_mode(dir, sha, 1, -1);
}
static inline int n48x_key_lock_timed(const char *dir, const char *sha, int shared, int timeoutMs) {
    return n48x_key_lock_mode(dir, sha, shared, timeoutMs);
}
static inline void n48x_key_unlock(int fd) {
    if (fd >= 0) {
        const int ver_fd = n48x_klock_untrack(fd);
        (void)flock(fd, LOCK_UN);
        (void)close(fd);
        n48x_ver_unlock(ver_fd);
    }
}

// Reads a single '\n'-terminated record into buf (>= 256 B) with full truncation and embedded-NUL detection.
// Returns 0 on valid single-line record (trailing '\n' stripped), -1 on I/O error, -2 on empty (0 B), -3 on truncation / missing '\n' / extra lines.
static inline int n48x_read_line_strict(int fd, char buf[N48X_MARKER_BUF], size_t *outLen) {
    if (outLen) *outLen = 0;
    size_t got = 0;
    while (got < N48X_MARKER_BUF) {
        const ssize_t r = pread(fd, buf + got, N48X_MARKER_BUF - got, (off_t)got);
        if (r < 0) { if (errno == EINTR) continue; return -1; }
        if (r == 0) break;
        got += (size_t)r;
    }
    if (got == 0) { buf[0] = 0; return -2; }
    if (got >= N48X_MARKER_BUF) { buf[N48X_MARKER_BUF - 1] = 0; return -3; }   // filled entire buffer: truncated
    if (buf[got - 1] != '\n') { buf[got] = 0; return -3; }                     // missing trailing newline: half-written / truncated
    for (size_t i = 0; i < got - 1; i++) {
        if (buf[i] == '\0' || buf[i] == '\n' || buf[i] == '\r') { buf[got - 1] = 0; return -3; }
    }
    buf[got - 1] = 0;
    if (outLen) *outLen = got - 1;
    return 0;
}

static inline int n48x_parse_pos_long(const char *s, const char **endOut, long *valOut) {
    if (!s || s[0] < '1' || s[0] > '9') return 0;
    errno = 0;
    char *e = NULL;
    const long v = strtol(s, &e, 10);
    if (errno != 0 || !e || e == s || v <= 0 || v > 0x7fffffffL) return 0;
    if (endOut) *endOut = e;
    if (valOut) *valOut = v;
    return 1;
}
static inline int n48x_parse_u64_dec(const char *s, const char **endOut, uint64_t *valOut, int allowZero) {
    if (!s || s[0] < '0' || s[0] > '9') return 0;
    if (!allowZero && s[0] == '0') return 0;
    if (s[0] == '0' && s[1] >= '0' && s[1] <= '9') return 0;
    errno = 0;
    char *e = NULL;
    const unsigned long long v = strtoull(s, &e, 10);
    if (errno != 0 || !e || e == s) return 0;
    if (!allowZero && v == 0) return 0;
    if (endOut) *endOut = e;
    if (valOut) *valOut = (uint64_t)v;
    return 1;
}
// Validates v3 attempt token "<pid>:<start_ns>:<seq>".
static inline int n48x_parse_v3_tok(const char *s, long *tokPidOut) {
    if (!s) return 0;
    const size_t l = strlen(s);
    if (l < 5 || l >= N48X_TOK_MAX) return 0;
    const char *p = s; long tpid = 0; uint64_t ns = 0, sq = 0;
    if (!n48x_parse_pos_long(p, &p, &tpid) || *p != ':') return 0;
    p++;
    if (!n48x_parse_u64_dec(p, &p, &ns, 1) || *p != ':') return 0;
    p++;
    if (!n48x_parse_u64_dec(p, &p, &sq, 0) || *p != '\0') return 0;
    if (tokPidOut) *tokPidOut = tpid;
    return 1;
}
// Parses a single '\n'-stripped .inflight line: 2 = v3 "<pid> <pid>:<ns>:<seq>", 1 = legacy "<pid>", 0 = malformed.
static inline int n48x_parse_inflight_line(const char *line, long *pidOut, char tokOut[N48X_TOK_MAX]) {
    if (pidOut) *pidOut = -1;
    if (tokOut) tokOut[0] = 0;
    if (!line || !line[0]) return 0;
    const char *p = NULL; long pid = 0;
    if (!n48x_parse_pos_long(line, &p, &pid)) return 0;
    if (*p == '\0') { if (pidOut) *pidOut = pid; return 1; }
    if (*p != ' ') return 0;
    const char *tok = p + 1; long tpid = 0;
    if (!n48x_parse_v3_tok(tok, &tpid) || tpid != pid) return 0;
    if (pidOut) *pidOut = pid;
    if (tokOut) snprintf(tokOut, N48X_TOK_MAX, "%s", tok);
    return 2;
}

// Reads the pid out of a marker (>= 256 B buffer + trailing '\n' truncation check); -1 when unreadable, truncated, or malformed.
static inline long n48x_marker_pid(const char *path) {
    char b[N48X_MARKER_BUF]; const int fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return -1;
    const int rr = n48x_read_line_strict(fd, b, NULL);
    close(fd);
    if (rr != 0) return -1;
    long pid = -1;
    const int kind = n48x_parse_inflight_line(b, &pid, NULL);
    return (kind == 1 || kind == 2) ? pid : -1;
}

// Parses <sha>.retry: 0 = absent, 1 = valid v3 ("v3 <1|2> <backoff_until> <last_tok>\n"), 2 = legacy ("<pid>\n"), 3 = truncated/empty/corrupt, -1 = I/O error.
static inline int n48x_parse_retry_file(const char *retryPath, int *triesOut, int64_t *untilOut, char lastTokOut[N48X_TOK_MAX], struct stat *stOut) {
    if (triesOut) *triesOut = 0;
    if (untilOut) *untilOut = 0;
    if (lastTokOut) lastTokOut[0] = 0;
    struct stat lst;
    if (lstat(retryPath, &lst) != 0) return errno == ENOENT ? 0 : -1;
    if (stOut) *stOut = lst;
    if (!S_ISREG(lst.st_mode)) return 3;
    const int fd = open(retryPath, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return errno == ENOENT ? 0 : -1;
    struct stat fst;
    if (fstat(fd, &fst) != 0 || !S_ISREG(fst.st_mode)) { close(fd); return 3; }
    if (stOut) *stOut = fst;
    char b[N48X_MARKER_BUF]; size_t len = 0;
    const int rr = n48x_read_line_strict(fd, b, &len);
    close(fd);
    if (rr == -1) return -1;
    if (rr < 0 || len == 0) return 3;   // empty or truncated / missing '\n'
    if (strncmp(b, "v3 ", 3) == 0) {
        const char *p = b + 3;
        if ((p[0] != '1' && p[0] != '2') || p[1] != ' ') return 3;
        const int tries = p[0] - '0';
        p += 2;
        uint64_t u = 0;
        if (!n48x_parse_u64_dec(p, &p, &u, 1) || u > 0x7fffffffffffffffull || *p != ' ') return 3;
        p++;
        const size_t tl = strlen(p);
        if (tl == 0 || tl >= N48X_TOK_MAX) return 3;
        for (size_t i = 0; i < tl; i++) if ((unsigned char)p[i] <= ' ' || (unsigned char)p[i] > '~') return 3;
        if (triesOut) *triesOut = tries;
        if (untilOut) *untilOut = (int64_t)u;
        if (lastTokOut) snprintf(lastTokOut, N48X_TOK_MAX, "%s", p);
        return 1;
    }
    const char *ep = NULL; long lpid = 0;
    if (n48x_parse_pos_long(b, &ep, &lpid) && *ep == '\0') return 2;   // legacy <pid>\n marker without token count
    return 3;
}

static inline int n48x_write_atomic(const char *path, const void *data, size_t n);
static inline uint8_t *n48x_slurp_reg(const char *path, size_t maxBytes, size_t *lenOut);
static inline int n48x_meta_json_valid(const uint8_t *bytes, size_t len, char *why, size_t whyn);
static inline void n48x_fire_rv_hook(int stage);

static inline void n48x_sha256_hex(const void *data, size_t len, char out[65]) {
    CC_SHA256_CTX c; CC_SHA256_Init(&c);
    const uint8_t *p = (const uint8_t *)data;
    size_t left = len;
    while (left > 0) {
        const CC_LONG chunk = left > 0x40000000u ? 0x40000000u : (CC_LONG)left;
        CC_SHA256_Update(&c, p, chunk);
        p += chunk; left -= (size_t)chunk;
    }
    uint8_t d[CC_SHA256_DIGEST_LENGTH]; CC_SHA256_Final(d, &c);
    n48x_hex(out, d, 32);
}

// Shared runtime-parity shader key helpers (used by BOTH Navi48CoreResources.m / Navi48Pipelines.m AND n48-reverify-one.c).
static inline int n48x_compute_key_plain(const uint8_t *air, size_t airLen, char out[65]) {
    if (out) out[0] = 0;
    if (!out || !air || !n48x_air_size_ok(airLen)) return -1;
    n48x_sha256_hex(air, airLen, out);
    return 0;
}
static inline int n48x_air_needs_rsc(const uint8_t *air, size_t airLen) {
    return (air && airLen >= 19 && memmem(air, airLen, "air.get_num_samples", 19) != NULL) ? 1 : 0;
}
// Exact Navi48CoreResources.m:n48_rsc_key rule:
//   if sampleCount > 0 && n48x_air_needs_rsc(air, airLen) -> sha256("<plainSha>|rsc=<sampleCount>"), effectiveRsc = sampleCount
//   else -> plainSha, effectiveRsc = 0
static inline int n48x_compute_key_rsc(const char *plainSha, const uint8_t *air, size_t airLen,
                                       uint32_t sampleCount, char out[65], uint32_t *effectiveRscOut) {
    if (out) out[0] = 0;
    if (effectiveRscOut) *effectiveRscOut = 0;
    if (!out || !n48x_sha_ok(plainSha)) return -1;
    if (!sampleCount || !n48x_air_needs_rsc(air, airLen)) {
        memcpy(out, plainSha, 65);
        return 0;
    }
    char buf[96];
    const int n = snprintf(buf, sizeof buf, "%s|rsc=%u", plainSha, (unsigned)sampleCount);
    if (n <= 0 || (size_t)n >= sizeof buf) return -1;
    n48x_sha256_hex(buf, (size_t)n, out);
    if (effectiveRscOut) *effectiveRscOut = sampleCount;
    return 0;
}

typedef struct {
    uint64_t gen;
    char spv_sha[65];
    char meta_sha[65];
    uint64_t spv_len;
    uint64_t meta_len;
} n48x_pub_t;

typedef struct {
    uint64_t gen;          // >= 1 for .pub-manifested generation pair; 0 for verified legacy unversioned pair
    uint8_t *spv;
    size_t spvLen;
    uint8_t *meta;
    size_t metaLen;
    int64_t mtimeNs;       // newest mtime across manifest + pair files
} n48x_cache_pair_t;

static inline void n48x_cache_pair_free(n48x_cache_pair_t *p) {
    if (!p) return;
    free(p->spv);
    free(p->meta);
    memset(p, 0, sizeof *p);
}

// Parses <sha>.pub ("v1 <gen> <spv_sha256> <meta_sha256> <spv_len> <meta_len>\n").
// Returns 1 = valid, 0 = absent (ENOENT), -1 = corrupt/invalid/IO error.
static inline int n48x_parse_pub_file(const char *pubPath, n48x_pub_t *out, struct stat *stOut) {
    if (out) memset(out, 0, sizeof *out);
    struct stat lst;
    if (lstat(pubPath, &lst) != 0) return errno == ENOENT ? 0 : -1;
    if (!S_ISREG(lst.st_mode)) return -1;
    const int fd = open(pubPath, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return errno == ENOENT ? 0 : -1;
    struct stat fst;
    if (fstat(fd, &fst) != 0 || !S_ISREG(fst.st_mode)) { close(fd); return -1; }
    if (stOut) *stOut = fst;
    char b[N48X_MARKER_BUF]; size_t len = 0;
    const int rr = n48x_read_line_strict(fd, b, &len);
    close(fd);
    if (rr != 0 || len < 140 || strncmp(b, "v1 ", 3) != 0) return -1;
    const char *p = b + 3;
    uint64_t gen = 0, slen = 0, mlen = 0;
    if (!n48x_parse_u64_dec(p, &p, &gen, 0) || *p != ' ') return -1;
    p++;
    if (strlen(p) < 65 + 65) return -1;
    char ssha[65], msha[65];
    memcpy(ssha, p, 64); ssha[64] = 0;
    if (p[64] != ' ' || !n48x_sha_ok(ssha)) return -1;
    p += 65;
    memcpy(msha, p, 64); msha[64] = 0;
    if (p[64] != ' ' || !n48x_sha_ok(msha)) return -1;
    p += 65;
    if (!n48x_parse_u64_dec(p, &p, &slen, 0) || *p != ' ') return -1;
    p++;
    if (!n48x_parse_u64_dec(p, &p, &mlen, 0) || *p != '\0') return -1;
    if (!n48x_spv_size_ok((size_t)slen) || !n48x_meta_size_ok((size_t)mlen)) return -1;
    if (out) {
        out->gen = gen;
        memcpy(out->spv_sha, ssha, 65);
        memcpy(out->meta_sha, msha, 65);
        out->spv_len = slen;
        out->meta_len = mlen;
    }
    return 1;
}

static inline int64_t n48x_stat_mtime_ns(const struct stat *st) {
    return (int64_t)st->st_mtimespec.tv_sec * 1000000000LL + (int64_t)st->st_mtimespec.tv_nsec;
}

// Unified same-generation atomic user-cache reader (CALLER ALREADY HOLDS <sha>.lock LOCK_SH or LOCK_EX!).
// Checks .crash quarantine FIRST, then reads <sha>.pub and loads BOTH <sha>.g<gen>.meta.json and <sha>.g<gen>.spv
// from the EXACT same generation, verifying lengths, SHA-256 digests, SPIR-V integrity, and .meta.json schema.
// Falls back to legacy unversioned <sha>.meta.json + <sha>.spv ONLY when <sha>.pub is absent (never on corrupt .pub).
static inline int n48x_user_cache_read_pair_locked(const char *dir, const char *sha, n48x_cache_pair_t *out, char *why, size_t whyn) {
    if (out) memset(out, 0, sizeof *out);
    if (why && whyn) why[0] = 0;
    if (!dir || !dir[0] || !n48x_sha_ok(sha)) return N48X_READ_MISS;

    char crashP[N48X_PATH_MAX], pubP[N48X_PATH_MAX];
    if (!n48x_file_path(crashP, sizeof crashP, dir, sha, N48X_EXT_CRASH) ||
        !n48x_file_path(pubP, sizeof pubP, dir, sha, N48X_EXT_PUB)) return N48X_READ_MISS;

    struct stat cst;
    if (lstat(crashP, &cst) == 0) {
        if (why && whyn) snprintf(why, whyn, "entry is quarantined (.crash)");
        return N48X_READ_QUARANTINED;
    }

    n48x_pub_t pub; struct stat pst;
    const int pr = n48x_parse_pub_file(pubP, &pub, &pst);
    if (pr < 0) {
        if (why && whyn) snprintf(why, whyn, "corrupt .pub manifest");
        return N48X_READ_CORRUPT;
    }
    if (pr == 1) {
        char gMeta[N48X_PATH_MAX], gSpv[N48X_PATH_MAX];
        if (!n48x_gen_file_path(gMeta, sizeof gMeta, dir, sha, pub.gen, N48X_EXT_META) ||
            !n48x_gen_file_path(gSpv, sizeof gSpv, dir, sha, pub.gen, N48X_EXT_SPV)) return N48X_READ_CORRUPT;
        struct stat mst, sst;
        if (lstat(gMeta, &mst) != 0 || !S_ISREG(mst.st_mode) || (uint64_t)mst.st_size != pub.meta_len ||
            lstat(gSpv, &sst) != 0 || !S_ISREG(sst.st_mode) || (uint64_t)sst.st_size != pub.spv_len) {
            if (why && whyn) snprintf(why, whyn, "generation %llu pair missing or size mismatch", (unsigned long long)pub.gen);
            return N48X_READ_CORRUPT;
        }
        size_t sl = 0, ml = 0;
        uint8_t *spvBuf = n48x_slurp_reg(gSpv, N48X_MAX_SPV, &sl);
        uint8_t *metaBuf = n48x_slurp_reg(gMeta, N48X_MAX_META, &ml);
        if (!spvBuf || !metaBuf || sl != (size_t)pub.spv_len || ml != (size_t)pub.meta_len) {
            free(spvBuf); free(metaBuf);
            if (why && whyn) snprintf(why, whyn, "generation %llu pair read mismatch", (unsigned long long)pub.gen);
            return N48X_READ_CORRUPT;
        }
        char spvHash[65], metaHash[65];
        n48x_sha256_hex(spvBuf, sl, spvHash);
        n48x_sha256_hex(metaBuf, ml, metaHash);
        if (strcmp(spvHash, pub.spv_sha) != 0 || strcmp(metaHash, pub.meta_sha) != 0) {
            free(spvBuf); free(metaBuf);
            if (why && whyn) snprintf(why, whyn, "generation %llu SHA-256 integrity mismatch", (unsigned long long)pub.gen);
            return N48X_READ_CORRUPT;
        }
        if (!n48_spv_valid(spvBuf, sl, why, whyn) || !n48x_meta_json_valid(metaBuf, ml, why, whyn)) {
            free(spvBuf); free(metaBuf);
            return N48X_READ_CORRUPT;
        }
        if (out) {
            int64_t mt = n48x_stat_mtime_ns(&pst);
            const int64_t smt = n48x_stat_mtime_ns(&sst), mmt = n48x_stat_mtime_ns(&mst);
            if (smt > mt) mt = smt;
            if (mmt > mt) mt = mmt;
            out->gen = pub.gen;
            out->spv = spvBuf; out->spvLen = sl;
            out->meta = metaBuf; out->metaLen = ml;
            out->mtimeNs = mt;
        } else {
            free(spvBuf); free(metaBuf);
        }
        return N48X_READ_OK;
    }

    // pr == 0: no .pub manifest -> accept ONLY a complete, validated legacy unversioned <sha>.meta.json + <sha>.spv pair (never a half-pair!).
    char mp[N48X_PATH_MAX], sp[N48X_PATH_MAX]; struct stat mst, sst;
    if (!n48x_file_path(mp, sizeof mp, dir, sha, N48X_EXT_META) || !n48x_file_path(sp, sizeof sp, dir, sha, N48X_EXT_SPV)) return N48X_READ_MISS;
    const int hasM = (lstat(mp, &mst) == 0 && S_ISREG(mst.st_mode));
    const int hasS = (lstat(sp, &sst) == 0 && S_ISREG(sst.st_mode));
    if (!hasM || !hasS) return N48X_READ_MISS;
    if (!n48x_meta_size_ok((size_t)mst.st_size) || !n48x_spv_size_ok((size_t)sst.st_size)) {
        if (why && whyn) snprintf(why, whyn, "legacy pair outside size caps");
        return N48X_READ_CORRUPT;
    }
    size_t sl = 0, ml = 0;
    uint8_t *spvBuf = n48x_slurp_reg(sp, N48X_MAX_SPV, &sl);
    uint8_t *metaBuf = n48x_slurp_reg(mp, N48X_MAX_META, &ml);
    if (!spvBuf || !metaBuf || !n48_spv_valid(spvBuf, sl, why, whyn) || !n48x_meta_json_valid(metaBuf, ml, why, whyn)) {
        free(spvBuf); free(metaBuf);
        return N48X_READ_CORRUPT;
    }
    if (out) {
        int64_t mt = n48x_stat_mtime_ns(&sst);
        const int64_t mmt = n48x_stat_mtime_ns(&mst);
        if (mmt > mt) mt = mmt;
        out->gen = 0;
        out->spv = spvBuf; out->spvLen = sl;
        out->meta = metaBuf; out->metaLen = ml;
        out->mtimeNs = mt;
    } else {
        free(spvBuf); free(metaBuf);
    }
    return N48X_READ_OK;
}

// Acquires Level-1 version LOCK_SH -> Level-2 <sha>.lock LOCK_SH with bounded timeoutMs and reads a complete same-gen pair atomically.
static inline int n48x_user_cache_read_pair_timed(const char *dir, const char *sha, int timeoutMs, n48x_cache_pair_t *out, char *why, size_t whyn) {
    if (out) memset(out, 0, sizeof *out);
    if (why && whyn) why[0] = 0;
    if (!dir || !dir[0] || !n48x_sha_ok(sha)) return N48X_READ_MISS;
    if (n48xm_is(dir)) {
        char sn[N48XM_NAME_MAX], mn[N48XM_NAME_MAX];
        const void *sp = NULL, *mp = NULL; size_t sl = 0, ml = 0;
        if (!n48xm_name(sn, sizeof sn, sha, N48X_EXT_SPV) || !n48xm_name(mn, sizeof mn, sha, N48X_EXT_META) ||
            !n48xm_get(n48xm_shared(), sn, &sp, &sl) || !n48xm_get(n48xm_shared(), mn, &mp, &ml) || !sl || !ml)
            return N48X_READ_MISS;
        if (!n48_spv_valid((const uint8_t *)sp, sl, why, whyn) || !n48x_meta_json_valid((const uint8_t *)mp, ml, why, whyn))
            return N48X_READ_CORRUPT;
        if (out) {
            uint8_t *sc = (uint8_t *)malloc(sl), *mc = (uint8_t *)malloc(ml);
            if (!sc || !mc) { free(sc); free(mc); return N48X_READ_MISS; }
            memcpy(sc, sp, sl); memcpy(mc, mp, ml);
            out->gen = 1; out->spv = sc; out->spvLen = sl; out->meta = mc; out->metaLen = ml; out->mtimeNs = 1;
        }
        return N48X_READ_OK;
    }
    struct stat dst;
    if (lstat(dir, &dst) != 0 || !S_ISDIR(dst.st_mode) || S_ISLNK(dst.st_mode)) return N48X_READ_MISS;
    const int klock = n48x_key_lock_mode(dir, sha, 1, timeoutMs);
    if (klock < 0) {
        if (errno == EWOULDBLOCK || errno == EAGAIN || errno == ETIMEDOUT) {
            if (why && whyn) snprintf(why, whyn, "user cache lock contended");
            return N48X_READ_CONTENDED;
        }
        return N48X_READ_MISS;
    }
    const int rc = n48x_user_cache_read_pair_locked(dir, sha, out, why, whyn);
    n48x_key_unlock(klock);
    return rc;
}
static inline int n48x_user_cache_read_pair(const char *dir, const char *sha, n48x_cache_pair_t *out, char *why, size_t whyn) {
    return n48x_user_cache_read_pair_timed(dir, sha, N48X_FG_LOCK_TIMEOUT_MS, out, why, whyn);
}

// Lightweight same-generation metadata probe for hot-swap polling / sync-wait on user cache (checks .crash absent + pair completeness under LOCK_SH).
static inline int n48x_user_cache_probe_pair(const char *dir, const char *sha, int wantSpv, uint64_t *sizeOut, int64_t *mtimeNsOut) {
    if (sizeOut) *sizeOut = 0;
    if (mtimeNsOut) *mtimeNsOut = 0;
    if (!dir || !dir[0] || !n48x_sha_ok(sha)) return 0;
    if (n48xm_is(dir)) {
        char sn[N48XM_NAME_MAX], mn[N48XM_NAME_MAX];
        const void *sp = NULL, *mp = NULL; size_t sl = 0, ml = 0;
        if (!n48xm_name(sn, sizeof sn, sha, N48X_EXT_SPV) || !n48xm_name(mn, sizeof mn, sha, N48X_EXT_META) ||
            !n48xm_get(n48xm_shared(), sn, &sp, &sl) || !n48xm_get(n48xm_shared(), mn, &mp, &ml) || !sl || !ml) return 0;
        if (sizeOut) *sizeOut = (uint64_t)(wantSpv ? sl : ml);
        if (mtimeNsOut) *mtimeNsOut = 1;
        return 1;
    }
    struct stat dst;
    if (lstat(dir, &dst) != 0 || !S_ISDIR(dst.st_mode) || S_ISLNK(dst.st_mode)) return 0;
    const int klock = n48x_key_lock_mode(dir, sha, 1, N48X_FG_LOCK_TIMEOUT_MS);
    if (klock < 0) return 0;
    int ok = 0;
    char crashP[N48X_PATH_MAX], pubP[N48X_PATH_MAX]; struct stat cst;
    if (n48x_file_path(crashP, sizeof crashP, dir, sha, N48X_EXT_CRASH) &&
        n48x_file_path(pubP, sizeof pubP, dir, sha, N48X_EXT_PUB) &&
        lstat(crashP, &cst) != 0) {
        n48x_pub_t pub; struct stat pst;
        const int pr = n48x_parse_pub_file(pubP, &pub, &pst);
        if (pr == 1) {
            char gm[N48X_PATH_MAX], gs[N48X_PATH_MAX]; struct stat mst, sst;
            if (n48x_gen_file_path(gm, sizeof gm, dir, sha, pub.gen, N48X_EXT_META) &&
                n48x_gen_file_path(gs, sizeof gs, dir, sha, pub.gen, N48X_EXT_SPV) &&
                lstat(gm, &mst) == 0 && S_ISREG(mst.st_mode) && (uint64_t)mst.st_size == pub.meta_len &&
                lstat(gs, &sst) == 0 && S_ISREG(sst.st_mode) && (uint64_t)sst.st_size == pub.spv_len) {
                int64_t mt = n48x_stat_mtime_ns(&pst);
                const int64_t smt = n48x_stat_mtime_ns(&sst), mmt = n48x_stat_mtime_ns(&mst);
                if (smt > mt) mt = smt;
                if (mmt > mt) mt = mmt;
                if (sizeOut) *sizeOut = wantSpv ? pub.spv_len : pub.meta_len;
                if (mtimeNsOut) *mtimeNsOut = mt;
                ok = 1;
            }
        } else if (pr == 0) {
            char mp[N48X_PATH_MAX], sp[N48X_PATH_MAX]; struct stat mst, sst;
            if (n48x_file_path(mp, sizeof mp, dir, sha, N48X_EXT_META) &&
                n48x_file_path(sp, sizeof sp, dir, sha, N48X_EXT_SPV) &&
                lstat(mp, &mst) == 0 && S_ISREG(mst.st_mode) && n48x_meta_size_ok((size_t)mst.st_size) &&
                lstat(sp, &sst) == 0 && S_ISREG(sst.st_mode) && n48x_spv_size_ok((size_t)sst.st_size)) {
                int64_t mt = n48x_stat_mtime_ns(&sst);
                const int64_t mmt = n48x_stat_mtime_ns(&mst);
                if (mmt > mt) mt = mmt;
                if (sizeOut) *sizeOut = (uint64_t)(wantSpv ? sst.st_size : mst.st_size);
                if (mtimeNsOut) *mtimeNsOut = mt;
                ok = 1;
            }
        }
    }
    n48x_key_unlock(klock);
    return ok;
}

// True iff a complete, non-quarantined, valid pair is already landed in dir (caller ALREADY holds <sha>.lock!).
static inline int n48x_pair_landed_locked(const char *dir, const char *sha) {
    return n48x_user_cache_read_pair_locked(dir, sha, NULL, NULL, 0) == N48X_READ_OK;
}
// True iff a complete, non-quarantined, valid pair is already landed in dir (acquires LOCK_SH).
static inline int n48x_pair_landed(const char *dir, const char *sha) {
    return n48x_user_cache_read_pair_timed(dir, sha, -1, NULL, NULL, 0) == N48X_READ_OK;
}

static inline int n48x_parse_gen_suffix(const char *ext, uint64_t *genOut) {
    if (genOut) *genOut = 0;
    if (!ext || ext[0] != '.' || ext[1] != 'g') return 0;
    const char *p = ext + 2;
    uint64_t g = 0;
    if (!n48x_parse_u64_dec(p, &p, &g, 0)) return 0;
    if (strcmp(p, N48X_EXT_SPV) != 0 && strcmp(p, N48X_EXT_META) != 0) return 0;
    if (genOut) *genOut = g;
    return 1;
}
// O(1) direct regular-file unlink with exact byte accounting (ZERO readdir calls).
static inline void n48x_unlink_reg_sized(const char *path, uint64_t *removedBytesAcc) {
    struct stat st;
    if (lstat(path, &st) == 0 && S_ISREG(st.st_mode)) {
        if (unlink(path) == 0 && removedBytesAcc) *removedBytesAcc += (uint64_t)st.st_size;
    }
}

#define N48X_RV_STAGE_BEFORE_TRANSLATE    1
#define N48X_RV_STAGE_MID_TRANSLATE       2
#define N48X_RV_STAGE_PRE_PUBLISH         3
#define N48X_RV_STAGE_AFTER_META          4
#define N48X_RV_STAGE_AFTER_SPV           5
#define N48X_RV_STAGE_BEFORE_UNQUARANTINE 6

#ifdef N48X_TESTHOOKS
#define N48X_HOOK_AFTER_GEN_META()  do { const char *h_ = getenv("N48X_TEST_EXIT_AFTER_GEN_META"); if (h_ && h_[0] == '1') _exit(81); } while (0)
#define N48X_HOOK_AFTER_GEN_SPV()   do { const char *h_ = getenv("N48X_TEST_EXIT_AFTER_GEN_SPV"); if (h_ && h_[0] == '1') _exit(82); } while (0)
#define N48X_HOOK_AFTER_PUB_SWAP()  do { const char *h_ = getenv("N48X_TEST_EXIT_AFTER_SPV"); if (h_ && h_[0] == '1') _exit(79); } while (0)
#else
#define N48X_HOOK_AFTER_GEN_META()  do { } while (0)
#define N48X_HOOK_AFTER_GEN_SPV()   do { } while (0)
#define N48X_HOOK_AFTER_PUB_SWAP()  do { } while (0)
#endif

static inline void n48x_retry_reset_locked(const char *dir, const char *sha);
static inline void n48x_unlink_dead_inflight_locked(const char *inflPath);

// O(1) unified atomic same-generation publisher (CALLER ALREADY HOLDS Level-1 version LOCK_SH -> Level-2 <sha>.lock LOCK_EX!).
// Performs ZERO full-directory readdir scans and ZERO duplicate bare-file writes:
//   1. Reads prev_gen and prev_pub_bytes directly from <sha>.pub in O(1).
//   2. Refuses stale generation overwrite (when checkBaseGen != 0 && prev_gen > expectedBaseGen).
//   3. Writes ONLY canonical <sha>.g<nextGen>.meta.json -> <sha>.g<nextGen>.spv -> atomic <sha>.pub.
//   4. Lifts .crash (if liftQuarantine), clears .fail/.retry, and directly unlinks ONLY the exact previous
//      generation pair <sha>.g<prev_gen>.{meta.json,spv} (and legacy bare <sha>.{meta.json,spv} once on upgrade).
//   5. Reports exact net disk-byte delta (*deltaBytesOut = written_bytes - replaced_and_unlinked_bytes).
// Rare crash-orphan .g<M>.* files from interrupted publishes are reclaimed by budgeted sweep during trim passes.
static inline int n48x_publish_pair_locked_ex(const char *dir, const char *sha,
                                              const uint8_t *meta, size_t metaLen,
                                              const uint8_t *spv, size_t spvLen,
                                              uint64_t expectedBaseGen, int checkBaseGen,
                                              int liftQuarantine, int fireRvHooks,
                                              uint64_t *genOut, int64_t *deltaBytesOut,
                                              char *why, size_t whyn) {
    if (genOut) *genOut = 0;
    if (deltaBytesOut) *deltaBytesOut = 0;
    if (!dir || !dir[0] || !n48x_sha_ok(sha) || !meta || !spv || !n48x_meta_size_ok(metaLen) || !n48x_spv_size_ok(spvLen)) {
        if (why && whyn) snprintf(why, whyn, "invalid publish arguments or caps");
        return N48X_E_IO;
    }
    if (!n48_spv_valid(spv, spvLen, why, whyn) || !n48x_meta_json_valid(meta, metaLen, why, whyn)) return N48X_E_REFUSED;

    char crashP[N48X_PATH_MAX], failP[N48X_PATH_MAX], inflP[N48X_PATH_MAX], pubP[N48X_PATH_MAX], cMeta[N48X_PATH_MAX], cSpv[N48X_PATH_MAX];
    if (!n48x_file_path(crashP, sizeof crashP, dir, sha, N48X_EXT_CRASH) ||
        !n48x_file_path(failP, sizeof failP, dir, sha, N48X_EXT_FAIL) ||
        !n48x_file_path(inflP, sizeof inflP, dir, sha, N48X_EXT_INFLIGHT) ||
        !n48x_file_path(pubP, sizeof pubP, dir, sha, N48X_EXT_PUB) ||
        !n48x_file_path(cMeta, sizeof cMeta, dir, sha, N48X_EXT_META) ||
        !n48x_file_path(cSpv, sizeof cSpv, dir, sha, N48X_EXT_SPV)) return N48X_E_IO;

    if (!liftQuarantine && n48x_exists(crashP)) {
        if (why && whyn) snprintf(why, whyn, "stopped automatic retries for this shader under this key (.crash)");
        return N48X_E_SKIP_CRASH;
    }

    // O(1) current-generation lookup directly from <sha>.pub (0 readdir calls).
    n48x_pub_t curPub; struct stat curPubSt; memset(&curPubSt, 0, sizeof curPubSt);
    const int pr = n48x_parse_pub_file(pubP, &curPub, &curPubSt);
    uint64_t prevPubBytes = 0;
    if (pr == 1) {
        prevPubBytes = (uint64_t)curPubSt.st_size;
    } else if (pr < 0) {
        struct stat rawPst;
        if (lstat(pubP, &rawPst) == 0 && S_ISREG(rawPst.st_mode)) prevPubBytes = (uint64_t)rawPst.st_size;
    }
    const uint64_t prevGen = (pr == 1) ? curPub.gen : 0;
    if (checkBaseGen && prevGen > expectedBaseGen) {
        if (why && whyn) snprintf(why, whyn, "stale generation: published gen %llu is newer than base gen %llu",
                                  (unsigned long long)prevGen, (unsigned long long)expectedBaseGen);
        return N48X_E_STALE_GEN;
    }
    const uint64_t nextGen = prevGen + 1ull;
    if (nextGen == 0) return N48X_E_IO;

    char gMeta[N48X_PATH_MAX], gSpv[N48X_PATH_MAX];
    if (!n48x_gen_file_path(gMeta, sizeof gMeta, dir, sha, nextGen, N48X_EXT_META) ||
        !n48x_gen_file_path(gSpv, sizeof gSpv, dir, sha, nextGen, N48X_EXT_SPV)) return N48X_E_IO;

    // Account for any unpublished crash-orphan files at nextGen that atomic rename will replace (O(1) lstat).
    uint64_t removedBytes = prevPubBytes;
    {
        struct stat ost;
        if (lstat(gMeta, &ost) == 0 && S_ISREG(ost.st_mode)) removedBytes += (uint64_t)ost.st_size;
        if (lstat(gSpv, &ost) == 0 && S_ISREG(ost.st_mode)) removedBytes += (uint64_t)ost.st_size;
    }

    char spvSha[65], metaSha[65];
    n48x_sha256_hex(spv, spvLen, spvSha);
    n48x_sha256_hex(meta, metaLen, metaSha);

    if (n48x_write_atomic(gMeta, meta, metaLen) != 0) {
        if (why && whyn) snprintf(why, whyn, "cannot write the meta file");
        return N48X_E_IO;
    }
    N48X_HOOK_AFTER_GEN_META();
    if (fireRvHooks) n48x_fire_rv_hook(N48X_RV_STAGE_AFTER_META);

    if (n48x_write_atomic(gSpv, spv, spvLen) != 0) {
        (void)unlink(gMeta);
        if (why && whyn) snprintf(why, whyn, "cannot write the spv file");
        return N48X_E_IO;
    }
    N48X_HOOK_AFTER_GEN_SPV();
    if (fireRvHooks) n48x_fire_rv_hook(N48X_RV_STAGE_AFTER_SPV);

    char pubLine[N48X_MARKER_BUF];
    const int pl = snprintf(pubLine, sizeof pubLine, "v1 %llu %s %s %zu %zu\n",
                            (unsigned long long)nextGen, spvSha, metaSha, spvLen, metaLen);
    if (pl <= 0 || (size_t)pl >= sizeof pubLine || n48x_write_atomic(pubP, pubLine, (size_t)pl) != 0) {
        (void)unlink(gSpv); (void)unlink(gMeta);
        if (why && whyn) snprintf(why, whyn, "cannot publish generation manifest");
        return N48X_E_IO;
    }

    if (fireRvHooks) n48x_fire_rv_hook(N48X_RV_STAGE_BEFORE_UNQUARANTINE);

    // Commit complete under held LOCK_EX: lift quarantine (if reverify), clear .fail/.retry, and directly unlink ONLY
    // the superseded generation files (plus legacy bare files once on upgrade) — ZERO readdir calls!
    if (liftQuarantine) (void)unlink(crashP);
    n48x_unlink_reg_sized(failP, &removedBytes);
    if (!liftQuarantine) N48X_HOOK_AFTER_PUB_SWAP();
    n48x_retry_reset_locked(dir, sha);
    if (liftQuarantine) n48x_unlink_dead_inflight_locked(inflP);

    if (prevGen > 0 && prevGen != nextGen) {
        char oldMeta[N48X_PATH_MAX], oldSpv[N48X_PATH_MAX];
        if (n48x_gen_file_path(oldMeta, sizeof oldMeta, dir, sha, prevGen, N48X_EXT_META))
            n48x_unlink_reg_sized(oldMeta, &removedBytes);
        if (n48x_gen_file_path(oldSpv, sizeof oldSpv, dir, sha, prevGen, N48X_EXT_SPV))
            n48x_unlink_reg_sized(oldSpv, &removedBytes);
    }
    if (prevGen == 0 || liftQuarantine) {
        n48x_unlink_reg_sized(cMeta, &removedBytes);
        n48x_unlink_reg_sized(cSpv, &removedBytes);
    }

    const uint64_t writtenBytes = (uint64_t)metaLen + (uint64_t)spvLen + (uint64_t)pl;
    if (deltaBytesOut) *deltaBytesOut = (int64_t)writtenBytes - (int64_t)removedBytes;
    if (genOut) *genOut = nextGen;
    return N48X_OK;
}
static inline int n48x_publish_pair_locked(const char *dir, const char *sha,
                                           const uint8_t *meta, size_t metaLen,
                                           const uint8_t *spv, size_t spvLen,
                                           uint64_t expectedBaseGen, int checkBaseGen,
                                           int liftQuarantine, int fireRvHooks,
                                           uint64_t *genOut, char *why, size_t whyn) {
    return n48x_publish_pair_locked_ex(dir, sha, meta, metaLen, spv, spvLen,
                                       expectedBaseGen, checkBaseGen, liftQuarantine, fireRvHooks,
                                       genOut, NULL, why, whyn);
}

static inline void n48x_retry_reset_locked(const char *dir, const char *sha) {
    char rp[N48X_PATH_MAX];
    if (n48x_file_path(rp, sizeof rp, dir, sha, N48X_EXT_RETRY)) (void)unlink(rp);
}
static inline void n48x_unlink_dead_inflight_locked(const char *inflPath) {
    struct stat st;
    if (lstat(inflPath, &st) != 0 || !S_ISREG(st.st_mode)) return;
    const int fd = open(inflPath, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return;
    if (flock(fd, LOCK_EX | LOCK_NB) == 0) {
        (void)unlink(inflPath);
        (void)flock(fd, LOCK_UN);
    }
    close(fd);
}

#ifdef N48X_TESTHOOKS
#define N48X_HOOK_AFTER_RETRY_WRITE() do { const char *h_ = getenv("N48X_TEST_SKIP_UNLINK_AFTER_RETRY"); if (h_ && h_[0] == '1') return N48X_PL_SKIP_BACKOFF; } while (0)
#define N48X_HOOK_EMPTY_INFLIGHT()    do { const char *h_ = getenv("N48X_TEST_EXIT_EMPTY_INFLIGHT"); if (h_ && h_[0] == '1') _exit(78); } while (0)
#else
#define N48X_HOOK_AFTER_RETRY_WRITE() do { } while (0)
#define N48X_HOOK_EMPTY_INFLIGHT()    do { } while (0)
#endif

// Re-reads disk state under held <sha>.lock and advances dead .inflight -> .retry (backoff) -> .crash idempotently.
static inline int n48x_probe_locked(const char *dir, const char *sha, int *landedOut) {
    if (landedOut) *landedOut = 0;
    char crash[N48X_PATH_MAX], fail[N48X_PATH_MAX], infl[N48X_PATH_MAX], retry[N48X_PATH_MAX];
    if (!n48x_file_path(crash, sizeof crash, dir, sha, N48X_EXT_CRASH) ||
        !n48x_file_path(fail, sizeof fail, dir, sha, N48X_EXT_FAIL) ||
        !n48x_file_path(infl, sizeof infl, dir, sha, N48X_EXT_INFLIGHT) ||
        !n48x_file_path(retry, sizeof retry, dir, sha, N48X_EXT_RETRY)) return N48X_PL_SKIP_CRASH;

    struct stat cst;
    if (lstat(crash, &cst) == 0) {
        if (S_ISREG(cst.st_mode)) {
            n48x_unlink_dead_inflight_locked(infl);
            (void)unlink(retry);
        }
        return N48X_PL_SKIP_CRASH;
    }
    if (n48x_pair_landed_locked(dir, sha)) {
        if (landedOut) *landedOut = 1;
        n48x_unlink_dead_inflight_locked(infl);
        (void)unlink(retry);
        (void)unlink(fail);   // keep .spv and .fail strictly distinct
        return N48X_PL_TRANSLATE;
    }

    struct stat ist;
    if (lstat(infl, &ist) == 0) {
        if (!S_ISREG(ist.st_mode)) return N48X_PL_SKIP_BACKOFF;
        const int lfd = open(infl, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
        if (lfd < 0) return errno == ENOENT ? N48X_PL_TRANSLATE : N48X_PL_SKIP_BACKOFF;
        if (flock(lfd, LOCK_EX | LOCK_NB) != 0) {
            const int e = errno;
            close(lfd);
            return (e == EWOULDBLOCK || e == EAGAIN) ? N48X_PL_SKIP_LIVE : N48X_PL_SKIP_BACKOFF;
        }
        struct stat fst;
        const int okStat = (fstat(lfd, &fst) == 0 && S_ISREG(fst.st_mode));
        char ibuf[N48X_MARKER_BUF]; size_t ilen = 0;
        const int irr = okStat ? n48x_read_line_strict(lfd, ibuf, &ilen) : -1;
        (void)flock(lfd, LOCK_UN);
        close(lfd);
        if (!okStat || irr == -1) return N48X_PL_SKIP_BACKOFF;

        long pid = -1;
        char tok[N48X_TOK_MAX]; tok[0] = 0;
        int ikind = (irr == 0) ? n48x_parse_inflight_line(ibuf, &pid, tok) : 0;
        if (ikind == 1) {   // legacy "<pid>\n" without flock: check pid liveness
            if (n48x_pid_alive(pid)) return N48X_PL_SKIP_LIVE;
            snprintf(tok, sizeof tok, "legacy:%llu:%llu:%lld:%ld",
                     (unsigned long long)fst.st_dev, (unsigned long long)fst.st_ino,
                     (long long)fst.st_mtimespec.tv_sec, (long)fst.st_mtimespec.tv_nsec);
        } else if (ikind == 0) {   // empty (0 B) or truncated / half-written / malformed .inflight whose writer holds no flock
            snprintf(tok, sizeof tok, "incomplete:%llu:%llu:%lld:%lld:%ld",
                     (unsigned long long)fst.st_dev, (unsigned long long)fst.st_ino, (long long)fst.st_size,
                     (long long)fst.st_mtimespec.tv_sec, (long)fst.st_mtimespec.tv_nsec);
        }
        // ikind == 2: v3 "<pid> <tok>\n" ALWAYS holds flock while alive; acquiring flock above proves the holder died (immune to PID reuse).

        // Re-check if .fail or .spv+.meta.json already landed right before termination: do not miscount as unexplained termination.
        if (n48x_pair_landed_locked(dir, sha)) {
            if (landedOut) *landedOut = 1;
            (void)unlink(infl);
            (void)unlink(retry);
            (void)unlink(fail);
            return N48X_PL_TRANSLATE;
        }
        struct stat flst;
        if (lstat(fail, &flst) == 0) {
            if (!S_ISREG(flst.st_mode)) return N48X_PL_SKIP_BACKOFF;
            (void)unlink(infl);
            (void)unlink(retry);
            return N48X_PL_SKIP_FAIL;
        }

        int tries = 0; int64_t until = 0; char lastTok[N48X_TOK_MAX]; struct stat rst;
        const int rkind = n48x_parse_retry_file(retry, &tries, &until, lastTok, &rst);
        const int64_t now = n48x_now_sec();   // death_basis = first_claim_sec (never .inflight creation mtime)
        char rbuf[N48X_MARKER_BUF];

        if (rkind == -1) return N48X_PL_SKIP_BACKOFF;
        if (rkind == 0) {
            const int nw = snprintf(rbuf, sizeof rbuf, "v3 1 %lld %s\n", (long long)(now + N48X_BACKOFF_1_SEC), tok);
            if (nw <= 0 || (size_t)nw >= sizeof rbuf || n48x_write_atomic(retry, rbuf, (size_t)nw) != 0) return N48X_PL_SKIP_BACKOFF;
            N48X_HOOK_AFTER_RETRY_WRITE();
            (void)unlink(infl);
            return N48X_PL_SKIP_BACKOFF;
        }
        if (rkind == 1) {
            if (strcmp(lastTok, tok) == 0) {   // idempotent replay: .retry was written before .inflight unlink completed
                (void)unlink(infl);
                return (now < until) ? N48X_PL_SKIP_BACKOFF : N48X_PL_TRANSLATE;
            }
            if (tries == 1) {
                const int nw = snprintf(rbuf, sizeof rbuf, "v3 2 %lld %s\n", (long long)(now + N48X_BACKOFF_2_SEC), tok);
                if (nw <= 0 || (size_t)nw >= sizeof rbuf || n48x_write_atomic(retry, rbuf, (size_t)nw) != 0) return N48X_PL_SKIP_BACKOFF;
                N48X_HOOK_AFTER_RETRY_WRITE();
                (void)unlink(infl);
                return N48X_PL_SKIP_BACKOFF;
            }
            const int nw = snprintf(rbuf, sizeof rbuf, "%s\n", N48X_CRASH_MSG_3TOK);
            if (nw > 0 && (size_t)nw < sizeof rbuf && n48x_write_atomic(crash, rbuf, (size_t)nw) == 0) {
                (void)unlink(infl);
                (void)unlink(retry);
            }
            return N48X_PL_PROMOTE_THEN_SKIP;
        }
        if (rkind == 2) {   // legacy headerless .retry lacks token count evidence: record distinct legacy reason
            const int nw = snprintf(rbuf, sizeof rbuf, "%s\n", N48X_CRASH_MSG_LEGACY);
            if (nw > 0 && (size_t)nw < sizeof rbuf && n48x_write_atomic(crash, rbuf, (size_t)nw) == 0) {
                (void)unlink(infl);
                (void)unlink(retry);
            }
            return N48X_PL_PROMOTE_THEN_SKIP;
        }
        // rkind == 3: truncated / half-written / corrupt .retry alongside dead .inflight -> temporary backoff, never unverified .crash
        {
            const int nw = snprintf(rbuf, sizeof rbuf, "v3 2 %lld %s\n", (long long)(now + N48X_BACKOFF_2_SEC), tok);
            if (nw > 0 && (size_t)nw < sizeof rbuf && n48x_write_atomic(retry, rbuf, (size_t)nw) == 0) {
                N48X_HOOK_AFTER_RETRY_WRITE();
                (void)unlink(infl);
            }
            return N48X_PL_SKIP_BACKOFF;
        }
    }

    struct stat flst;
    if (lstat(fail, &flst) == 0) {
        if (!S_ISREG(flst.st_mode)) return N48X_PL_SKIP_BACKOFF;
        (void)unlink(retry);
        return N48X_PL_SKIP_FAIL;
    }

    int tries = 0; int64_t until = 0; char lastTok[N48X_TOK_MAX]; struct stat rst;
    const int rkind = n48x_parse_retry_file(retry, &tries, &until, lastTok, &rst);
    if (rkind == -1) return N48X_PL_SKIP_BACKOFF;
    if (rkind == 1) return (n48x_now_sec() < until) ? N48X_PL_SKIP_BACKOFF : N48X_PL_TRANSLATE;
    if (rkind == 2) return N48X_PL_TRANSLATE;   // legacy .retry with no active .inflight: allow its retry
    if (rkind == 3) {   // truncated / empty / malformed .retry -> temporary backoff with bounded self-heal
        const int64_t now = n48x_now_sec();
        char rbuf[N48X_MARKER_BUF];
        const int nw = snprintf(rbuf, sizeof rbuf, "v3 2 %lld malformed:%llu:%llu:%lld:%lld:%ld\n",
                                (long long)(now + N48X_BACKOFF_2_SEC),
                                (unsigned long long)rst.st_dev, (unsigned long long)rst.st_ino, (long long)rst.st_size,
                                (long long)rst.st_mtimespec.tv_sec, (long)rst.st_mtimespec.tv_nsec);
        if (nw > 0 && (size_t)nw < sizeof rbuf) (void)n48x_write_atomic(retry, rbuf, (size_t)nw);
        return N48X_PL_SKIP_BACKOFF;
    }
    return N48X_PL_TRANSLATE;
}

// One sha's state in dir -> plan under persistent <sha>.lock.
static inline int n48x_probe(const char *dir, const char *sha) {
    char crash[N48X_PATH_MAX], fail[N48X_PATH_MAX], infl[N48X_PATH_MAX];
    if (!n48x_file_path(crash, sizeof crash, dir, sha, N48X_EXT_CRASH) ||
        !n48x_file_path(fail, sizeof fail, dir, sha, N48X_EXT_FAIL) ||
        !n48x_file_path(infl, sizeof infl, dir, sha, N48X_EXT_INFLIGHT)) return N48X_PL_SKIP_CRASH;   // unusable names: never translate
    const int klock = n48x_key_lock(dir, sha);
    if (klock < 0) return N48X_PL_SKIP_BACKOFF;
    const int plan = n48x_probe_locked(dir, sha, NULL);
    n48x_key_unlock(klock);
    return plan;
}

static inline void n48x_cleanup_slot_token(const char *dir, const char *sha, const char *myTok, int fdToClose, int verFdToClose) {
    const int klock = n48x_key_lock(dir, sha);
    if (klock >= 0) {
        char infl[N48X_PATH_MAX];
        if (n48x_file_path(infl, sizeof infl, dir, sha, N48X_EXT_INFLIGHT)) {
            const int rfd = open(infl, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
            if (rfd >= 0) {
                char b[N48X_MARKER_BUF], diskTok[N48X_TOK_MAX]; long pid = -1;
                if (n48x_read_line_strict(rfd, b, NULL) == 0) {
                    const int k = n48x_parse_inflight_line(b, &pid, diskTok);
                    if (myTok && myTok[0]) {
                        if (k == 2 && strcmp(diskTok, myTok) == 0) (void)unlink(infl);
                    } else if (k == 1 && pid == (long)getpid()) {
                        (void)unlink(infl);
                    }
                }
                close(rfd);
            }
        }
        if (fdToClose >= 0) { (void)flock(fdToClose, LOCK_UN); (void)close(fdToClose); fdToClose = -1; }
        n48x_key_unlock(klock);
    }
    if (fdToClose >= 0) { (void)flock(fdToClose, LOCK_UN); (void)close(fdToClose); }
    n48x_ver_unlock(verFdToClose);
}

static inline void n48x_atfork_child(void) {
    pthread_mutex_init(&n48x_pstate.mu, NULL);
    pthread_mutex_init(&n48x_pstate.trim_mu, NULL);
    n48x_pstate.trim_dir[0] = 0;
    n48x_pstate.trim_total = 0;
    n48x_pstate.trim_ops = 0;
    n48x_pstate.trim_valid = 0;
    n48x_pstate.seq = 0;
    n48x_pstate.proc_start_ns = 0;
    for (size_t i = 0; i < N48X_ACTIVE_SLOTS; i++) {
        if (n48x_pstate.slots[i].used) {
            if (n48x_pstate.slots[i].fd >= 0) close(n48x_pstate.slots[i].fd);
            if (n48x_pstate.slots[i].ver_fd >= 0) close(n48x_pstate.slots[i].ver_fd);
        }
        memset(&n48x_pstate.slots[i], 0, sizeof n48x_pstate.slots[i]);
        n48x_pstate.slots[i].fd = -1;
        n48x_pstate.slots[i].ver_fd = -1;
    }
    for (size_t i = 0; i < N48X_KLOCK_SLOTS; i++) {
        if (n48x_pstate.klocks[i].used && n48x_pstate.klocks[i].ver_fd >= 0)
            close(n48x_pstate.klocks[i].ver_fd);
        memset(&n48x_pstate.klocks[i], 0, sizeof n48x_pstate.klocks[i]);
        n48x_pstate.klocks[i].key_fd = -1;
        n48x_pstate.klocks[i].ver_fd = -1;
    }
}
static inline void n48x_atexit_cleanup(void) {
    const pid_t me = getpid();
    for (;;) {
        n48x_active_marker_t snap; memset(&snap, 0, sizeof snap); snap.fd = -1; snap.ver_fd = -1;
        int found = 0;
        pthread_mutex_lock(&n48x_pstate.mu);
        for (size_t i = 0; i < N48X_ACTIVE_SLOTS; i++) {
            if (n48x_pstate.slots[i].used && n48x_pstate.slots[i].owner_pid == me) {
                snap = n48x_pstate.slots[i];
                n48x_pstate.slots[i].used = 0;
                n48x_pstate.slots[i].fd = -1;
                n48x_pstate.slots[i].ver_fd = -1;
                found = 1;
                break;
            }
        }
        pthread_mutex_unlock(&n48x_pstate.mu);
        if (!found) break;
        n48x_cleanup_slot_token(snap.dir, snap.sha, snap.tok, snap.fd, snap.ver_fd);
    }
}
static inline void n48x_next_token(char out[N48X_TOK_MAX]) {
    n48x_ensure_hooks();
    pthread_mutex_lock(&n48x_pstate.mu);
    if (n48x_pstate.proc_start_ns == 0) {
        struct timespec ts;
        if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0)
            n48x_pstate.proc_start_ns = (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
        else
            n48x_pstate.proc_start_ns = (uint64_t)time(NULL) * 1000000000ull + 1ull;
        if (n48x_pstate.proc_start_ns == 0) n48x_pstate.proc_start_ns = 1ull;
    }
    const uint64_t sq = ++n48x_pstate.seq;
    const uint64_t stns = n48x_pstate.proc_start_ns;
    pthread_mutex_unlock(&n48x_pstate.mu);
    snprintf(out, N48X_TOK_MAX, "%d:%llu:%llu", (int)getpid(), (unsigned long long)stns, (unsigned long long)sq);
}

// Atomically re-reads disk state under version LOCK_SH -> <sha>.lock LOCK_EX, creates <sha>.inflight (mode 0600) holding "<pid> <tok>\n",
// retains flock(LOCK_EX|LOCK_NB) on .inflight AND retains enclosing version LOCK_SH while translating.
// Returns: 0 = created, 1 = live holder already active, 2 = .spv+.meta.json already landed, 3 = SKIP_BACKOFF, 4 = SKIP_CRASH, 5 = SKIP_FAIL, -1 = error.
static inline int n48x_marker_create_ex(const char *dir, const char *sha, char tokOut[N48X_TOK_MAX]) {
    if (tokOut) tokOut[0] = 0;
    char infl[N48X_PATH_MAX];
    if (!n48x_file_path(infl, sizeof infl, dir, sha, N48X_EXT_INFLIGHT)) return -1;
    int markerVerFd = -1;
    char vpar[N48X_PATH_MAX], vkey[17];
    if (n48x_split_ver_dir(dir, vpar, vkey)) {
        markerVerFd = n48x_ver_lock_sh(vpar, vkey);
        if (markerVerFd < 0) return -1;
    }
    const int klock = n48x_key_lock(dir, sha);
    if (klock < 0) { n48x_ver_unlock(markerVerFd); return -1; }
    int landed = 0;
    const int plan = n48x_probe_locked(dir, sha, &landed);
    if (landed) { n48x_key_unlock(klock); n48x_ver_unlock(markerVerFd); return 2; }
    if (plan == N48X_PL_SKIP_LIVE) { n48x_key_unlock(klock); n48x_ver_unlock(markerVerFd); return 1; }
    if (plan == N48X_PL_SKIP_BACKOFF) { n48x_key_unlock(klock); n48x_ver_unlock(markerVerFd); return 3; }
    if (plan == N48X_PL_SKIP_CRASH || plan == N48X_PL_PROMOTE_THEN_SKIP) { n48x_key_unlock(klock); n48x_ver_unlock(markerVerFd); return 4; }
    if (plan == N48X_PL_SKIP_FAIL) { n48x_key_unlock(klock); n48x_ver_unlock(markerVerFd); return 5; }

    char tok[N48X_TOK_MAX];
    n48x_next_token(tok);
    pthread_mutex_lock(&n48x_pstate.mu);
    int slotIdx = -1;
    for (size_t i = 0; i < N48X_ACTIVE_SLOTS; i++) if (!n48x_pstate.slots[i].used) { slotIdx = (int)i; break; }
    if (slotIdx >= 0) {
        n48x_pstate.slots[slotIdx].used = 1;
        n48x_pstate.slots[slotIdx].fd = -1;
        n48x_pstate.slots[slotIdx].ver_fd = -1;
        n48x_pstate.slots[slotIdx].owner_pid = 0;
    }
    pthread_mutex_unlock(&n48x_pstate.mu);
    if (slotIdx < 0) { n48x_key_unlock(klock); n48x_ver_unlock(markerVerFd); return -1; }

    int fd = open(infl, O_RDWR | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0 && errno == ENOENT && n48x_mkdir_checked(dir) == 0)
        fd = open(infl, O_RDWR | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) {
        const int e = errno;
        pthread_mutex_lock(&n48x_pstate.mu); n48x_pstate.slots[slotIdx].used = 0; pthread_mutex_unlock(&n48x_pstate.mu);
        n48x_key_unlock(klock);
        n48x_ver_unlock(markerVerFd);
        return e == EEXIST ? 1 : -1;
    }
    if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
        (void)unlink(infl);
        close(fd);
        pthread_mutex_lock(&n48x_pstate.mu); n48x_pstate.slots[slotIdx].used = 0; pthread_mutex_unlock(&n48x_pstate.mu);
        n48x_key_unlock(klock);
        n48x_ver_unlock(markerVerFd);
        return -1;
    }
    N48X_HOOK_EMPTY_INFLIGHT();
    char b[N48X_MARKER_BUF];
    const int n = snprintf(b, sizeof b, "%d %s\n", (int)getpid(), tok);
    int ok = (n > 0 && (size_t)n < sizeof b);
    size_t off = 0;
    while (ok && off < (size_t)n) {
        const ssize_t w = write(fd, b + off, (size_t)n - off);
        if (w < 0) { if (errno == EINTR) continue; ok = 0; break; }
        if (w == 0) { ok = 0; break; }
        off += (size_t)w;
    }
    if (!ok) {
        (void)unlink(infl);
        (void)flock(fd, LOCK_UN);
        close(fd);
        pthread_mutex_lock(&n48x_pstate.mu); n48x_pstate.slots[slotIdx].used = 0; pthread_mutex_unlock(&n48x_pstate.mu);
        n48x_key_unlock(klock);
        n48x_ver_unlock(markerVerFd);
        return -1;
    }
    pthread_mutex_lock(&n48x_pstate.mu);
    n48x_pstate.slots[slotIdx].fd = fd;
    n48x_pstate.slots[slotIdx].ver_fd = markerVerFd;
    n48x_pstate.slots[slotIdx].owner_pid = getpid();
    snprintf(n48x_pstate.slots[slotIdx].dir, sizeof n48x_pstate.slots[slotIdx].dir, "%s", dir);
    memcpy(n48x_pstate.slots[slotIdx].sha, sha, 65);
    snprintf(n48x_pstate.slots[slotIdx].tok, sizeof n48x_pstate.slots[slotIdx].tok, "%s", tok);
    pthread_mutex_unlock(&n48x_pstate.mu);
    if (tokOut) snprintf(tokOut, N48X_TOK_MAX, "%s", tok);
    n48x_key_unlock(klock);
    return 0;
}
static inline int n48x_marker_create(const char *dir, const char *sha) {
    return n48x_marker_create_ex(dir, sha, NULL);
}

// Token-verified removal under <sha>.lock: never deletes a marker that another holder has already replaced.
static inline void n48x_marker_remove(const char *dir, const char *sha) {
    if (!dir || !n48x_sha_ok(sha)) return;
    n48x_active_marker_t snap; memset(&snap, 0, sizeof snap); snap.fd = -1; snap.ver_fd = -1;
    int found = 0;
    const pid_t me = getpid();
    pthread_mutex_lock(&n48x_pstate.mu);
    for (size_t i = 0; i < N48X_ACTIVE_SLOTS; i++) {
        if (n48x_pstate.slots[i].used && n48x_pstate.slots[i].owner_pid == me &&
            strcmp(n48x_pstate.slots[i].sha, sha) == 0 && strcmp(n48x_pstate.slots[i].dir, dir) == 0) {
            snap = n48x_pstate.slots[i];
            n48x_pstate.slots[i].used = 0;
            n48x_pstate.slots[i].fd = -1;
            n48x_pstate.slots[i].ver_fd = -1;
            found = 1;
            break;
        }
    }
    pthread_mutex_unlock(&n48x_pstate.mu);
    if (found) n48x_cleanup_slot_token(dir, sha, snap.tok, snap.fd, snap.ver_fd);
    else n48x_cleanup_slot_token(dir, sha, NULL, -1, -1);
}
// The first miss in a process: every leftover dead marker in dir enters backoff (.retry, not counted) or promotes to .crash (3rd token / legacy .retry, counted).
static inline int n48x_sweep(const char *dir) {
    DIR *d = opendir(dir);
    if (!d) return 0;
    int n = 0; struct dirent *e;
    const size_t el = sizeof N48X_EXT_INFLIGHT - 1;
    while ((e = readdir(d)) != NULL) {
        const size_t l = strlen(e->d_name);
        if (l != 64 + el || strcmp(e->d_name + 64, N48X_EXT_INFLIGHT) != 0) continue;
        char sha[65]; memcpy(sha, e->d_name, 64); sha[64] = 0;
        if (!n48x_sha_ok(sha)) continue;
        if (n48x_probe(dir, sha) == N48X_PL_PROMOTE_THEN_SKIP) n++;
    }
    closedir(d);
    return n;
}

// ======================================================================================================================================================================
// 6. The size cap and the least-recently-used trim (section 1.4)
// ======================================================================================================================================================================
typedef struct { char sha[65]; int64_t mtime; uint64_t bytes; } n48x_ent;   // one entry per sha: its newest modification time and the bytes of its .meta.json + .spv + .fail
typedef struct { int64_t mtime; size_t idx; } n48x_ord;
static inline int n48x_ord_cmp(const void *a, const void *b) {
    const n48x_ord *x = (const n48x_ord *)a, *y = (const n48x_ord *)b;
    if (x->mtime != y->mtime) return x->mtime < y->mtime ? -1 : 1;
    return x->idx < y->idx ? -1 : (x->idx > y->idx ? 1 : 0);
}
// Fills del[i] = 1 for the entries to remove: nothing while the total is within capBytes, else the oldest entries until the total is at or below 80% of the cap. Returns how many.
static inline size_t n48x_trim_select(const n48x_ent *e, size_t n, uint64_t capBytes, unsigned char *del) {
    uint64_t total = 0;
    for (size_t i = 0; i < n; i++) { del[i] = 0; total += e[i].bytes; }
    if (total <= capBytes) return 0;
    const uint64_t target = capBytes / 10u * 8u;
    n48x_ord *o = (n48x_ord *)malloc((n ? n : 1) * sizeof *o);
    if (!o) return 0;
    for (size_t i = 0; i < n; i++) { o[i].mtime = e[i].mtime; o[i].idx = i; }
    qsort(o, n, sizeof *o, n48x_ord_cmp);
    size_t k = 0;
    for (size_t j = 0; j < n && total > target; j++) { del[o[j].idx] = 1; total -= e[o[j].idx].bytes; k++; }
    free(o);
    return k;
}
// Executes the trim on one cache directory. Plain files only (lstat); .crash / .inflight markers are never counted and never removed. Returns the number of shas removed.
static inline int n48x_ent_cmp(const void *a, const void *b) { return memcmp(((const n48x_ent *)a)->sha, ((const n48x_ent *)b)->sha, 64); }
// True iff filename `nm` belongs to cache payload files counted/trimmed for a 64-hex sha (.spv, .meta.json, .fail, .pub, .g<N>.spv, .g<N>.meta.json).
// Never matches .crash, .inflight, .retry, or .lock!
static inline int n48x_trim_file_match(const char *nm, char shaOut[65]) {
    const size_t l = strlen(nm);
    if (l < 65 || nm[64] != '.') return 0;
    const char *ext = nm + 64;
    if (strcmp(ext, N48X_EXT_SPV) != 0 && strcmp(ext, N48X_EXT_META) != 0 &&
        strcmp(ext, N48X_EXT_FAIL) != 0 && strcmp(ext, N48X_EXT_PUB) != 0 &&
        !n48x_parse_gen_suffix(ext, NULL)) return 0;
    char sha[65]; memcpy(sha, nm, 64); sha[64] = 0;
    if (!n48x_sha_ok(sha)) return 0;
    if (shaOut) memcpy(shaOut, sha, 65);
    return 1;
}
// One pass over a cache directory: the bytes of its payload files (the quantity the cap is about). No grouping.
static inline uint64_t n48x_dir_bytes(const char *dir) {
    DIR *d = opendir(dir); if (!d) return 0;
    uint64_t total = 0; struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        const char *nm = de->d_name;
        if (!n48x_trim_file_match(nm, NULL)) continue;
        char p[N48X_PATH_MAX]; struct stat st;
        if (snprintf(p, sizeof p, "%s/%s", dir, nm) >= (int)sizeof p || lstat(p, &st) != 0 || !S_ISREG(st.st_mode)) continue;
        total += (uint64_t)st.st_size;
    }
    closedir(d);
    return total;
}
typedef struct { char sha[65]; char name[128]; int64_t mtime; uint64_t bytes; } n48x_fent;
typedef struct { size_t start, count; } n48x_fspan;
static inline int n48x_fent_cmp(const void *a, const void *b) {
    return memcmp(((const n48x_fent *)a)->sha, ((const n48x_fent *)b)->sha, 64);
}
// Single-pass O(N log N) LRU trim: ONE opendir/readdir total (ZERO per-key readdir scans during bulk eviction),
// plus budgeted orphan-generation reclamation for non-evicted keys carrying leftover crash-orphan files.
static inline size_t n48x_trim_dir(const char *dir, uint64_t capBytes) {
    DIR *d = opendir(dir);
    if (!d) return 0;
    atomic_fetch_add(&n48x_pstate.trim_readdirs, 1);
    size_t fcap = 256, nf = 0;
    n48x_fent *files = (n48x_fent *)malloc(fcap * sizeof *files);
    if (!files) { closedir(d); return 0; }
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        const char *nm = de->d_name;
        const size_t nml = strlen(nm);
        if (nml >= sizeof files[0].name) continue;
        char sha[65];
        if (!n48x_trim_file_match(nm, sha)) continue;
        char p[N48X_PATH_MAX]; struct stat st;
        if (snprintf(p, sizeof p, "%s/%s", dir, nm) >= (int)sizeof p || lstat(p, &st) != 0 || !S_ISREG(st.st_mode)) continue;
        if (nf == fcap) {
            n48x_fent *g = (n48x_fent *)realloc(files, fcap * 2 * sizeof *files);
            if (!g) break;
            files = g; fcap *= 2;
        }
        memcpy(files[nf].sha, sha, 65);
        memcpy(files[nf].name, nm, nml + 1);
        files[nf].mtime = n48x_stat_mtime_ns(&st);
        files[nf].bytes = (uint64_t)st.st_size;
        nf++;
    }
    closedir(d);
    if (nf == 0) { free(files); return 0; }

    if (nf > 1) qsort(files, nf, sizeof *files, n48x_fent_cmp);

    n48x_ent *e = (n48x_ent *)malloc(nf * sizeof *e);
    n48x_fspan *sp = (n48x_fspan *)malloc(nf * sizeof *sp);
    if (!e || !sp) { free(e); free(sp); free(files); return 0; }

    size_t n = 0;
    for (size_t i = 0; i < nf; ) {
        size_t j = i + 1;
        int64_t maxMt = files[i].mtime;
        uint64_t sumB = files[i].bytes;
        while (j < nf && memcmp(files[i].sha, files[j].sha, 64) == 0) {
            if (files[j].mtime > maxMt) maxMt = files[j].mtime;
            sumB += files[j].bytes;
            j++;
        }
        memcpy(e[n].sha, files[i].sha, 65);
        e[n].mtime = maxMt;
        e[n].bytes = sumB;
        sp[n].start = i;
        sp[n].count = j - i;
        n++;
        i = j;
    }

    unsigned char *del = (unsigned char *)calloc(n ? n : 1, 1);
    size_t removed = 0;
    if (del && n48x_trim_select(e, n, capBytes, del)) {
        for (size_t i = 0; i < n; i++) if (del[i]) {
            const int klock = n48x_key_lock_mode(dir, e[i].sha, 0, 0);   // non-blocking: skip active entries
            if (klock < 0) continue;
            // Read current .pub first (in case a newer generation landed between scan and lock), then unlink .pub first.
            char pubP[N48X_PATH_MAX]; n48x_pub_t curPub; int hasCurPub = 0;
            if (n48x_file_path(pubP, sizeof pubP, dir, e[i].sha, N48X_EXT_PUB)) {
                hasCurPub = (n48x_parse_pub_file(pubP, &curPub, NULL) == 1);
                n48x_unlink_reg_sized(pubP, NULL);
            }
            if (hasCurPub && curPub.gen > 0) {
                char gp[N48X_PATH_MAX];
                if (n48x_gen_file_path(gp, sizeof gp, dir, e[i].sha, curPub.gen, N48X_EXT_META)) n48x_unlink_reg_sized(gp, NULL);
                if (n48x_gen_file_path(gp, sizeof gp, dir, e[i].sha, curPub.gen, N48X_EXT_SPV)) n48x_unlink_reg_sized(gp, NULL);
            }
            for (size_t k = 0; k < sp[i].count; k++) {
                char fp[N48X_PATH_MAX];
                if (snprintf(fp, sizeof fp, "%s/%s", dir, files[sp[i].start + k].name) < (int)sizeof fp)
                    n48x_unlink_reg_sized(fp, NULL);
            }
            {
                char vp[N48X_PATH_MAX];
                if (n48x_file_path(vp, sizeof vp, dir, e[i].sha, N48X_EXT_VARY)) n48x_unlink_reg_sized(vp, NULL);
                if (n48x_file_path(vp, sizeof vp, dir, e[i].sha, N48X_EXT_REFL)) n48x_unlink_reg_sized(vp, NULL);
            }
            n48x_key_unlock(klock);
            removed++;
        }
    }
    // Budgeted crash-orphan / stale-gen reclamation for non-evicted keys (ZERO extra readdir calls).
    size_t orphanBudget = N48X_ORPHAN_SWEEP_BUDGET;
    for (size_t i = 0; i < n && orphanBudget > 0; i++) {
        if ((del && del[i]) || sp[i].count <= 3) continue;
        const int klock = n48x_key_lock_mode(dir, e[i].sha, 0, 0);
        if (klock < 0) continue;
        char pubP[N48X_PATH_MAX]; n48x_pub_t curPub;
        if (n48x_file_path(pubP, sizeof pubP, dir, e[i].sha, N48X_EXT_PUB) &&
            n48x_parse_pub_file(pubP, &curPub, NULL) == 1) {
            for (size_t k = 0; k < sp[i].count && orphanBudget > 0; k++) {
                const char *nm = files[sp[i].start + k].name;
                const char *ext = nm + 64;
                uint64_t fg = 0;
                const int isStaleGen = n48x_parse_gen_suffix(ext, &fg) && fg != curPub.gen;
                const int isStaleBare = (strcmp(ext, N48X_EXT_SPV) == 0 || strcmp(ext, N48X_EXT_META) == 0);
                if (!isStaleGen && !isStaleBare) continue;
                char fp[N48X_PATH_MAX];
                if (snprintf(fp, sizeof fp, "%s/%s", dir, nm) < (int)sizeof fp) {
                    n48x_unlink_reg_sized(fp, NULL);
                    orphanBudget--;
                }
            }
        }
        n48x_key_unlock(klock);
    }
    free(del); free(sp); free(e); free(files);
    return removed;
}
// Exact signed-delta byte accounting with periodic full-dir reconciliation (shared across bundle TUs via n48x_pstate).
static inline size_t n48x_trim_maybe_delta(const char *dir, uint64_t capBytes, int64_t deltaBytes) {
    size_t removed = 0;
    pthread_mutex_lock(&n48x_pstate.trim_mu);
    if (!n48x_pstate.trim_valid || strcmp(n48x_pstate.trim_dir, dir) != 0) {
        n48x_pstate.trim_total = n48x_dir_bytes(dir);
        snprintf(n48x_pstate.trim_dir, sizeof n48x_pstate.trim_dir, "%s", dir);
        n48x_pstate.trim_valid = 1;
        n48x_pstate.trim_ops = 0;
    } else {
        if (deltaBytes >= 0) {
            n48x_pstate.trim_total += (uint64_t)deltaBytes;
        } else {
            const uint64_t dec = (uint64_t)(-(deltaBytes + 1)) + 1ull;
            n48x_pstate.trim_total = (n48x_pstate.trim_total > dec) ? (n48x_pstate.trim_total - dec) : 0;
        }
        if (++n48x_pstate.trim_ops >= N48X_TRIM_RECONCILE_EVERY) {
            n48x_pstate.trim_total = n48x_dir_bytes(dir);
            n48x_pstate.trim_ops = 0;
        }
    }
    if (n48x_pstate.trim_total > capBytes) {
        removed = n48x_trim_dir(dir, capBytes);
        n48x_pstate.trim_total = n48x_dir_bytes(dir);
        n48x_pstate.trim_ops = 0;
        n48x_pstate.trim_valid = 1;
    }
    pthread_mutex_unlock(&n48x_pstate.trim_mu);
    return removed;
}
static inline size_t n48x_trim_maybe(const char *dir, uint64_t capBytes, uint64_t addedBytes) {
    const int64_t d = (addedBytes > (uint64_t)INT64_MAX) ? INT64_MAX : (int64_t)addedBytes;
    return n48x_trim_maybe_delta(dir, capBytes, d);
}
static inline uint64_t n48x_test_trim_tracked_bytes(const char *dir) {
    uint64_t out = 0;
    pthread_mutex_lock(&n48x_pstate.trim_mu);
    if (n48x_pstate.trim_valid && dir && strcmp(n48x_pstate.trim_dir, dir) == 0) out = n48x_pstate.trim_total;
    pthread_mutex_unlock(&n48x_pstate.trim_mu);
    return out;
}
// Modification time touched on a cache hit (the caller does it once per sha per process).
static inline void n48x_touch(const char *path) { (void)utimes(path, NULL); }
static inline void n48x_touch_entry(const char *dir, const char *sha) {
    if (!dir || !dir[0] || n48xm_is(dir) || !n48x_sha_ok(sha)) return;
    const int klock = n48x_key_lock_mode(dir, sha, 1, N48X_FG_LOCK_TIMEOUT_MS);
    if (klock < 0) return;
    char p[N48X_PATH_MAX];
    n48x_pub_t pub;
    if (n48x_file_path(p, sizeof p, dir, sha, N48X_EXT_PUB) && n48x_parse_pub_file(p, &pub, NULL) == 1) {
        n48x_touch(p);
        if (n48x_gen_file_path(p, sizeof p, dir, sha, pub.gen, N48X_EXT_SPV)) n48x_touch(p);
        if (n48x_gen_file_path(p, sizeof p, dir, sha, pub.gen, N48X_EXT_META)) n48x_touch(p);
    }
    if (n48x_file_path(p, sizeof p, dir, sha, N48X_EXT_SPV)) n48x_touch(p);
    if (n48x_file_path(p, sizeof p, dir, sha, N48X_EXT_META)) n48x_touch(p);
    n48x_key_unlock(klock);
}

// ======================================================================================================================================================================
// 7. Mach-O UUID of an image in memory (the translator library is read from its file; a loaded reader through dladdr)
// ======================================================================================================================================================================
static inline int n48x_macho_uuid(const void *mh, size_t avail, uint8_t out[16]) {
    if (!mh || avail < sizeof(struct mach_header_64)) return 0;
    const struct mach_header_64 *h = (const struct mach_header_64 *)mh;
    if (h->magic != MH_MAGIC_64) return 0;
    const uint8_t *p = (const uint8_t *)mh + sizeof *h;
    size_t left = avail - sizeof *h; if (left > h->sizeofcmds) left = h->sizeofcmds;
    for (uint32_t i = 0; i < h->ncmds; i++) {
        if (left < sizeof(struct load_command)) return 0;
        const struct load_command *lc = (const struct load_command *)p;
        if (lc->cmdsize < sizeof *lc || lc->cmdsize > left) return 0;
        if (lc->cmd == LC_UUID && lc->cmdsize >= sizeof(struct uuid_command)) { memcpy(out, ((const struct uuid_command *)lc)->uuid, 16); return 1; }
        p += lc->cmdsize; left -= lc->cmdsize;
    }
    return 0;
}
// LC_UUID of the thin 64-bit Mach-O file at path (reads the first 64 KiB; the load commands of a dylib are far smaller).
static inline int n48x_file_uuid(const char *path, uint8_t out[16]) {
    const int fd = open(path, O_RDONLY | O_NOFOLLOW);
    if (fd < 0) return 0;
    uint8_t *b = (uint8_t *)malloc(65536);
    if (!b) { close(fd); return 0; }
    const ssize_t n = pread(fd, b, 65536, 0);
    close(fd);
    const int ok = n > 0 && n48x_macho_uuid(b, (size_t)n, out);
    free(b);
    return ok;
}

// ======================================================================================================================================================================
// 8. The worker thread (section 1.5): created with a 64 MiB stack
// ======================================================================================================================================================================
static inline int n48x_spawn(pthread_t *t, void *(*fn)(void *), void *arg, size_t stackBytes) {
    pthread_attr_t a;
    if (pthread_attr_init(&a) != 0) return -1;
    int rc = pthread_attr_setstacksize(&a, stackBytes);
    if (rc == 0) { (void)pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED); rc = pthread_create(t, &a, fn, arg); }
    pthread_attr_destroy(&a);
    return rc;
}

// ======================================================================================================================================================================
// 9. Small file helpers: atomic install, read
// ======================================================================================================================================================================
// <path>.tmp<pid> (created 0644) -> rename. 0 = installed.
// roadmap-4k160 Metal 34 (B1): the file is CREATED with mode 0644 instead of 0600 + fchmod. Chromium's GPU sandbox (gpu.sb) allows
// file-write-create / -data / -unlink in TemporaryItems but NOT file-write-mode, so the fchmod failed and every Edge translation ended
// with "cannot write the meta file" (Metal 33, 179 times). fchmod now runs only when a strict umask changed the mode, and is best
// effort: the cache is read back by the same user, so 0600 is still correct.
static inline int n48x_write_atomic(const char *path, const void *data, size_t n) {
    char tmp[N48X_PATH_MAX + 32];
    if (snprintf(tmp, sizeof tmp, "%s.tmp%d", path, (int)getpid()) >= (int)sizeof tmp) return -1;
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, 0644);
    if (fd < 0 && errno == ENOENT) {
        const char *sl = strrchr(path, '/');
        if (sl && sl > path && (size_t)(sl - path) < N48X_PATH_MAX) {
            char pdir[N48X_PATH_MAX]; memcpy(pdir, path, (size_t)(sl - path)); pdir[sl - path] = 0;
            if (n48x_mkdir_checked(pdir) == 0) fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, 0644);
        }
    }
    if (fd < 0) return -1;
    const char *p = (const char *)data; size_t left = n; int ok = 1;
    while (left) { const ssize_t w = write(fd, p, left); if (w <= 0) { ok = 0; break; } p += w; left -= (size_t)w; }
    struct stat st_;
    if (ok && fstat(fd, &st_) == 0 && (st_.st_mode & 0777) != 0644) (void)fchmod(fd, 0644);   // best effort (umask only)
    if (close(fd) != 0) ok = 0;
    if (!ok || rename(tmp, path) != 0) { (void)unlink(tmp); return -1; }
    return 0;
}
__attribute__((format(printf, 3, 0))) static inline void n48x_set_err(char *err, size_t n, const char *fmt, const char *a) { if (err && n) snprintf(err, n, fmt, a ? a : ""); }

// ======================================================================================================================================================================
// 10. Dependencies of one translation (the reader and the translator), so tests can inject fakes and the real ones are loaded lazily
// ======================================================================================================================================================================
typedef struct { const char *symbol; const uint8_t *air; size_t airLen; } n48x_ldep;       // a linked dependency as the caller has it: logical name + AIR bitcode
typedef struct { const char *symbol; const char *ll; size_t llLen; } n48x_ldep_ll;           // ... after the reader: name + LLVM text
typedef struct {
    void *ctx;
    // Bitcode -> LLVM text (malloc'ed by the reader; release with free_text). 0 = ok.
    int (*air_to_text)(void *ctx, const uint8_t *air, size_t n, char **text, size_t *len, char *err, size_t errn);
    void (*free_text)(void *ctx, char *text);
    // LLVM text -> SPIR-V + trimmed meta (the library's n48x_translate). 0 ok, 1 refused, 2 panic caught, 3 bad arguments.
    int (*translate)(void *ctx, const char *ll, size_t llLen, const uint32_t *local, uint8_t **spv, size_t *spvLen, uint8_t **meta, size_t *metaLen, char *err, size_t errn);
    void (*release)(void *ctx, uint8_t *p, size_t n);
    // build 18 (P3): LLVM text + the authored dependencies' text -> SPIR-V + meta (the library's n48x_translate_linked). Same codes as translate. NULL = linked translation unavailable.
    int (*translate_linked)(void *ctx, const char *ll, size_t llLen, const uint32_t *local, const n48x_ldep_ll *deps, size_t nd, uint8_t **spv, size_t *spvLen, uint8_t **meta, size_t *metaLen, char *err, size_t errn);
    // The raster sample count for the next translation on the calling (worker) thread, 0 = none. NULL = the library has no such entry.
    void (*set_rsc)(void *ctx, uint32_t rsc);
    // Bitcode -> LLVM text of the module AFTER LLVM's loop-simplify pass (see n48x_spv_flattened). NULL = the reader cannot run passes.
    int (*air_to_text_simplified)(void *ctx, const uint8_t *air, size_t n, char **text, size_t *len, char *err, size_t errn);
    // The same with a pass LEVEL (1 = loop-simplify, 2 = LLVM's CFG structurizer, see N48X_PASSES_2). NULL = level 1 only, through the entry above.
    int (*air_to_text_level)(void *ctx, const uint8_t *air, size_t n, int level, char **text, size_t *len, char *err, size_t errn);
    // LLVM text -> the library's COMPLETE reflection JSON (n48x_translate_reflected_v1; the SPIR-V it also makes is dropped). NULL = the library has no such entry.
    int (*reflect)(void *ctx, const char *ll, size_t llLen, uint8_t **meta, size_t *metaLen, char *err, size_t errn);
} n48x_deps;

// Metal links a vertex output to a fragment input by its NAME ("user(TEXCOORD1)"), the translator numbers each stage's
// varyings on its own, in declaration order (Location 0, 1, ...). A fragment function that reads only SOME of the outputs (every pixel shader
// of an engine that converts HLSL) then reads the wrong ones: Rise of the Tomb Raider's final copy sampled with the first output instead of the
// texture coordinate and the whole picture was the texel at one corner: black. The trimmed .meta.json has no varyings, the complete reflection
// has (location, name, type_name, user_semantic). This returns a malloc'ed copy of the reflection's "varyings" array text ("[...]"), or NULL.
// The array is the one at depth 2: {"schema_version":1,...,"reflection":{...,"varyings":[...]}}.
static inline char *n48x_vary_extract(const uint8_t *js, size_t n, size_t *outLen) {
    static const char key[] = "\"varyings\":[";
    const size_t kl = sizeof key - 1;
    int depth = 0; size_t i = 0;
    while (i < n) {
        const uint8_t c = js[i];
        if (c == '"') {
            if (depth == 2 && n - i >= kl && memcmp(js + i, key, kl) == 0) {
                const size_t a = i + kl - 1; size_t j = a; int d = 0, in = 0;
                for (; j < n; j++) {
                    const uint8_t x = js[j];
                    if (in) { if (x == '\\') j++; else if (x == '"') in = 0; continue; }
                    if (x == '"') in = 1; else if (x == '[' || x == '{') d++; else if (x == ']' || x == '}') { if (--d == 0) break; }
                }
                if (j >= n) return NULL;
                const size_t l = j - a + 1; char *o = (char *)malloc(l + 1);
                if (!o) return NULL;
                memcpy(o, js + a, l); o[l] = 0; if (outLen) *outLen = l;
                return o;
            }
            for (i++; i < n && js[i] != '"'; i++) if (js[i] == '\\') i++;   // skip the string
            i++; continue;
        }
        if (c == '{' || c == '[') depth++; else if (c == '}' || c == ']') depth--;
        i++;
    }
    return NULL;
}
// One function's varyings: reader, complete reflection, the array text. *out is malloc'ed. N48X_OK or a code (the message in err).
static inline int n48x_vary_job(const n48x_deps *dp, const uint8_t *air, size_t airLen, char **out, size_t *outLen, char *err, size_t errn) {
    *out = NULL; if (outLen) *outLen = 0;
    if (!dp || !dp->air_to_text || !dp->free_text || !dp->release || !dp->reflect) { if (err && errn) snprintf(err, errn, "the translator library has no complete reflection"); return N48X_E_UNAVAILABLE; }
    char *text = NULL; size_t tl = 0; char why[200]; why[0] = 0;
    if (dp->air_to_text(dp->ctx, air, airLen, &text, &tl, why, sizeof why) != 0 || !text) { if (err && errn) snprintf(err, errn, "reader: %s", why); return N48X_E_READER; }
    uint8_t *meta = NULL; size_t ml = 0;
    const int tr = dp->reflect(dp->ctx, text, tl, &meta, &ml, why, sizeof why);
    dp->free_text(dp->ctx, text);
    if (tr != 0 || !meta) { if (err && errn) snprintf(err, errn, "translator code %d: %s", tr, why); return N48X_E_REFUSED; }
    *out = n48x_vary_extract(meta, ml, outLen);
    dp->release(dp->ctx, meta, ml);
    if (!*out) { if (err && errn) snprintf(err, errn, "the reflection has no varyings array"); return N48X_E_IO; }
    return N48X_OK;
}

// The module as LLVM text (for the binding reflection of a stripped library, n48_airrefl.h). *out is malloc'ed.
static inline int n48x_airtext_job(const n48x_deps *dp, const uint8_t *air, size_t airLen, char **out, size_t *outLen, char *err, size_t errn) {
    *out = NULL; if (outLen) *outLen = 0;
    if (!dp || !dp->air_to_text || !dp->free_text) { if (err && errn) snprintf(err, errn, "the translator library has no reader"); return N48X_E_UNAVAILABLE; }
    char *text = NULL; size_t tl = 0; char why[200]; why[0] = 0;
    if (dp->air_to_text(dp->ctx, air, airLen, &text, &tl, why, sizeof why) != 0 || !text) { if (err && errn) snprintf(err, errn, "reader: %s", why); return N48X_E_READER; }
    char *copy = (char *)malloc(tl + 1);
    if (copy) { memcpy(copy, text, tl); copy[tl] = 0; }
    dp->free_text(dp->ctx, text);
    if (!copy) return N48X_E_IO;
    *out = copy; if (outLen) *outLen = tl;
    return N48X_OK;
}

// Is this module the translator's FLATTENED control flow? When its structured tier refuses a function (one refused
// shape is enough: a loop left by a break from nested ifs, "selection:nested-exit-bypass"), the translator emits one dispatcher loop with a
// switch over the basic blocks. Every value then lives across that loop; measured on the card with the tiled light-culling kernel of Rise of
// the Tomb Raider: 181 ms for 200x113 threadgroups with NO lights (0.1 ms once structured), which runs into the kernel driver's job
// time limit and loses the context. The signature: at most one OpLoopMerge and an OpSwitch with at least 8 targets.
static inline int n48x_spv_flattened(const uint8_t *spv, size_t bytes) {
    if (!spv || bytes < 20 || (bytes & 3)) return 0;
    const size_t nw = bytes / 4; size_t i = 5; unsigned loops = 0, big = 0;
    while (i < nw) {
        uint32_t w; memcpy(&w, spv + 4 * i, 4);
        const uint32_t op = w & 0xffffu, wc = w >> 16;
        if (!wc || wc > nw - i) return 0;
        if (op == 246u) loops++;
        else if (op == 251u && wc >= 3u + 2u * 8u) big = 1;
        i += wc;
    }
    return big && loops <= 1;
}

// ---- the crash-test hook: compiled in only with -DN48X_TESTHOOKS (test-xlate.c); the shipped bundle has none ----
#ifdef N48X_TESTHOOKS
#define N48X_HOOK_AFTER_MARKER()      do { const char *h_ = getenv("N48X_TEST_EXIT_AFTER_MARKER"); if (h_ && h_[0] == '1') _exit(77); } while (0)
#define N48X_HOOK_AFTER_SPV_LANDED()  do { const char *h_ = getenv("N48X_TEST_EXIT_AFTER_SPV"); if (h_ && h_[0] == '1') _exit(79); } while (0)
#else
#define N48X_HOOK_AFTER_MARKER()      do { } while (0)
#define N48X_HOOK_AFTER_SPV_LANDED()  do { } while (0)
#endif

static inline int n48x_clean_landed_markers(const char *dir, const char *sha) {
    const int klock = n48x_key_lock(dir, sha);
    if (klock < 0) return -1;
    int landed = 0;
    (void)n48x_probe_locked(dir, sha, &landed);
    n48x_key_unlock(klock);
    return landed ? 0 : -1;
}

// One translation, run on the worker (or directly by a test). Order matters and is pinned by test-xlate.c:
//   caps -> plan against the markers -> write <sha>.inflight (under <sha>.lock + flock) -> bitcode to text -> text cap -> translate -> caps -> .meta.json -> .spv -> remove the marker -> trim.
// A refusal (reader, translator, a cap) writes <sha>.fail; an I/O problem writes nothing. The marker is removed on every path that returns (a crash leaves it: that is the point).
static inline int n48x_translate_job_x(const n48x_deps *dp, const char *dir, const char *sha, const char *fname, const uint8_t *air, size_t airLen, const n48x_ldep *ld, size_t nld, char *err, size_t errn) {
    if (err && errn) err[0] = 0;
    if (!dp || !dp->air_to_text || !dp->translate || !dp->free_text || !dp->release) return N48X_E_UNAVAILABLE;
    if (!n48x_air_size_ok(airLen) || !air) { n48x_set_err(err, errn, "bitcode size outside 4 bytes .. 4 MiB%s", ""); return N48X_E_CAP; }
    if (!n48x_sha_ok(sha) || !dir || !dir[0]) { n48x_set_err(err, errn, "bad sha or directory%s", ""); return N48X_E_IO; }
    // Dir "mem:<key>" = the memory-only store (n48_xmem.h). Same order and the same refusals; no crash markers (a crash
    // takes the store with it), no trim (a put over the store's cap fails like a write that fails).
    const int mem = n48xm_is(dir);
    char mname[N48XM_NAME_MAX];
    if (mem) {
        if (n48xm_name(mname, sizeof mname, sha, N48X_EXT_SPV) && n48xm_has(n48xm_shared(), mname)) return N48X_OK;
        if (n48xm_name(mname, sizeof mname, sha, N48X_EXT_FAIL) && n48xm_has(n48xm_shared(), mname)) { n48x_set_err(err, errn, "the translator refused this shader before (in this process)%s", ""); return N48X_E_SKIP_FAIL; }
    } else
    {   // P4 (build 16): a repeat of an installed sha (with complete same-gen pair or legacy pair, no .crash) cleans any dead markers under <sha>.lock and returns early
        char done[N48X_PATH_MAX], doneLeg[N48X_PATH_MAX], crashPre[N48X_PATH_MAX]; struct stat dst;
        const int hasDone = (n48x_file_path(done, sizeof done, dir, sha, N48X_EXT_PUB) && lstat(done, &dst) == 0 && S_ISREG(dst.st_mode)) ||
                            (n48x_file_path(doneLeg, sizeof doneLeg, dir, sha, N48X_EXT_SPV) && lstat(doneLeg, &dst) == 0);
        if (n48x_file_path(crashPre, sizeof crashPre, dir, sha, N48X_EXT_CRASH) && !n48x_exists(crashPre) &&
            hasDone && n48x_pair_landed(dir, sha) && n48x_clean_landed_markers(dir, sha) == 0 &&
            S_ISREG(dst.st_mode)) return N48X_OK;
    }
    if (!mem) switch (n48x_probe(dir, sha)) {
    case N48X_PL_SKIP_CRASH: case N48X_PL_PROMOTE_THEN_SKIP: n48x_set_err(err, errn, "stopped automatic retries for this shader under this key (.crash)%s", ""); return N48X_E_SKIP_CRASH;
    case N48X_PL_SKIP_FAIL:    n48x_set_err(err, errn, "the translator refused this shader before (.fail)%s", ""); return N48X_E_SKIP_FAIL;
    case N48X_PL_SKIP_LIVE:    n48x_set_err(err, errn, "another process is translating this shader%s", ""); return N48X_E_SKIP_LIVE;
    case N48X_PL_SKIP_BACKOFF: n48x_set_err(err, errn, "automatic retry backoff is active for this shader%s", ""); return N48X_E_SKIP_BACKOFF;
    default: break;
    }
    const int mk = mem ? 0 : n48x_marker_create(dir, sha);
    if (mk == 2) return N48X_OK;
    if (mk == 1) { n48x_set_err(err, errn, "another process is translating this shader%s", ""); return N48X_E_SKIP_LIVE; }
    if (mk == 3) { n48x_set_err(err, errn, "automatic retry backoff is active for this shader%s", ""); return N48X_E_SKIP_BACKOFF; }
    if (mk == 4) { n48x_set_err(err, errn, "stopped automatic retries for this shader under this key (.crash)%s", ""); return N48X_E_SKIP_CRASH; }
    if (mk == 5) { n48x_set_err(err, errn, "the translator refused this shader before (.fail)%s", ""); return N48X_E_SKIP_FAIL; }
    if (mk != 0) { n48x_set_err(err, errn, "cannot create the crash marker%s", ""); return N48X_E_IO; }
    N48X_HOOK_AFTER_MARKER();
    char failPath[N48X_PATH_MAX], crashPath[N48X_PATH_MAX], why[512]; why[0] = 0;
    (void)n48x_file_path(failPath, sizeof failPath, dir, sha, N48X_EXT_FAIL);
    (void)n48x_file_path(crashPath, sizeof crashPath, dir, sha, N48X_EXT_CRASH);
    char *text = NULL; size_t tl = 0; uint8_t *spv = NULL, *meta = NULL; size_t sl = 0, ml = 0; int rc = N48X_OK;
    int64_t diskDelta = 0; int hasDiskDelta = 0;
    n48x_ldep_ll *dl = NULL; char **dtext = NULL; size_t ndt = 0;
    if (dp->air_to_text(dp->ctx, air, airLen, &text, &tl, why, sizeof why) != 0 || !text) { rc = N48X_E_READER; goto refused; }
    if (!n48x_ll_size_ok(tl)) { snprintf(why, sizeof why, "LLVM text of %zu bytes is outside the cap", tl); rc = N48X_E_CAP; goto refused; }
    if (nld) {   // build 18 (P3): every dependency goes through the SAME reader as the entry; the library then sanitises each one like the entry
        if (!dp->translate_linked || nld > N48X_MAX_DEPS || !ld) { snprintf(why, sizeof why, "linked translation unavailable or too many dependencies (%zu)", nld); rc = N48X_E_UNAVAILABLE; goto refused; }
        dl = (n48x_ldep_ll *)calloc(nld, sizeof *dl); dtext = (char **)calloc(nld, sizeof *dtext);
        if (!dl || !dtext) { snprintf(why, sizeof why, "out of memory"); rc = N48X_E_IO; goto done; }
        size_t tot = tl;
        for (size_t i = 0; i < nld; i++) {
            char *t = NULL; size_t l = 0;
            if (!ld[i].symbol || !ld[i].symbol[0] || !n48x_air_size_ok(ld[i].airLen) || !ld[i].air) { snprintf(why, sizeof why, "dependency %zu: bad name or bitcode size", i); rc = N48X_E_CAP; goto refused; }
            if (dp->air_to_text(dp->ctx, ld[i].air, ld[i].airLen, &t, &l, why, sizeof why) != 0 || !t) { rc = N48X_E_READER; goto refused; }
            dtext[ndt++] = t; tot += l;
            if (!n48x_ll_size_ok(l) || tot > N48X_MAX_LL) { snprintf(why, sizeof why, "LLVM text of the dependencies (%zu bytes) is outside the cap", tot); rc = N48X_E_CAP; goto refused; }
            dl[i].symbol = ld[i].symbol; dl[i].ll = t; dl[i].llLen = l;
        }
    }
    {
        const uint32_t *loc = n48x_local_for(fname);
        const int tr = nld ? dp->translate_linked(dp->ctx, text, tl, loc, dl, nld, &spv, &sl, &meta, &ml, why, sizeof why)
                           : dp->translate(dp->ctx, text, tl, loc, &spv, &sl, &meta, &ml, why, sizeof why);
        dp->free_text(dp->ctx, text); text = NULL;
        int tr2 = tr;
        // Metal 144 / 146: a refused shader, or one that came out as the flattened dispatcher loop (correct, but far too slow on the GPU: Rise of
        // the Tomb Raider's kernels took 0.7 - 0.9 s per command buffer), is translated again from the module after LLVM passes, level by level:
        //   1  loop-simplify                                     enough for the light-culling kernels
        //   2  lowerswitch, fix-irreducible, unify-loop-exits, structurizecfg   LLVM's own CFG structurizer (Metal 146: the two kernels level 1 leaves flattened)
        // A level's result is used only when it is a structured module; otherwise the first result stays, so a shader that translated well
        // before is translated exactly as before. Linked translations take part since Metal 146: the passes run on the entry module, the
        // dependencies keep their plain text.
        for (int lvl = 1; lvl <= 2 && (tr2 != 0 || n48x_spv_flattened(spv, sl)); lvl++) {
            if (!(dp->air_to_text_level || (lvl == 1 && dp->air_to_text_simplified))) break;
            char *t2 = NULL; size_t l2 = 0; char why2[512]; why2[0] = 0;
            const int pr = dp->air_to_text_level ? dp->air_to_text_level(dp->ctx, air, airLen, lvl, &t2, &l2, why2, sizeof why2)
                                                 : dp->air_to_text_simplified(dp->ctx, air, airLen, &t2, &l2, why2, sizeof why2);
            if (pr == 0 && t2 && n48x_ll_size_ok(l2)) {
                uint8_t *spv2 = NULL, *meta2 = NULL; size_t sl2 = 0, ml2 = 0;
                const int r2 = nld ? dp->translate_linked(dp->ctx, t2, l2, loc, dl, nld, &spv2, &sl2, &meta2, &ml2, why2, sizeof why2)
                                   : dp->translate(dp->ctx, t2, l2, loc, &spv2, &sl2, &meta2, &ml2, why2, sizeof why2);
                if (r2 == 0 && spv2 && meta2 && !n48x_spv_flattened(spv2, sl2)) {
                    os_log(OS_LOG_DEFAULT, "Navi48Metal: Metal 146 pass level %d USED for %{public}s (first attempt %{public}s; %zu -> %zu bytes of SPIR-V)", lvl, sha, tr != 0 ? "refused" : "flattened", sl, sl2);
                    if (spv) dp->release(dp->ctx, spv, sl);
                    if (meta) dp->release(dp->ctx, meta, ml);
                    spv = spv2; sl = sl2; meta = meta2; ml = ml2; tr2 = 0; why[0] = 0;
                } else {
                    os_log(OS_LOG_DEFAULT, "Navi48Metal: Metal 146 pass level %d not used for %{public}s (%{public}s)", lvl, sha, r2 != 0 ? why2 : "still flattened");
                    if (spv2) dp->release(dp->ctx, spv2, sl2);
                    if (meta2) dp->release(dp->ctx, meta2, ml2);
                }
            } else os_log(OS_LOG_DEFAULT, "Navi48Metal: Metal 146 pass level %d could not run for %{public}s (%{public}s)", lvl, sha, why2);
            if (t2) dp->free_text(dp->ctx, t2);
        }
        for (size_t i = 0; i < ndt; i++) dp->free_text(dp->ctx, dtext[i]);
        ndt = 0; free(dl); free(dtext); dl = NULL; dtext = NULL;
        if (tr2 != 0) { rc = N48X_E_REFUSED; goto refused; }
    }
    if (!n48x_spv_size_ok(sl) || !n48x_meta_size_ok(ml)) { snprintf(why, sizeof why, "SPIR-V %zu bytes / meta %zu bytes outside the caps", sl, ml); rc = N48X_E_CAP; goto refused; }
    {   // (B2) a module or meta that would not pass the reader's check is never installed (a .fail records why instead)
        char bad[200];
        if (!n48_spv_valid(spv, sl, bad, sizeof bad)) { snprintf(why, sizeof why, "the translator produced an invalid module: %s", bad); rc = N48X_E_REFUSED; goto refused; }
        if (!n48x_meta_json_valid(meta, ml, bad, sizeof bad)) { snprintf(why, sizeof why, "the translator produced an invalid meta: %s", bad); rc = N48X_E_REFUSED; goto refused; }
    }
    // Atomic same-generation publish under Level-1 version LOCK_SH -> Level-2 <sha>.lock LOCK_EX.
    if (mem) {
        if (!n48xm_name(mname, sizeof mname, sha, N48X_EXT_META) || n48xm_put(n48xm_shared(), mname, meta, ml) != 0) { rc = N48X_E_IO; snprintf(why, sizeof why, "cannot keep the meta in memory (store full?)"); goto done; }
        if (!n48xm_name(mname, sizeof mname, sha, N48X_EXT_SPV) || n48xm_put(n48xm_shared(), mname, spv, sl) != 0) { rc = N48X_E_IO; snprintf(why, sizeof why, "cannot keep the spv in memory (store full?)"); goto done; }
        goto done;
    }
    {
        const int plock = n48x_key_lock(dir, sha);
        if (plock < 0) { rc = N48X_E_IO; snprintf(why, sizeof why, "cannot lock the shader key"); goto done; }
        int64_t pubDelta = 0;
        rc = n48x_publish_pair_locked_ex(dir, sha, meta, ml, spv, sl, 0, 0, 0, 0, NULL, &pubDelta, why, sizeof why);
        n48x_key_unlock(plock);
        if (rc == N48X_OK) { diskDelta = pubDelta; hasDiskDelta = 1; }
    }
    goto done;
refused:
    if (text) { dp->free_text(dp->ctx, text); text = NULL; }
    for (size_t i = 0; i < ndt; i++) dp->free_text(dp->ctx, dtext[i]);
    free(dl); free(dtext); dl = NULL; dtext = NULL; ndt = 0;
    if (mem) { if (n48xm_name(mname, sizeof mname, sha, N48X_EXT_FAIL)) (void)n48xm_put(n48xm_shared(), mname, why, strlen(why)); }
    else {
        const int flock_ = n48x_key_lock(dir, sha);
        if (flock_ >= 0) {
            if (n48x_pair_landed_locked(dir, sha)) { rc = N48X_OK; why[0] = 0; }
            else if (!n48x_exists(crashPath)) {
                uint64_t oldFail = 0; struct stat fst;
                if (lstat(failPath, &fst) == 0 && S_ISREG(fst.st_mode)) oldFail = (uint64_t)fst.st_size;
                const size_t newFail = strlen(why);
                if (n48x_write_atomic(failPath, why, newFail) == 0) {
                    n48x_retry_reset_locked(dir, sha);
                    diskDelta = (int64_t)newFail - (int64_t)oldFail;
                    hasDiskDelta = 1;
                }
            }
            n48x_key_unlock(flock_);
        }
    }
done:
    if (text) { dp->free_text(dp->ctx, text); text = NULL; }
    for (size_t i = 0; i < ndt; i++) dp->free_text(dp->ctx, dtext[i]);
    free(dl); free(dtext); dl = NULL; dtext = NULL; ndt = 0;
    if (spv) dp->release(dp->ctx, spv, sl);
    if (meta) dp->release(dp->ctx, meta, ml);
    if (!mem) n48x_marker_remove(dir, sha);
    if (!mem && hasDiskDelta) (void)n48x_trim_maybe_delta(dir, N48X_CACHE_CAP, diskDelta);
    if (err && errn && why[0]) snprintf(err, errn, "%s", why);
    return rc;
}
// The unlinked job (every caller before build 18).
static inline int n48x_translate_job(const n48x_deps *dp, const char *dir, const char *sha, const char *fname, const uint8_t *air, size_t airLen, char *err, size_t errn) {
    return n48x_translate_job_x(dp, dir, sha, fname, air, airLen, NULL, 0, err, errn);
}

// ======================================================================================================================================================================
// 10b. Quarantine-preserving single-key reverify (n48x_reverify_one): translates + runs spirv-val + validates .meta.json in an isolated staging dir
// ======================================================================================================================================================================
#define N48X_META_MAX_ROWS             4096u

static inline void n48x_test_set_reverify_hook(void (*fn)(int stage, void *ctx), void *ctx) {
    pthread_mutex_lock(&n48x_pstate.mu);
    n48x_pstate.rv_hook = fn;
    n48x_pstate.rv_hook_ctx = ctx;
    pthread_mutex_unlock(&n48x_pstate.mu);
}
static inline void n48x_fire_rv_hook(int stage) {
#ifdef N48X_TESTHOOKS
    void (*fn)(int, void *) = NULL; void *ctx = NULL;
    pthread_mutex_lock(&n48x_pstate.mu);
    fn = n48x_pstate.rv_hook;
    ctx = n48x_pstate.rv_hook_ctx;
    pthread_mutex_unlock(&n48x_pstate.mu);
    if (fn) fn(stage, ctx);
#else
    (void)stage;
#endif
}

// Pure-C RFC 8259 JSON + n48_metacheck.h schema validator for staged .meta.json validation prior to lifting .crash quarantine.
typedef struct { const char *p, *end; char *why; size_t whyn; } n48x_jcur;
static inline void n48x_jws(n48x_jcur *j) { while (j->p < j->end && (*j->p == ' ' || *j->p == '\t' || *j->p == '\r' || *j->p == '\n')) j->p++; }
static inline int n48x_jhex(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
static inline int n48x_jstr(n48x_jcur *j, char *kout, size_t kcap) {
    if (kout && kcap) kout[0] = 0;
    if (j->p >= j->end || *j->p != '"') return 0;
    j->p++;
    size_t w = 0; int trunc = 0;
    while (j->p < j->end) {
        const unsigned char c = (unsigned char)*j->p++;
        if (c == '"') { if (kout && kcap) kout[trunc ? 0 : w] = 0; return 1; }
        if (c < 0x20u) return 0;
        if (c == '\\') {
            if (j->p >= j->end) return 0;
            const char e = *j->p++;
            char dc = e;
            switch (e) {
            case '"': case '\\': case '/': break;
            case 'b': dc = '\b'; break; case 'f': dc = '\f'; break; case 'n': dc = '\n'; break; case 'r': dc = '\r'; break; case 't': dc = '\t'; break;
            case 'u':
                if (j->end - j->p < 4 || !n48x_jhex(j->p[0]) || !n48x_jhex(j->p[1]) || !n48x_jhex(j->p[2]) || !n48x_jhex(j->p[3])) return 0;
                j->p += 4; dc = '?'; break;
            default: return 0;
            }
            if (kout && kcap) { if (w + 1 < kcap) kout[w++] = dc; else trunc = 1; }
        } else if (kout && kcap) {
            if (w + 1 < kcap) kout[w++] = (char)c; else trunc = 1;
        }
    }
    return 0;
}
static inline int n48x_jnum(n48x_jcur *j) {
    if (j->p < j->end && *j->p == '-') j->p++;
    if (j->p >= j->end) return 0;
    if (*j->p == '0') { j->p++; if (j->p < j->end && *j->p >= '0' && *j->p <= '9') return 0; }
    else if (*j->p >= '1' && *j->p <= '9') { while (j->p < j->end && *j->p >= '0' && *j->p <= '9') j->p++; }
    else return 0;
    if (j->p < j->end && *j->p == '.') {
        j->p++;
        if (j->p >= j->end || *j->p < '0' || *j->p > '9') return 0;
        while (j->p < j->end && *j->p >= '0' && *j->p <= '9') j->p++;
    }
    if (j->p < j->end && (*j->p == 'e' || *j->p == 'E')) {
        j->p++;
        if (j->p < j->end && (*j->p == '+' || *j->p == '-')) j->p++;
        if (j->p >= j->end || *j->p < '0' || *j->p > '9') return 0;
        while (j->p < j->end && *j->p >= '0' && *j->p <= '9') j->p++;
    }
    return 1;
}
static inline int n48x_jlit(n48x_jcur *j, const char *lit) {
    const size_t l = strlen(lit);
    if ((size_t)(j->end - j->p) < l || memcmp(j->p, lit, l) != 0) return 0;
    j->p += l;
    return 1;
}
static inline int n48x_jskip(n48x_jcur *j, int depth) {
    if (depth > 64) return 0;
    n48x_jws(j);
    if (j->p >= j->end) return 0;
    const char c = *j->p;
    if (c == '"') return n48x_jstr(j, NULL, 0);
    if (c == '-' || (c >= '0' && c <= '9')) return n48x_jnum(j);
    if (c == 't') return n48x_jlit(j, "true");
    if (c == 'f') return n48x_jlit(j, "false");
    if (c == 'n') return n48x_jlit(j, "null");
    if (c == '[') {
        j->p++; n48x_jws(j);
        if (j->p < j->end && *j->p == ']') { j->p++; return 1; }
        for (;;) {
            if (!n48x_jskip(j, depth + 1)) return 0;
            n48x_jws(j);
            if (j->p < j->end && *j->p == ',') { j->p++; continue; }
            if (j->p < j->end && *j->p == ']') { j->p++; return 1; }
            return 0;
        }
    }
    if (c == '{') {
        j->p++; n48x_jws(j);
        if (j->p < j->end && *j->p == '}') { j->p++; return 1; }
        for (;;) {
            n48x_jws(j);
            if (!n48x_jstr(j, NULL, 0)) return 0;
            n48x_jws(j);
            if (j->p >= j->end || *j->p != ':') return 0;
            j->p++;
            if (!n48x_jskip(j, depth + 1)) return 0;
            n48x_jws(j);
            if (j->p < j->end && *j->p == ',') { j->p++; continue; }
            if (j->p < j->end && *j->p == '}') { j->p++; return 1; }
            return 0;
        }
    }
    return 0;
}
static inline int n48x_jopt_num(n48x_jcur *j) { n48x_jws(j); return n48x_jlit(j, "null") || n48x_jnum(j); }
static inline int n48x_jopt_str(n48x_jcur *j) { n48x_jws(j); return n48x_jlit(j, "null") || n48x_jstr(j, NULL, 0); }
static inline int n48x_jopt_obj_nums(n48x_jcur *j, const char *const *numKeys, size_t nNum, const char *const *strKeys, size_t nStr) {
    n48x_jws(j);
    if (n48x_jlit(j, "null")) return 1;
    if (j->p >= j->end || *j->p != '{') return 0;
    j->p++; n48x_jws(j);
    if (j->p < j->end && *j->p == '}') { j->p++; return 1; }
    for (;;) {
        char k[64]; n48x_jws(j);
        if (!n48x_jstr(j, k, sizeof k)) return 0;
        n48x_jws(j);
        if (j->p >= j->end || *j->p != ':') return 0;
        j->p++;
        int matched = 0;
        for (size_t i = 0; i < nNum && !matched; i++) if (strcmp(k, numKeys[i]) == 0) { if (!n48x_jopt_num(j)) return 0; matched = 1; }
        for (size_t i = 0; i < nStr && !matched; i++) if (strcmp(k, strKeys[i]) == 0) { if (!n48x_jopt_str(j)) return 0; matched = 1; }
        if (!matched && !n48x_jskip(j, 2)) return 0;
        n48x_jws(j);
        if (j->p < j->end && *j->p == ',') { j->p++; continue; }
        if (j->p < j->end && *j->p == '}') { j->p++; return 1; }
        return 0;
    }
}
static inline int n48x_jopt_num_arr(n48x_jcur *j, size_t exactCount, size_t maxCount) {
    n48x_jws(j);
    if (n48x_jlit(j, "null")) return 1;
    if (j->p >= j->end || *j->p != '[') return 0;
    j->p++; n48x_jws(j);
    if (j->p < j->end && *j->p == ']') { j->p++; return exactCount == 0; }
    size_t cnt = 0;
    for (;;) {
        n48x_jws(j);
        if (!n48x_jnum(j)) return 0;   // null inside numeric arrays is refused (matches n48_metacheck.h)
        cnt++;
        if (cnt > maxCount) return 0;
        n48x_jws(j);
        if (j->p < j->end && *j->p == ',') { j->p++; continue; }
        if (j->p < j->end && *j->p == ']') { j->p++; return exactCount ? (cnt == exactCount) : 1; }
        return 0;
    }
}
static inline int n48x_jopt_rows(n48x_jcur *j, const char *const *numKeys, size_t nNum, const char *const *strKeys, size_t nStr) {
    n48x_jws(j);
    if (n48x_jlit(j, "null")) return 1;
    if (j->p >= j->end || *j->p != '[') return 0;
    j->p++; n48x_jws(j);
    if (j->p < j->end && *j->p == ']') { j->p++; return 1; }
    size_t cnt = 0;
    for (;;) {
        n48x_jws(j);
        if (j->p >= j->end || *j->p != '{') return 0;
        if (!n48x_jopt_obj_nums(j, numKeys, nNum, strKeys, nStr)) return 0;
        if (++cnt > N48X_META_MAX_ROWS) return 0;
        n48x_jws(j);
        if (j->p < j->end && *j->p == ',') { j->p++; continue; }
        if (j->p < j->end && *j->p == ']') { j->p++; return 1; }
        return 0;
    }
}
static inline int n48x_meta_json_valid(const uint8_t *bytes, size_t len, char *why, size_t whyn) {
#define N48XM_BAD(MSG) do { if (why && whyn) snprintf(why, whyn, "%s", (MSG)); return 0; } while (0)
    if (!bytes || !n48x_meta_size_ok(len)) N48XM_BAD("meta size outside bounds");
    for (size_t i = 0; i < len; i++) if (bytes[i] == 0) N48XM_BAD("meta contains embedded NUL");
    n48x_jcur j = { (const char *)bytes, (const char *)bytes + len, why, whyn };
    n48x_jws(&j);
    if (j.p >= j.end || *j.p != '{') N48XM_BAD("the meta is not an object");
    j.p++; n48x_jws(&j);
    if (j.p < j.end && *j.p == '}') { j.p++; n48x_jws(&j); if (j.p != j.end) N48XM_BAD("trailing bytes after meta object"); return 1; }
    for (;;) {
        char k[64]; n48x_jws(&j);
        if (!n48x_jstr(&j, k, sizeof k)) N48XM_BAD("invalid key in meta object");
        n48x_jws(&j);
        if (j.p >= j.end || *j.p != ':') N48XM_BAD("missing ':' in meta object");
        j.p++;
        if (strcmp(k, "stage") == 0) {
            if (!n48x_jopt_str(&j)) N48XM_BAD("stage is not a string");
        } else if (strcmp(k, "bindings") == 0) {
            n48x_jws(&j);
            if (!n48x_jlit(&j, "null")) {
                if (j.p >= j.end || *j.p != '[') N48XM_BAD("bindings is not an array");
                j.p++; n48x_jws(&j);
                if (!(j.p < j.end && *j.p == ']')) {
                    size_t nb = 0;
                    for (;;) {
                        n48x_jws(&j);
                        if (j.p >= j.end || *j.p != '{') N48XM_BAD("a binding is not an object");
                        if (++nb > N48X_META_MAX_ROWS) N48XM_BAD("too many bindings");
                        j.p++; n48x_jws(&j);
                        if (!(j.p < j.end && *j.p == '}')) {
                            for (;;) {
                                char bk[64]; n48x_jws(&j);
                                if (!n48x_jstr(&j, bk, sizeof bk)) N48XM_BAD("invalid binding key");
                                n48x_jws(&j);
                                if (j.p >= j.end || *j.p != ':') N48XM_BAD("missing ':' in binding");
                                j.p++;
                                static const char *const dk[] = { "binding", "set", "count" };
                                static const char *const sk[] = { "lod_min_clamp", "lod_max_clamp" };
                                if (strcmp(bk, "kind") == 0) { if (!n48x_jopt_str(&j)) N48XM_BAD("a binding's kind is not a string"); }
                                else if (strcmp(bk, "metal_index") == 0) { if (!n48x_jopt_num(&j)) N48XM_BAD("a binding's metal_index is not a number"); }
                                else if (strcmp(bk, "descriptor") == 0) { if (!n48x_jopt_obj_nums(&j, dk, 3, NULL, 0)) N48XM_BAD("invalid binding descriptor"); }
                                else if (strcmp(bk, "static_sampler") == 0) { if (!n48x_jopt_obj_nums(&j, sk, 2, NULL, 0)) N48XM_BAD("invalid static_sampler"); }
                                else if (strcmp(bk, "embedded_source") == 0) { if (!n48x_jopt_obj_nums(&j, NULL, 0, NULL, 0)) N48XM_BAD("a binding's embedded_source is not an object"); }
                                else if (!n48x_jskip(&j, 3)) N48XM_BAD("malformed value in binding");
                                n48x_jws(&j);
                                if (j.p < j.end && *j.p == ',') { j.p++; continue; }
                                if (j.p < j.end && *j.p == '}') break;
                                N48XM_BAD("unclosed binding object");
                            }
                        }
                        j.p++; n48x_jws(&j);
                        if (j.p < j.end && *j.p == ',') { j.p++; continue; }
                        if (j.p < j.end && *j.p == ']') break;
                        N48XM_BAD("unclosed bindings array");
                    }
                }
                j.p++;
            }
        } else if (strcmp(k, "kernel_dispatch") == 0) {
            n48x_jws(&j);
            if (!n48x_jlit(&j, "null") && !(j.p < j.end && *j.p == '"' && n48x_jstr(&j, NULL, 0))) {
                if (j.p >= j.end || *j.p != '{') N48XM_BAD("kernel_dispatch is neither a string nor an object");
                j.p++; n48x_jws(&j);
                if (!(j.p < j.end && *j.p == '}')) {
                    for (;;) {
                        char kk[64]; n48x_jws(&j);
                        if (!n48x_jstr(&j, kk, sizeof kk)) N48XM_BAD("invalid kernel_dispatch key");
                        n48x_jws(&j);
                        if (j.p >= j.end || *j.p != ':') N48XM_BAD("missing ':' in kernel_dispatch");
                        j.p++;
                        static const char *const ok_[] = { "offset" };
                        if (strcmp(kk, "ThreadsDynamic") == 0) { if (!n48x_jopt_obj_nums(&j, ok_, 1, NULL, 0)) N48XM_BAD("invalid kernel_dispatch.ThreadsDynamic"); }
                        else if (!n48x_jskip(&j, 3)) N48XM_BAD("invalid value in kernel_dispatch");
                        n48x_jws(&j);
                        if (j.p < j.end && *j.p == ',') { j.p++; continue; }
                        if (j.p < j.end && *j.p == '}') break;
                        N48XM_BAD("unclosed kernel_dispatch object");
                    }
                }
                j.p++;
            }
        } else if (strcmp(k, "local_size") == 0) {
            if (!n48x_jopt_num_arr(&j, 3, 3)) N48XM_BAD("local_size is not an array of three numbers");
        } else if (strcmp(k, "rt72") == 0) {
            n48x_jws(&j);
            if (!n48x_jlit(&j, "null")) {
                if (j.p >= j.end || *j.p != '{') N48XM_BAD("rt72 is not an object");
                j.p++; n48x_jws(&j);
                if (!(j.p < j.end && *j.p == '}')) {
                    for (;;) {
                        char rk[64]; n48x_jws(&j);
                        if (!n48x_jstr(&j, rk, sizeof rk)) N48XM_BAD("invalid rt72 key");
                        n48x_jws(&j);
                        if (j.p >= j.end || *j.p != ':') N48XM_BAD("missing ':' in rt72");
                        j.p++;
                        static const char *const fnNum[] = { "id" }, *const fnStr[] = { "name", "sha" };
                        if (strcmp(rk, "signature") == 0 || strcmp(rk, "as_binding") == 0) { if (!n48x_jopt_num(&j)) N48XM_BAD("rt72 signature / as_binding is not a number"); }
                        else if (strcmp(rk, "tables") == 0 || strcmp(rk, "buffers") == 0) { if (!n48x_jopt_num_arr(&j, 0, N48X_META_MAX_ROWS)) N48XM_BAD("rt72 tables / buffers is not an array of numbers"); }
                        else if (strcmp(rk, "functions") == 0) { if (!n48x_jopt_rows(&j, fnNum, 1, fnStr, 2)) N48XM_BAD("rt72 functions invalid"); }
                        else if (strcmp(rk, "function_shas") == 0) {
                            n48x_jws(&j);
                            if (!n48x_jlit(&j, "null")) {
                                if (j.p >= j.end || *j.p != '{') N48XM_BAD("rt72 function_shas is not an object");
                                j.p++; n48x_jws(&j);
                                if (!(j.p < j.end && *j.p == '}')) {
                                    for (;;) {
                                        n48x_jws(&j);
                                        if (!n48x_jstr(&j, NULL, 0)) N48XM_BAD("invalid function_shas key");
                                        n48x_jws(&j);
                                        if (j.p >= j.end || *j.p != ':') N48XM_BAD("missing ':' in function_shas");
                                        j.p++;
                                        if (!n48x_jopt_str(&j)) N48XM_BAD("rt72 function_shas holds non-string");
                                        n48x_jws(&j);
                                        if (j.p < j.end && *j.p == ',') { j.p++; continue; }
                                        if (j.p < j.end && *j.p == '}') break;
                                        N48XM_BAD("unclosed function_shas");
                                    }
                                }
                                j.p++;
                            }
                        } else if (!n48x_jskip(&j, 3)) N48XM_BAD("malformed value in rt72");
                        n48x_jws(&j);
                        if (j.p < j.end && *j.p == ',') { j.p++; continue; }
                        if (j.p < j.end && *j.p == '}') break;
                        N48XM_BAD("unclosed rt72 object");
                    }
                }
                j.p++;
            }
        } else if (strcmp(k, "visible_table_version") == 0 || strcmp(k, "m104_workgroup_bytes") == 0) {
            if (!n48x_jopt_num(&j)) N48XM_BAD("visible_table_version / m104_workgroup_bytes is not a number");
        } else if (strcmp(k, "visible_candidates") == 0) {
            static const char *const vcNum[] = { "id" }, *const vcStr[] = { "symbol" };
            if (!n48x_jopt_rows(&j, vcNum, 1, vcStr, 1)) N48XM_BAD("visible_candidates invalid");
        } else if (strcmp(k, "visible_tables") == 0) {
            static const char *const vtNum[] = { "metal_index" };
            if (!n48x_jopt_rows(&j, vtNum, 1, NULL, 0)) N48XM_BAD("visible_tables invalid");
        } else {
            if (!n48x_jskip(&j, 2)) N48XM_BAD("malformed JSON value in meta");
        }
        n48x_jws(&j);
        if (j.p < j.end && *j.p == ',') { j.p++; continue; }
        if (j.p < j.end && *j.p == '}') { j.p++; break; }
        N48XM_BAD("unclosed meta object");
    }
    n48x_jws(&j);
    if (j.p != j.end) N48XM_BAD("trailing bytes after meta object");
    return 1;
#undef N48XM_BAD
}

static inline int n48x_run_spirv_val(const char *spirvValPath, const char *spvFile, char *why, size_t whyn) {
    const char *prog = spirvValPath && spirvValPath[0] ? spirvValPath : NULL;
    if (!prog) { const char *e = getenv("N48X_SPIRV_VAL"); if (e && e[0]) prog = e; }
    if (!prog) { const char *e = getenv("METAL2VULKAN_SPIRV_VAL"); if (e && e[0]) prog = e; }
    if (!prog && access("/usr/local/navi48/spirv-val", X_OK) == 0) prog = "/usr/local/navi48/spirv-val";
    if (!prog && access("/opt/homebrew/bin/spirv-val", X_OK) == 0) prog = "/opt/homebrew/bin/spirv-val";
    if (!prog && access("/usr/local/bin/spirv-val", X_OK) == 0) prog = "/usr/local/bin/spirv-val";
    if (!prog) prog = "spirv-val";

    int pfd[2] = { -1, -1 };
    if (pipe(pfd) != 0) { if (why && whyn) snprintf(why, whyn, "pipe failed for spirv-val"); return N48X_E_IO; }
    const pid_t pid = fork();
    if (pid < 0) { close(pfd[0]); close(pfd[1]); if (why && whyn) snprintf(why, whyn, "fork failed for spirv-val"); return N48X_E_IO; }
    if (pid == 0) {
        close(pfd[0]);
        (void)dup2(pfd[1], STDOUT_FILENO);
        (void)dup2(pfd[1], STDERR_FILENO);
        if (pfd[1] > STDERR_FILENO) close(pfd[1]);
        const int dn = open("/dev/null", O_RDONLY);
        if (dn >= 0) { (void)dup2(dn, STDIN_FILENO); if (dn > STDERR_FILENO) close(dn); }
        char *const av[] = { (char *)prog, (char *)"--target-env", (char *)"vulkan1.2", (char *)spvFile, NULL };
        execvp(prog, av);
        _exit(127);
    }
    close(pfd[1]);
    char msg[240]; size_t got = 0;
    while (got + 1 < sizeof msg) {
        const ssize_t r = read(pfd[0], msg + got, sizeof msg - 1 - got);
        if (r < 0) { if (errno == EINTR) continue; break; }
        if (r == 0) break;
        got += (size_t)r;
    }
    msg[got] = 0;
    close(pfd[0]);
    for (size_t i = 0; i < got; i++) if (msg[i] == '\n' || msg[i] == '\r') msg[i] = ' ';
    int st = 0;
    while (waitpid(pid, &st, 0) < 0) if (errno != EINTR) break;
    if (WIFEXITED(st) && WEXITSTATUS(st) == 0) return N48X_OK;
    if (WIFEXITED(st) && WEXITSTATUS(st) == 127) {
        if (why && whyn) snprintf(why, whyn, "spirv-val not executable (%s)", prog);
        return N48X_E_UNAVAILABLE;
    }
    if (why && whyn) snprintf(why, whyn, "spirv-val rejected staged module: %s", msg[0] ? msg : "non-zero exit");
    return N48X_E_REFUSED;
}

typedef struct { const n48x_deps *inner; } n48x_rv_wrap_ctx;
static inline int n48x_rv_air(void *c, const uint8_t *a, size_t n, char **t, size_t *l, char *e, size_t en) { const n48x_deps *d = ((const n48x_rv_wrap_ctx *)c)->inner; return d->air_to_text(d->ctx, a, n, t, l, e, en); }
static inline void n48x_rv_free_text(void *c, char *t) { const n48x_deps *d = ((const n48x_rv_wrap_ctx *)c)->inner; d->free_text(d->ctx, t); }
static inline int n48x_rv_xl(void *c, const char *ll, size_t llLen, const uint32_t *loc, uint8_t **spv, size_t *sl, uint8_t **meta, size_t *ml, char *e, size_t en) {
    n48x_fire_rv_hook(N48X_RV_STAGE_MID_TRANSLATE);
    const n48x_deps *d = ((const n48x_rv_wrap_ctx *)c)->inner;
    return d->translate(d->ctx, ll, llLen, loc, spv, sl, meta, ml, e, en);
}
static inline int n48x_rv_xl_linked(void *c, const char *ll, size_t llLen, const uint32_t *loc, const n48x_ldep_ll *deps, size_t nd, uint8_t **spv, size_t *sl, uint8_t **meta, size_t *ml, char *e, size_t en) {
    n48x_fire_rv_hook(N48X_RV_STAGE_MID_TRANSLATE);
    const n48x_deps *d = ((const n48x_rv_wrap_ctx *)c)->inner;
    return d->translate_linked(d->ctx, ll, llLen, loc, deps, nd, spv, sl, meta, ml, e, en);
}
static inline void n48x_rv_release(void *c, uint8_t *p, size_t n) { const n48x_deps *d = ((const n48x_rv_wrap_ctx *)c)->inner; d->release(d->ctx, p, n); }
static inline void n48x_rv_set_rsc(void *c, uint32_t r) { const n48x_deps *d = ((const n48x_rv_wrap_ctx *)c)->inner; if (d->set_rsc) d->set_rsc(d->ctx, r); }
static inline int n48x_rv_air_simp(void *c, const uint8_t *a, size_t n, char **t, size_t *l, char *e, size_t en) { const n48x_deps *d = ((const n48x_rv_wrap_ctx *)c)->inner; return d->air_to_text_simplified(d->ctx, a, n, t, l, e, en); }
static inline int n48x_rv_air_lvl(void *c, const uint8_t *a, size_t n, int lv, char **t, size_t *l, char *e, size_t en) { const n48x_deps *d = ((const n48x_rv_wrap_ctx *)c)->inner; return d->air_to_text_level(d->ctx, a, n, lv, t, l, e, en); }

static inline uint8_t *n48x_slurp_reg(const char *path, size_t maxBytes, size_t *lenOut) {
    if (lenOut) *lenOut = 0;
    const int fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return NULL;
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0 || (size_t)st.st_size > maxBytes) { close(fd); return NULL; }
    const size_t sz = (size_t)st.st_size;
    uint8_t *b = (uint8_t *)malloc(sz);
    if (!b) { close(fd); return NULL; }
    size_t got = 0;
    while (got < sz) {
        const ssize_t r = pread(fd, b + got, sz - got, (off_t)got);
        if (r < 0) { if (errno == EINTR) continue; break; }
        if (r == 0) break;
        got += (size_t)r;
    }
    close(fd);
    if (got != sz) { free(b); return NULL; }
    if (lenOut) *lenOut = sz;
    return b;
}
static inline void n48x_rm_flat_dir(const char *dpath) {
    if (!dpath || !dpath[0]) return;
    DIR *d = opendir(dpath);
    if (d) {
        struct dirent *e;
        while ((e = readdir(d)) != NULL) {
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
            char fp[N48X_PATH_MAX + 300]; struct stat st;
            if (snprintf(fp, sizeof fp, "%s/%s", dpath, e->d_name) < (int)sizeof fp && lstat(fp, &st) == 0 && S_ISREG(st.st_mode))
                (void)unlink(fp);
        }
        closedir(d);
    }
    (void)rmdir(dpath);
}

// Validates that top-level "stage" in a valid .meta.json matches expectedStage (vertex|fragment|kernel|compute, case-insensitive).
static inline int n48x_meta_stage_matches(const uint8_t *bytes, size_t len, const char *expectedStage, char *why, size_t whyn) {
    if (!expectedStage || !expectedStage[0]) return 1;
    const char *want = NULL;
    if (!strcasecmp(expectedStage, "vertex")) want = "Vertex";
    else if (!strcasecmp(expectedStage, "fragment")) want = "Fragment";
    else if (!strcasecmp(expectedStage, "kernel") || !strcasecmp(expectedStage, "compute")) want = "Kernel";
    else {
        if (why && whyn) snprintf(why, whyn, "unsupported expected stage '%s' (want vertex|fragment|kernel)", expectedStage);
        return 0;
    }
    n48x_jcur j = { (const char *)bytes, (const char *)bytes + len, why, whyn };
    n48x_jws(&j);
    if (j.p >= j.end || *j.p != '{') return 0;
    j.p++; n48x_jws(&j);
    if (j.p < j.end && *j.p == '}') {
        if (why && whyn) snprintf(why, whyn, "meta has no stage field (expected %s)", want);
        return 0;
    }
    for (;;) {
        char k[64]; n48x_jws(&j);
        if (!n48x_jstr(&j, k, sizeof k)) return 0;
        n48x_jws(&j);
        if (j.p >= j.end || *j.p != ':') return 0;
        j.p++; n48x_jws(&j);
        if (strcmp(k, "stage") == 0) {
            char val[64];
            if (!n48x_jstr(&j, val, sizeof val)) {
                if (why && whyn) snprintf(why, whyn, "meta stage field is missing or not a string (expected %s)", want);
                return 0;
            }
            if (strcmp(val, want) != 0) {
                if (why && whyn) snprintf(why, whyn, "meta stage '%s' does not match expected '%s'", val, want);
                return 0;
            }
            return 1;
        }
        if (!n48x_jskip(&j, 2)) return 0;
        n48x_jws(&j);
        if (j.p < j.end && *j.p == ',') { j.p++; continue; }
        if (j.p < j.end && *j.p == '}') break;
        return 0;
    }
    if (why && whyn) snprintf(why, whyn, "meta has no stage field (expected %s)", want);
    return 0;
}

// Section 4.1: Shared runtime-parity shader key derivation and cache version-directory verification.
// Matches Navi48CoreResources.m:n48_rsc_key, Navi48Pipelines.m:n48x_linkage_check + n48x_setup_locked, and n48x_link_sha.
static inline int n48x_compute_key_linked(const uint8_t *air, size_t airLen,
                                          const n48x_ldep *ld, size_t nld,
                                          char out[65], char *why, size_t whyn) {
    if (out) out[0] = 0;
    if (why && whyn) why[0] = 0;
    if (!out || !air || !n48x_air_size_ok(airLen)) {
        if (why && whyn) snprintf(why, whyn, "invalid entry AIR bitcode");
        return -1;
    }
    if (nld > N48X_MAX_DEPS || (nld && !ld)) {
        if (why && whyn) snprintf(why, whyn, "too many linked dependencies (%zu > %u)", nld, N48X_MAX_DEPS);
        return -1;
    }
    char entrySha[65];
    n48x_sha256_hex(air, airLen, entrySha);
    char (*depShas)[65] = NULL;
    const char **syms = NULL;
    const char **shas = NULL;
    if (nld > 0) {
        depShas = (char (*)[65])calloc(nld, sizeof *depShas);
        syms = (const char **)calloc(nld, sizeof *syms);
        shas = (const char **)calloc(nld, sizeof *shas);
        if (!depShas || !syms || !shas) {
            free(depShas); free(syms); free(shas);
            if (why && whyn) snprintf(why, whyn, "out of memory");
            return -1;
        }
        size_t totAir = 0;
        for (size_t i = 0; i < nld; i++) {
            if (!ld[i].symbol || !ld[i].symbol[0] || !ld[i].air || !n48x_air_size_ok(ld[i].airLen)) {
                free(depShas); free(syms); free(shas);
                if (why && whyn) snprintf(why, whyn, "linked dependency %zu has missing symbol or invalid AIR size", i);
                return -1;
            }
            totAir += ld[i].airLen;
            if (totAir > N48X_MAX_DEP_AIR) {
                free(depShas); free(syms); free(shas);
                if (why && whyn) snprintf(why, whyn, "linked dependencies exceed %u byte cap", N48X_MAX_DEP_AIR);
                return -1;
            }
            n48x_sha256_hex(ld[i].air, ld[i].airLen, depShas[i]);
            for (size_t k = 0; k < i; k++) {
                if (strcmp(syms[k], ld[i].symbol) == 0 && strcmp(depShas[k], depShas[i]) != 0) {
                    if (why && whyn) snprintf(why, whyn, "linked symbol '%s' maps to two different AIR bodies", ld[i].symbol);
                    free(depShas); free(syms); free(shas);
                    return -1;
                }
            }
            syms[i] = ld[i].symbol;
            shas[i] = depShas[i];
        }
    }
    const int rc = n48x_link_sha(out, entrySha, nld, syms, shas);
    free(depShas); free(syms); free(shas);
    if (rc != 0) {
        if (why && whyn) snprintf(why, whyn, "cannot form linked shader key");
        return -1;
    }
    return 0;
}

static inline int n48x_compute_shader_key(const uint8_t *air, size_t airLen,
                                          const n48x_ldep *ld, size_t nld, int linkedMode,
                                          uint32_t sampleCount, int sampleCountExplicit,
                                          const char *stage,
                                          char outSha[65], uint32_t *effectiveRscOut,
                                          char *why, size_t whyn) {
    if (outSha) outSha[0] = 0;
    if (effectiveRscOut) *effectiveRscOut = 0;
    if (why && whyn) why[0] = 0;
    if (!outSha || !air || !n48x_air_size_ok(airLen)) {
        if (why && whyn) snprintf(why, whyn, "invalid AIR bitcode");
        return -1;
    }
    if (sampleCount > 64u) {
        if (why && whyn) snprintf(why, whyn, "invalid sample count %u (expected 0..64)", (unsigned)sampleCount);
        return -1;
    }
    const int isKernel = (stage && stage[0] && (!strcasecmp(stage, "kernel") || !strcasecmp(stage, "compute")));
    if (isKernel && sampleCount != 0) {
        if (why && whyn) snprintf(why, whyn, "inconsistent context: compute/kernel stage cannot use non-zero --sample-count (%u)", (unsigned)sampleCount);
        return -1;
    }
    if (nld > 0 || linkedMode) {
        if (sampleCount != 0) {
            if (why && whyn) snprintf(why, whyn, "inconsistent context: linked pipeline key does not take non-zero --sample-count (%u)", (unsigned)sampleCount);
            return -1;
        }
        return n48x_compute_key_linked(air, airLen, ld, nld, outSha, why, whyn);
    }
    char plain[65];
    if (n48x_compute_key_plain(air, airLen, plain) != 0) {
        if (why && whyn) snprintf(why, whyn, "failed to hash AIR bitcode");
        return -1;
    }
    if (n48x_air_needs_rsc(air, airLen)) {
        if (sampleCount == 0) {
            if (why && whyn) snprintf(why, whyn, "missing required context: AIR references air.get_num_samples; specify non-zero --sample-count (1..64)%s",
                                      sampleCountExplicit ? " (got 0)" : "");
            return -1;
        }
        return n48x_compute_key_rsc(plain, air, airLen, sampleCount, outSha, effectiveRscOut);
    }
    return n48x_compute_key_rsc(plain, air, airLen, sampleCount, outSha, effectiveRscOut);
}

static inline int n48x_verify_reverify_key(const char *expectedSha,
                                           const uint8_t *air, size_t airLen,
                                           const n48x_ldep *ld, size_t nld, int linkedMode,
                                           uint32_t sampleCount, int sampleCountExplicit,
                                           const char *stage,
                                           char computedShaOut[65], uint32_t *effectiveRscOut,
                                           char *why, size_t whyn) {
    if (computedShaOut) computedShaOut[0] = 0;
    if (effectiveRscOut) *effectiveRscOut = 0;
    if (why && whyn) why[0] = 0;
    if (!n48x_sha_ok(expectedSha)) {
        if (why && whyn) snprintf(why, whyn, "expected --sha must be 64 lowercase hex characters");
        return N48X_E_REFUSED;
    }
    char computed[65]; uint32_t effRsc = 0;
    if (n48x_compute_shader_key(air, airLen, ld, nld, linkedMode, sampleCount, sampleCountExplicit,
                                stage, computed, &effRsc, why, whyn) != 0) {
        return N48X_E_REFUSED;
    }
    if (computedShaOut) memcpy(computedShaOut, computed, 65);
    if (effectiveRscOut) *effectiveRscOut = effRsc;
    if (strcmp(computed, expectedSha) != 0) {
        if (why && whyn) snprintf(why, whyn, "shader key mismatch: computed %.16s... from AIR/context does not match expected --sha %.16s...", computed, expectedSha);
        return N48X_E_REFUSED;
    }
    return N48X_OK;
}

static inline int n48x_compute_dir_key(const char *xlPath, const char *readerOverride,
                                       const char *osVersionOverride, char outKey[17],
                                       char *why, size_t whyn) {
    if (outKey) outKey[0] = 0;
    if (why && whyn) why[0] = 0;
    if (!outKey || !xlPath || !xlPath[0]) {
        if (why && whyn) snprintf(why, whyn, "missing translator dylib path for cache version key");
        return -1;
    }
    uint8_t xl[16], rd[16];
    memset(rd, 0, sizeof rd);
    if (!n48x_file_uuid(xlPath, xl)) {
        if (why && whyn) snprintf(why, whyn, "translator dylib '%s' is missing or has no LC_UUID", xlPath);
        return -1;
    }
    if (readerOverride && readerOverride[0]) {
        if (!n48x_file_uuid(readerOverride, rd)) {
            if (why && whyn) snprintf(why, whyn, "reader library '%s' is missing or has no LC_UUID", readerOverride);
            return -1;
        }
    } else {
        uuid_t cu;
        if (!_dyld_get_shared_cache_uuid(cu)) {
            if (why && whyn) snprintf(why, whyn, "cannot read dyld shared cache UUID for reader identity");
            return -1;
        }
        memcpy(rd, cu, 16);
    }
    char osvBuf[64] = "";
    const char *osv = osVersionOverride;
    if (!osv || !osv[0]) {
        size_t osn = sizeof osvBuf;
        if (sysctlbyname("kern.osversion", osvBuf, &osn, NULL, 0) != 0 || !osvBuf[0]) {
            if (why && whyn) snprintf(why, whyn, "cannot determine kern.osversion");
            return -1;
        }
        osv = osvBuf;
    }
    uint8_t ov[CC_SHA256_DIGEST_LENGTH];
    n48x_override_hash(ov);
    n48x_key(outKey, xl, rd, ov, osv);
    return 0;
}

static inline int n48x_parent_is_cache_root(const char *parent) {
    if (!parent || !parent[0]) return 0;
    size_t len = strlen(parent);
    while (len > 1 && parent[len - 1] == '/') len--;
    const char *base = parent;
    for (size_t i = len; i > 0; i--) { if (parent[i - 1] == '/') { base = parent + i; break; } }
    const size_t bl = (size_t)((parent + len) - base);
    return (bl == sizeof N48X_CACHE_SUB - 1 && memcmp(base, N48X_CACHE_SUB, bl) == 0) ||
           (bl == sizeof N48X_CACHE_SUB_LEGACY - 1 && memcmp(base, N48X_CACHE_SUB_LEGACY, bl) == 0);
}

static inline int n48x_extract_parent_dir(const char *dir, char parentOut[N48X_PATH_MAX]) {
    if (parentOut) parentOut[0] = 0;
    if (!dir || !dir[0]) return 0;
    size_t len = strlen(dir);
    while (len > 1 && dir[len - 1] == '/') len--;
    if (len >= N48X_PATH_MAX) return 0;
    const char *sl = NULL;
    for (size_t i = len; i > 0; i--) { if (dir[i - 1] == '/') { sl = dir + (i - 1); break; } }
    if (!sl || sl == dir) return 0;
    const size_t plen = (size_t)(sl - dir);
    if (plen == 0 || plen >= N48X_PATH_MAX) return 0;
    if (parentOut) { memcpy(parentOut, dir, plen); parentOut[plen] = 0; }
    return 1;
}

static inline int n48x_verify_dir_key(const char *dir, const char *xlPath, const char *readerOverride,
                                      const char *osVersionOverride, const char *expectedDirKeyOpt,
                                      int forceVerify, char computedKeyOut[17], char *why, size_t whyn) {
    if (computedKeyOut) computedKeyOut[0] = 0;
    if (why && whyn) why[0] = 0;
    char canonDir[N48X_PATH_MAX];
    if (!n48x_canonical_dir(dir, canonDir)) {
        if (why && whyn) snprintf(why, whyn, "cache directory '%s' is not an accessible non-symlink directory owned by current user", dir ? dir : "");
        return N48X_E_IO;
    }
    char canonPar[N48X_PATH_MAX], rawPar[N48X_PATH_MAX], vpar[N48X_PATH_MAX], vkey[17];
    const int hasCanonPar = n48x_extract_parent_dir(canonDir, canonPar);
    const int hasRawPar = n48x_extract_parent_dir(dir, rawPar);
    const int splitOk = n48x_split_canonical_ver_path(canonDir, vpar, vkey);
    const int autoVerify = (hasCanonPar && n48x_parent_is_cache_root(canonPar)) ||
                           (hasRawPar && n48x_parent_is_cache_root(rawPar));
    const int mustVerify = forceVerify || autoVerify ||
                           (osVersionOverride && osVersionOverride[0]) ||
                           (expectedDirKeyOpt && expectedDirKeyOpt[0]);
    if (!mustVerify) return N48X_OK;
    if (!splitOk) {
        if (why && whyn) snprintf(why, whyn, "cache directory '%s' does not end in a valid 16-hex version key", canonDir);
        return N48X_E_REFUSED;
    }
    char expected[17];
    if (n48x_compute_dir_key(xlPath, readerOverride, osVersionOverride, expected, why, whyn) != 0)
        return N48X_E_REFUSED;
    if (computedKeyOut) memcpy(computedKeyOut, expected, 17);
    if (expectedDirKeyOpt && expectedDirKeyOpt[0]) {
        if (!n48x_key_ok(expectedDirKeyOpt)) {
            if (why && whyn) snprintf(why, whyn, "invalid --expected-dir-key '%s' (must be 16 lowercase hex)", expectedDirKeyOpt);
            return N48X_E_REFUSED;
        }
        if (strcmp(expectedDirKeyOpt, expected) != 0) {
            if (why && whyn) snprintf(why, whyn, "expected dir key '%s' does not match runtime key '%s'", expectedDirKeyOpt, expected);
            return N48X_E_REFUSED;
        }
    }
    if (strcmp(vkey, expected) != 0) {
        if (why && whyn) snprintf(why, whyn, "cache dir version key '%s' does not match runtime key '%s' (translator/reader/overrides/osversion mismatch)", vkey, expected);
        return N48X_E_REFUSED;
    }
    return N48X_OK;
}

// Quarantine-preserving single-key reverify:
// NEVER unlinks <dir>/<sha>.crash or <dir>/<sha>.retry before reverifying! Holds Level-1 version LOCK_SH on target dir, snapshots
// the current published generation, runs translation + spirv-val + .meta.json (and optional expectedStage) validation inside an isolated
// private temporary staging directory while <sha>.crash remains intact in dir. ONLY when all checks pass, acquires <sha>.lock LOCK_EX,
// refuses to overwrite a newer published generation, atomically publishes generation-tagged .meta.json + .spv + .pub manifest, and
// ONLY THEN lifts .crash / .retry / .fail while still holding LOCK_EX. Any failure or SIGKILL leaves .crash / prior gen untouched.
static inline int n48x_reverify_one_stage(const n48x_deps *dp, const char *dir, const char *sha, const char *fname, const char *expectedStage,
                                          const uint8_t *air, size_t airLen, const n48x_ldep *ld, size_t nld, uint32_t rsc,
                                          const char *spirvValPath, uint64_t *genOut, char *err, size_t errn) {
    if (err && errn) err[0] = 0;
    if (genOut) *genOut = 0;
    if (!dp || !dp->air_to_text || !dp->translate || !dp->free_text || !dp->release) return N48X_E_UNAVAILABLE;
    if (!n48x_air_size_ok(airLen) || !air) { n48x_set_err(err, errn, "bitcode size outside 4 bytes .. 4 MiB%s", ""); return N48X_E_CAP; }
    if (!n48x_sha_ok(sha) || !dir || !dir[0] || n48xm_is(dir)) { n48x_set_err(err, errn, "bad sha or directory%s", ""); return N48X_E_IO; }
    char canonDir[N48X_PATH_MAX];
    if (!n48x_canonical_dir(dir, canonDir)) {
        n48x_set_err(err, errn, "cache directory unavailable%s", "");
        return N48X_E_IO;
    }
    if (rsc && !dp->set_rsc) { n48x_set_err(err, errn, "the translator library cannot take a raster sample count%s", ""); return N48X_E_UNAVAILABLE; }

    int targetVerFd = -1;
    char vpar[N48X_PATH_MAX], vkey[17];
    if (n48x_split_canonical_ver_path(canonDir, vpar, vkey)) {
        targetVerFd = n48x_ver_lock_sh(vpar, vkey);
        if (targetVerFd < 0) {
            n48x_set_err(err, errn, "cannot lock target cache version directory%s", "");
            return N48X_E_IO;
        }
    }

    // Snapshot currently published generation under LOCK_SH so an older reverify can never overwrite a newer published generation.
    uint64_t baseGen = 0;
    {
        const int rlock = n48x_key_lock_sh(canonDir, sha);
        if (rlock < 0) {
            n48x_ver_unlock(targetVerFd);
            n48x_set_err(err, errn, "cannot lock target shader key%s", "");
            return N48X_E_IO;
        }
        char pubP[N48X_PATH_MAX]; n48x_pub_t curPub;
        if (n48x_file_path(pubP, sizeof pubP, canonDir, sha, N48X_EXT_PUB) && n48x_parse_pub_file(pubP, &curPub, NULL) == 1)
            baseGen = curPub.gen;
        n48x_key_unlock(rlock);
    }

    const char *tbase = getenv("N48_TEST_TMP");
    if (!tbase || !tbase[0]) tbase = getenv("TMPDIR");
    if (!tbase || !tbase[0]) tbase = "/private/tmp";
    char stageDir[N48X_PATH_MAX];
    const size_t tbl = strlen(tbase);
    if (snprintf(stageDir, sizeof stageDir, "%s%sn48x-reverify.XXXXXX", tbase, tbase[tbl - 1] == '/' ? "" : "/") >= (int)sizeof stageDir || !mkdtemp(stageDir)) {
        n48x_ver_unlock(targetVerFd);
        n48x_set_err(err, errn, "cannot create isolated staging directory%s", "");
        return N48X_E_IO;
    }

    n48x_fire_rv_hook(N48X_RV_STAGE_BEFORE_TRANSLATE);

    n48x_rv_wrap_ctx wctx = { dp };
    n48x_deps wdp; memset(&wdp, 0, sizeof wdp);
    wdp.ctx = &wctx;
    wdp.air_to_text = n48x_rv_air;
    wdp.free_text = n48x_rv_free_text;
    wdp.translate = n48x_rv_xl;
    wdp.release = n48x_rv_release;
    wdp.translate_linked = dp->translate_linked ? n48x_rv_xl_linked : NULL;
    wdp.set_rsc = dp->set_rsc ? n48x_rv_set_rsc : NULL;
    wdp.air_to_text_simplified = dp->air_to_text_simplified ? n48x_rv_air_simp : NULL;
    wdp.air_to_text_level = dp->air_to_text_level ? n48x_rv_air_lvl : NULL;

    if (dp->set_rsc) dp->set_rsc(dp->ctx, rsc);
    int rc = n48x_translate_job_x(&wdp, stageDir, sha, fname, air, airLen, ld, nld, err, errn);
    if (dp->set_rsc && rsc) dp->set_rsc(dp->ctx, 0);
    if (rc != N48X_OK) { n48x_rm_flat_dir(stageDir); n48x_ver_unlock(targetVerFd); return rc; }

    char stSpv[N48X_PATH_MAX], why[320]; why[0] = 0;
    n48x_cache_pair_t stPair; memset(&stPair, 0, sizeof stPair);
    if (n48x_user_cache_read_pair_timed(stageDir, sha, -1, &stPair, why, sizeof why) != N48X_READ_OK) {
        if (!why[0]) snprintf(why, sizeof why, "staged output missing or corrupt");
        rc = N48X_E_IO;
        goto out;
    }
    if (stPair.gen > 0) {
        if (!n48x_gen_file_path(stSpv, sizeof stSpv, stageDir, sha, stPair.gen, N48X_EXT_SPV)) { rc = N48X_E_IO; goto out; }
    } else if (!n48x_file_path(stSpv, sizeof stSpv, stageDir, sha, N48X_EXT_SPV)) {
        rc = N48X_E_IO; goto out;
    }
    if (!n48_spv_valid(stPair.spv, stPair.spvLen, why, sizeof why)) { rc = N48X_E_REFUSED; goto out; }
    rc = n48x_run_spirv_val(spirvValPath, stSpv, why, sizeof why);
    if (rc != N48X_OK) goto out;
    if (!n48x_meta_json_valid(stPair.meta, stPair.metaLen, why, sizeof why)) { rc = N48X_E_REFUSED; goto out; }
    if (!n48x_meta_stage_matches(stPair.meta, stPair.metaLen, expectedStage, why, sizeof why)) { rc = N48X_E_REFUSED; goto out; }

    n48x_fire_rv_hook(N48X_RV_STAGE_PRE_PUBLISH);

    {
        const int klock = n48x_key_lock(canonDir, sha);
        if (klock < 0) { snprintf(why, sizeof why, "cannot lock target shader key"); rc = N48X_E_IO; goto out; }
        uint64_t pubGen = 0; int64_t pubDelta = 0;
        rc = n48x_publish_pair_locked_ex(canonDir, sha, stPair.meta, stPair.metaLen, stPair.spv, stPair.spvLen,
                                         baseGen, /*checkBaseGen=*/1, /*liftQuarantine=*/1, /*fireRvHooks=*/1,
                                         &pubGen, &pubDelta, why, sizeof why);
        n48x_key_unlock(klock);
        if (rc == N48X_OK) {
            if (genOut) *genOut = pubGen;
            (void)n48x_trim_maybe_delta(canonDir, N48X_CACHE_CAP, pubDelta);
        }
    }
out:
    n48x_cache_pair_free(&stPair);
    n48x_rm_flat_dir(stageDir);
    n48x_ver_unlock(targetVerFd);
    if (rc != N48X_OK && err && errn && why[0]) snprintf(err, errn, "%s", why);
    return rc;
}
static inline int n48x_reverify_one_x(const n48x_deps *dp, const char *dir, const char *sha, const char *fname, const uint8_t *air, size_t airLen,
                                      const n48x_ldep *ld, size_t nld, uint32_t rsc, const char *spirvValPath, char *err, size_t errn) {
    return n48x_reverify_one_stage(dp, dir, sha, fname, NULL, air, airLen, ld, nld, rsc, spirvValPath, NULL, err, errn);
}
static inline int n48x_reverify_one(const n48x_deps *dp, const char *dir, const char *sha, const char *fname, const uint8_t *air, size_t airLen, char *err, size_t errn) {
    return n48x_reverify_one_stage(dp, dir, sha, fname, NULL, air, airLen, NULL, 0, 0, NULL, NULL, err, errn);
}
// Key-verified single-key reverify: derives runtime-parity shader key from AIR + sampleCount + linked deps,
// asserts computed key == expectedSha BEFORE touching target dir or staging, and translates with effectiveRsc.
static inline int n48x_reverify_one_verified(const n48x_deps *dp, const char *dir, const char *expectedSha, const char *fname, const char *expectedStage,
                                             const uint8_t *air, size_t airLen, const n48x_ldep *ld, size_t nld, int linkedMode,
                                             uint32_t sampleCount, int sampleCountExplicit,
                                             const char *spirvValPath, uint64_t *genOut, char *err, size_t errn) {
    char computed[65]; uint32_t effRsc = 0;
    const int krc = n48x_verify_reverify_key(expectedSha, air, airLen, ld, nld, linkedMode, sampleCount, sampleCountExplicit,
                                             expectedStage, computed, &effRsc, err, errn);
    if (krc != N48X_OK) return krc;
    return n48x_reverify_one_stage(dp, dir, computed, fname, expectedStage, air, airLen, ld, nld, effRsc, spirvValPath, genOut, err, errn);
}

#include "n48_xlate_runtime.inc"

#endif /* N48_XLATE_H */
