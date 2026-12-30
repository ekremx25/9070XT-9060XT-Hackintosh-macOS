// n48_xlate_paths.inc — part of n48_xlate.h: cache paths, canonical directories and version locks
static inline size_t n48x_parent_path(char *out, size_t n, const char *userCacheDir) {
    if (!out || n == 0) return 0;
    out[0] = 0;
    if (!userCacheDir || !userCacheDir[0]) return 0;
    const size_t dl = strlen(userCacheDir);
    const int w = snprintf(out, n, "%s%s" N48X_CACHE_SUB, userCacheDir, userCacheDir[dl - 1] == '/' ? "" : "/");
    if (w <= 0 || (size_t)w >= n) { out[0] = 0; return 0; }
    return (size_t)w;
}
// <userCacheDir>/com.navi48.xlate-v2/<K>
static inline size_t n48x_dir_path(char *out, size_t n, const char *userCacheDir, const char *key) {
    if (!out || n == 0) return 0;
    out[0] = 0;
    if (!n48x_key_ok(key)) return 0;
    char p[N48X_PATH_MAX];
    if (!n48x_parent_path(p, sizeof p, userCacheDir)) return 0;
    const int w = snprintf(out, n, "%s/%s", p, key);
    if (w <= 0 || (size_t)w >= n) { out[0] = 0; return 0; }
    return (size_t)w;
}
// Legacy parent path (<userCacheDir>/com.navi48.xlate) for rollback/migration inspection only; v2 never writes into it.
static inline size_t n48x_legacy_parent_path(char *out, size_t n, const char *userCacheDir) {
    if (!out || n == 0) return 0;
    out[0] = 0;
    if (!userCacheDir || !userCacheDir[0]) return 0;
    const size_t dl = strlen(userCacheDir);
    const int w = snprintf(out, n, "%s%s" N48X_CACHE_SUB_LEGACY, userCacheDir, userCacheDir[dl - 1] == '/' ? "" : "/");
    if (w <= 0 || (size_t)w >= n) { out[0] = 0; return 0; }
    return (size_t)w;
}
// <dir>/<sha><ext>  with ext one of .spv .meta.json .fail .inflight .crash
#define N48X_EXT_SPV      ".spv"
#define N48X_EXT_META     ".meta.json"
#define N48X_EXT_FAIL     ".fail"
#define N48X_EXT_INFLIGHT ".inflight"
#define N48X_EXT_CRASH    ".crash"
#define N48X_EXT_RETRY    ".retry"   // Leftover dead .inflight history (v3 <tries_used> <backoff_until_sec> <last_tok>)
#define N48X_EXT_LOCK     ".lock"    // Persistent per-key flock mutex file; NEVER unlinked while version is live
#define N48X_EXT_PUB      ".pub"     // Atomic same-generation publish manifest ("v1 <gen> <spv_sha256> <meta_sha256> <spv_len> <meta_len>\n")
#define N48X_EXT_REFL     ".refl"   // The function's bindings (n48_airrefl.h, n48air_pack), under the PLAIN sha of its bitcode
#define N48X_EXT_VARY     ".vary"   // The stage's varyings (location + name), under the PLAIN sha of its bitcode
static inline size_t n48x_file_path(char *out, size_t n, const char *dir, const char *sha, const char *ext) {
    if (!out || n == 0) return 0;
    out[0] = 0;
    if (!dir || !n48x_sha_ok(sha) || !ext) return 0;
    const int w = snprintf(out, n, "%s/%s%s", dir, sha, ext);
    if (w <= 0 || (size_t)w >= n) { out[0] = 0; return 0; }
    return (size_t)w;
}
static inline size_t n48x_gen_file_path(char *out, size_t n, const char *dir, const char *sha, uint64_t gen, const char *ext) {
    if (!out || n == 0) return 0;
    out[0] = 0;
    if (!dir || !n48x_sha_ok(sha) || gen == 0 || !ext) return 0;
    const int w = snprintf(out, n, "%s/%s.g%llu%s", dir, sha, (unsigned long long)gen, ext);
    if (w <= 0 || (size_t)w >= n) { out[0] = 0; return 0; }
    return (size_t)w;
}
static inline size_t n48x_ver_locks_dir_path(char *out, size_t n, const char *parent) {
    if (!out || n == 0) return 0;
    out[0] = 0;
    if (!parent || !parent[0]) return 0;
    const int w = snprintf(out, n, "%s/" N48X_VER_LOCKS_DIR, parent);
    if (w <= 0 || (size_t)w >= n) { out[0] = 0; return 0; }
    return (size_t)w;
}
static inline size_t n48x_ver_lock_path(char *out, size_t n, const char *parent, const char *ver) {
    if (!out || n == 0) return 0;
    out[0] = 0;
    if (!parent || !parent[0] || !n48x_key_ok(ver)) return 0;
    const int w = snprintf(out, n, "%s/" N48X_VER_LOCKS_DIR "/%s" N48X_EXT_LOCK, parent, ver);
    if (w <= 0 || (size_t)w >= n) { out[0] = 0; return 0; }
    return (size_t)w;
}

// ---- the cache directory: created 0700, lstat-checked (a real directory owned by the caller, never a symlink) ----
// mkdir (EEXIST is fine), then lstat: only a real directory owned by euid passes. 0 = ok.
static inline int n48x_mkdir_checked(const char *path) {
    if (mkdir(path, 0700) != 0 && errno != EEXIST) return -1;
    struct stat st;
    if (lstat(path, &st) != 0 || !S_ISDIR(st.st_mode) || S_ISLNK(st.st_mode) || st.st_uid != geteuid()) return -1;
    return 0;
}
// Canonicalizes an existing, non-symlink, euid-owned directory path into canonOut.
// Strips trailing '/' and '/.' BEFORE leaf lstat so a symlinked leaf with trailing '/' or '/.'
// is rejected as S_ISLNK, while real directories accessed via relative paths, trailing '/.',
// '..', or symlinked parents resolve to their canonical path and match (st_dev, st_ino).
static inline int n48x_canonical_dir(const char *dir, char canonOut[N48X_PATH_MAX]) {
    if (canonOut) canonOut[0] = 0;
    if (!dir || !dir[0] || n48xm_is(dir)) { errno = EINVAL; return 0; }
    const size_t rawLen = strlen(dir);
    if (rawLen >= N48X_PATH_MAX) { errno = ENAMETOOLONG; return 0; }
    char leafCheck[N48X_PATH_MAX];
    memcpy(leafCheck, dir, rawLen + 1);
    size_t len = rawLen;
    for (;;) {
        while (len > 1 && leafCheck[len - 1] == '/') len--;
        if (len > 2 && leafCheck[len - 2] == '/' && leafCheck[len - 1] == '.') {
            len -= 2;
            continue;
        }
        break;
    }
    leafCheck[len] = 0;
    struct stat orig;
    if (lstat(leafCheck, &orig) != 0) return 0;
    if (!S_ISDIR(orig.st_mode) || S_ISLNK(orig.st_mode) || orig.st_uid != geteuid()) {
        errno = S_ISLNK(orig.st_mode) ? ELOOP : (!S_ISDIR(orig.st_mode) ? ENOTDIR : EACCES);
        return 0;
    }
    char rp[PATH_MAX];
    if (!realpath(leafCheck, rp)) return 0;
    const size_t rlen = strlen(rp);
    if (rlen == 0 || rlen >= N48X_PATH_MAX) { errno = ENAMETOOLONG; return 0; }
    struct stat cst;
    if (lstat(rp, &cst) != 0 || !S_ISDIR(cst.st_mode) || S_ISLNK(cst.st_mode) ||
        cst.st_uid != geteuid() || cst.st_dev != orig.st_dev || cst.st_ino != orig.st_ino) {
        errno = EACCES;
        return 0;
    }
    if (canonOut) memcpy(canonOut, rp, rlen + 1);
    return 1;
}
static inline int n48x_split_canonical_ver_path(const char *canon, char parentOut[N48X_PATH_MAX], char verOut[17]) {
    if (parentOut) parentOut[0] = 0;
    if (verOut) verOut[0] = 0;
    if (!canon || canon[0] != '/') return 0;
    size_t len = strlen(canon);
    while (len > 1 && canon[len - 1] == '/') len--;
    if (len >= N48X_PATH_MAX) return 0;
    const char *sl = NULL;
    for (size_t i = len; i > 0; i--) { if (canon[i - 1] == '/') { sl = canon + (i - 1); break; } }
    if (!sl || sl == canon) return 0;
    const size_t vlen = (size_t)((canon + len) - (sl + 1));
    if (vlen != 16) return 0;
    char vbuf[17]; memcpy(vbuf, sl + 1, 16); vbuf[16] = 0;
    if (!n48x_key_ok(vbuf)) return 0;
    const size_t plen = (size_t)(sl - canon);
    if (plen == 0 || plen >= N48X_PATH_MAX) return 0;
    char pbuf[N48X_PATH_MAX]; memcpy(pbuf, canon, plen); pbuf[plen] = 0;
    if (!strcmp(pbuf, "/") || !strcmp(pbuf, "/tmp") || !strcmp(pbuf, "/private/tmp")) return 0;
    struct stat pst;
    if (lstat(pbuf, &pst) != 0 || !S_ISDIR(pst.st_mode) || S_ISLNK(pst.st_mode) || pst.st_uid != geteuid()) return 0;
    if (parentOut) memcpy(parentOut, pbuf, plen + 1);
    if (verOut) memcpy(verOut, vbuf, 17);
    return 1;
}
// Splits "<parent>/<16-hex-ver>" when parent is a real euid-owned directory (never "/", "/tmp", "/private/tmp").
// Canonicalizes existing directories so relative paths ("./<ver>", "<ver>", "."), trailing "/.", "..", and
// symlinked parents all resolve to their canonical parent and acquire Level-1 .ver-locks/<ver>.lock.
// When dir does not exist yet (ENOENT, e.g. hot-deploy recovery recreating a pruned dir), canonicalizes its parent.
static inline int n48x_split_ver_dir(const char *dir, char parentOut[N48X_PATH_MAX], char verOut[17]) {
    if (parentOut) parentOut[0] = 0;
    if (verOut) verOut[0] = 0;
    if (!dir || !dir[0] || n48xm_is(dir)) return 0;
    char canon[N48X_PATH_MAX];
    if (n48x_canonical_dir(dir, canon)) {
        return n48x_split_canonical_ver_path(canon, parentOut, verOut);
    }
    if (errno != ENOENT) return 0;
    size_t len = strlen(dir);
    while (len > 1 && dir[len - 1] == '/') len--;
    if (len >= N48X_PATH_MAX) return 0;
    const char *sl = NULL;
    for (size_t i = len; i > 0; i--) { if (dir[i - 1] == '/') { sl = dir + (i - 1); break; } }
    const char *vstart = sl ? (sl + 1) : dir;
    const size_t vlen = (size_t)((dir + len) - vstart);
    if (vlen != 16) return 0;
    char vbuf[17]; memcpy(vbuf, vstart, 16); vbuf[16] = 0;
    if (!n48x_key_ok(vbuf)) return 0;
    char rawPar[N48X_PATH_MAX];
    if (!sl) {
        rawPar[0] = '.'; rawPar[1] = 0;
    } else if (sl == dir) {
        return 0;
    } else {
        const size_t plen = (size_t)(sl - dir);
        if (plen == 0 || plen >= N48X_PATH_MAX) return 0;
        memcpy(rawPar, dir, plen); rawPar[plen] = 0;
    }
    char canonPar[N48X_PATH_MAX];
    if (!n48x_canonical_dir(rawPar, canonPar)) return 0;
    if (!strcmp(canonPar, "/") || !strcmp(canonPar, "/tmp") || !strcmp(canonPar, "/private/tmp")) return 0;
    if (parentOut) snprintf(parentOut, N48X_PATH_MAX, "%s", canonPar);
    if (verOut) memcpy(verOut, vbuf, 17);
    return 1;
}
// Bounded flock helper: timeoutMs < 0 blocks; timeoutMs == 0 is non-blocking; timeoutMs > 0 polls with capped backoff until monotonic deadline.
static inline int n48x_flock_bounded(int fd, int op, int timeoutMs) {
    for (;;) {
        if (flock(fd, op | LOCK_NB) == 0) return 0;
        if (errno == EINTR) continue;
        if (errno != EWOULDBLOCK && errno != EAGAIN) return -1;
        break;
    }
    if (timeoutMs == 0) { errno = EWOULDBLOCK; return -1; }
    if (timeoutMs < 0) {
        while (flock(fd, op) != 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        return 0;
    }
    struct timespec startTs;
    if (clock_gettime(CLOCK_MONOTONIC, &startTs) != 0) { errno = EWOULDBLOCK; return -1; }
    const uint64_t startNs = (uint64_t)startTs.tv_sec * 1000000000ull + (uint64_t)startTs.tv_nsec;
    const uint64_t limitNs = (uint64_t)timeoutMs * 1000000ull;
    unsigned stepUs = 1000u;
    for (;;) {
        struct timespec nowTs;
        if (clock_gettime(CLOCK_MONOTONIC, &nowTs) != 0) { errno = ETIMEDOUT; return -1; }
        const uint64_t nowNs = (uint64_t)nowTs.tv_sec * 1000000000ull + (uint64_t)nowTs.tv_nsec;
        const uint64_t elapsed = (nowNs >= startNs) ? (nowNs - startNs) : 0;
        if (elapsed >= limitNs) { errno = ETIMEDOUT; return -1; }
        const uint64_t remUs = (limitNs - elapsed) / 1000ull;
        const useconds_t nap = (useconds_t)(remUs < stepUs ? (remUs ? remUs : 1u) : stepUs);
        usleep(nap);
        if (stepUs < 10000u) stepUs *= 2u;
        for (;;) {
            if (flock(fd, op | LOCK_NB) == 0) return 0;
            if (errno == EINTR) continue;
            if (errno != EWOULDBLOCK && errno != EAGAIN) return -1;
            break;
        }
    }
}
// Level-1 version lock stored OUTSIDE swept version dirs: <parent>/.ver-locks/<ver>.lock.
// Active version users hold LOCK_SH; GC requests non-blocking LOCK_EX|LOCK_NB and skips busy versions.
// Verifies fstat(fd) == lstat(path) with st_nlink > 0 after flock so an unlinked lock inode is never treated as live.
static inline int n48x_ver_lock_acquire(const char *parent, const char *ver, int exclusive, int timeoutMs) {
    char vdir[N48X_PATH_MAX], vpath[N48X_PATH_MAX];
    if (!n48x_ver_locks_dir_path(vdir, sizeof vdir, parent) || !n48x_ver_lock_path(vpath, sizeof vpath, parent, ver)) {
        errno = EINVAL;
        return -1;
    }
    for (int attempt = 0; attempt < 32; attempt++) {
        int fd = open(vpath, O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (fd < 0 && errno == ENOENT && n48x_mkdir_checked(vdir) == 0)
            fd = open(vpath, O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (fd < 0) return -1;
        struct stat fst, lst;
        if (fstat(fd, &fst) != 0 || !S_ISREG(fst.st_mode)) { close(fd); errno = EINVAL; return -1; }
        if (n48x_flock_bounded(fd, exclusive ? LOCK_EX : LOCK_SH, timeoutMs) != 0) {
            const int e = errno;
            close(fd);
            errno = e;
            return -1;
        }
        if (fstat(fd, &fst) == 0 && fst.st_nlink > 0 &&
            lstat(vpath, &lst) == 0 && S_ISREG(lst.st_mode) &&
            fst.st_dev == lst.st_dev && fst.st_ino == lst.st_ino) {
            return fd;
        }
        (void)flock(fd, LOCK_UN);
        close(fd);
    }
    errno = EAGAIN;
    return -1;
}
static inline int n48x_ver_lock_sh(const char *parent, const char *ver) { return n48x_ver_lock_acquire(parent, ver, 0, -1); }
static inline int n48x_ver_lock_sh_timed(const char *parent, const char *ver, int timeoutMs) { return n48x_ver_lock_acquire(parent, ver, 0, timeoutMs); }
static inline int n48x_ver_lock_ex_nb(const char *parent, const char *ver) { return n48x_ver_lock_acquire(parent, ver, 1, 0); }
static inline void n48x_ver_unlock(int fd) { if (fd >= 0) { (void)flock(fd, LOCK_UN); (void)close(fd); } }

typedef struct { char ver[17]; int64_t mtime; } n48x_ver_cand_t;
static inline int n48x_ver_cand_cmp(const void *a, const void *b) {
    const n48x_ver_cand_t *x = (const n48x_ver_cand_t *)a, *y = (const n48x_ver_cand_t *)b;
    if (x->mtime != y->mtime) return x->mtime < y->mtime ? -1 : 1;
    return strcmp(x->ver, y->ver);
}
static inline void n48x_sweep_reg_tree_1(const char *sub) {
    DIR *sd = opendir(sub);
    if (!sd) return;
    struct dirent *f;
    while ((f = readdir(sd)) != NULL) {
        if (!strcmp(f->d_name, ".") || !strcmp(f->d_name, "..")) continue;
        char fp[N48X_PATH_MAX + 300]; struct stat fs;
        if (snprintf(fp, sizeof fp, "%s/%s", sub, f->d_name) >= (int)sizeof fp) continue;
        if (lstat(fp, &fs) != 0) continue;
        if (S_ISREG(fs.st_mode)) {
            (void)unlink(fp);
        } else if (S_ISDIR(fs.st_mode) && !S_ISLNK(fs.st_mode) && fs.st_uid == geteuid() && strcmp(f->d_name, "failed-inputs") == 0) {
            DIR *fd2 = opendir(fp);
            if (fd2) {
                struct dirent *f2;
                while ((f2 = readdir(fd2)) != NULL) {
                    if (!strcmp(f2->d_name, ".") || !strcmp(f2->d_name, "..")) continue;
                    char fp2[N48X_PATH_MAX + 300]; struct stat fs2;
                    if (snprintf(fp2, sizeof fp2, "%s/%s", fp, f2->d_name) < (int)sizeof fp2 && lstat(fp2, &fs2) == 0 && S_ISREG(fs2.st_mode))
                        (void)unlink(fp2);
                }
                closedir(fd2);
            }
            (void)rmdir(fp);
        }
    }
    closedir(sd);
}
// Safe stale-version GC: keeps `keep_ver` unconditionally plus at most `max_keep` total version directories (0 or 1 = reclaim all inactive others).
// Before sweeping any sibling version <other>, acquires non-blocking flock(LOCK_EX|LOCK_NB) on <parent>/.ver-locks/<other>.lock; if ANY process
// holds LOCK_SH on <other> (active reader, writer, marker, or direct key_lock holder), LOCK_EX|LOCK_NB returns EWOULDBLOCK and <other> is skipped untouched.
// Symlinks, dotfiles, .ver-locks, and non-euid directories are never touched. Returns the number of version directories reclaimed.
static inline int n48x_gc_stale_versions(const char *parent, const char *keep_ver, size_t max_keep) {
    if (!parent || !parent[0]) return 0;
    struct stat pst;
    if (lstat(parent, &pst) != 0 || !S_ISDIR(pst.st_mode) || S_ISLNK(pst.st_mode) || pst.st_uid != geteuid()) return 0;
    DIR *d = opendir(parent);
    if (!d) return 0;
    size_t cap = 16, cnt = 0;
    n48x_ver_cand_t *cands = (n48x_ver_cand_t *)malloc(cap * sizeof *cands);
    if (!cands) { closedir(d); return 0; }
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        const char *nm = e->d_name;
        if (nm[0] == '.' || !strcmp(nm, N48X_VER_LOCKS_DIR)) continue;
        if (keep_ver && keep_ver[0] && !strcmp(nm, keep_ver)) continue;
        if (!n48x_key_ok(nm)) continue;
        char sub[N48X_PATH_MAX]; struct stat st;
        if (snprintf(sub, sizeof sub, "%s/%s", parent, nm) >= (int)sizeof sub) continue;
        if (lstat(sub, &st) != 0 || !S_ISDIR(st.st_mode) || S_ISLNK(st.st_mode) || st.st_uid != geteuid()) continue;
        int64_t mt = (int64_t)st.st_mtimespec.tv_sec;
        if (cnt == cap) {
            n48x_ver_cand_t *g = (n48x_ver_cand_t *)realloc(cands, cap * 2 * sizeof *cands);
            if (!g) break;
            cands = g; cap *= 2;
        }
        memcpy(cands[cnt].ver, nm, 17);
        cands[cnt].mtime = mt;
        cnt++;
    }
    closedir(d);
    if (cnt > 1) qsort(cands, cnt, sizeof *cands, n48x_ver_cand_cmp);

    const size_t allowed_others = (keep_ver && keep_ver[0]) ? (max_keep > 1 ? max_keep - 1 : 0) : max_keep;
    size_t remaining = cnt;
    int removed = 0;
    for (size_t i = 0; i < cnt && remaining > allowed_others; i++) {
        const int vfd = n48x_ver_lock_ex_nb(parent, cands[i].ver);
        if (vfd < 0) continue;   // busy (active LOCK_SH holder) or unavailable: skip completely
        char sub[N48X_PATH_MAX]; struct stat st;
        if (snprintf(sub, sizeof sub, "%s/%s", parent, cands[i].ver) < (int)sizeof sub &&
            lstat(sub, &st) == 0 && S_ISDIR(st.st_mode) && !S_ISLNK(st.st_mode) && st.st_uid == geteuid()) {
            n48x_sweep_reg_tree_1(sub);
            if (rmdir(sub) == 0) {
                removed++;
                remaining--;
                // Reclaim version lock file ONLY after rmdir(sub) succeeded and while still holding LOCK_EX.
                char vlp[N48X_PATH_MAX];
                if (n48x_ver_lock_path(vlp, sizeof vlp, parent, cands[i].ver)) (void)unlink(vlp);
            }
        }
        n48x_ver_unlock(vfd);
    }
    free(cands);

    // Reclaim orphaned .ver-locks/<ver>.lock files whose version directory no longer exists (bounds file count).
    char vdir[N48X_PATH_MAX];
    if (n48x_ver_locks_dir_path(vdir, sizeof vdir, parent)) {
        DIR *vd = opendir(vdir);
        if (vd) {
            struct dirent *ve;
            const size_t lel = sizeof N48X_EXT_LOCK - 1;
            while ((ve = readdir(vd)) != NULL) {
                const size_t nl = strlen(ve->d_name);
                if (nl != 16 + lel || strcmp(ve->d_name + 16, N48X_EXT_LOCK) != 0) continue;
                char ver[17]; memcpy(ver, ve->d_name, 16); ver[16] = 0;
                if (!n48x_key_ok(ver) || (keep_ver && !strcmp(ver, keep_ver))) continue;
                char sub[N48X_PATH_MAX]; struct stat sst;
                if (snprintf(sub, sizeof sub, "%s/%s", parent, ver) >= (int)sizeof sub) continue;
                if (lstat(sub, &sst) == 0 || errno != ENOENT) continue;
                const int vfd = n48x_ver_lock_ex_nb(parent, ver);
                if (vfd < 0) continue;
                if (lstat(sub, &sst) != 0 && errno == ENOENT) {
                    char vlp[N48X_PATH_MAX];
                    if (n48x_ver_lock_path(vlp, sizeof vlp, parent, ver)) (void)unlink(vlp);
                }
                n48x_ver_unlock(vfd);
            }
            closedir(vd);
        }
    }
    return removed;
}
// Legacy entry point: delegates to version-lock-protected GC (reclaims only inactive sibling version dirs).
static inline int n48x_remove_old_keys(const char *parent, const char *keep) {
    return n48x_gc_stale_versions(parent, keep, 0);
}
// parent + parent/.ver-locks + parent/<key> exist and pass lstat checks. NEVER deletes sibling version directories during init! 0 = ready.
static inline int n48x_prepare_dirs(const char *parent, const char *dir, const char *key) {
    if (n48x_mkdir_checked(parent) != 0) return -1;
    char vdir[N48X_PATH_MAX];
    if (!n48x_ver_locks_dir_path(vdir, sizeof vdir, parent) || n48x_mkdir_checked(vdir) != 0) return -1;
    if (n48x_mkdir_checked(dir) != 0) return -1;
    (void)key;
    return 0;
}
// roadmap-4k160 Metal 33: can THIS process create, write and remove a file in dir? A directory can exist, be ours and pass every lstat check
// while the process's sandbox still denies writing into it: Chromium's GPU process may read the user cache directory but not write it, so
// every translation stopped at "cannot create the crash marker" and fell back (Edge 157, 2026-11-10). 1 = writable, 0 = not.
static inline int n48x_dir_writable(const char *dir) {
    char probe[N48X_PATH_MAX];
    const int w = snprintf(probe, sizeof probe, "%s/.n48w.%d", dir ? dir : "", (int)getpid());
    if (!dir || !dir[0] || w <= 0 || (size_t)w >= sizeof probe) return 0;
    // (B1) the probe performs the SAME sequence as n48x_write_atomic (create 0644, write, close, rename over a name, unlink),
    // so a sandbox that allows creating but denies the rename is caught here and the fallback directory is used instead.
    char moved[N48X_PATH_MAX + 4];
    const int w2 = snprintf(moved, sizeof moved, "%s.r", probe);
    if (w2 <= 0 || (size_t)w2 >= sizeof moved) return 0;
    (void)unlink(moved);
    const int fd = open(probe, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0644);
    if (fd < 0) return errno == EEXIST ? (unlink(probe) == 0) : 0;
    const int fl = (flock(fd, LOCK_EX | LOCK_NB) == 0 && flock(fd, LOCK_UN) == 0);
    const ssize_t n = write(fd, "1", 1);
    const int c = close(fd);
    const int r = rename(probe, moved);
    const int u = unlink(r == 0 ? moved : probe);
    return fl && n == 1 && c == 0 && r == 0 && u == 0;
}
// The second parent for a sandboxed process: <user temp dir>/TemporaryItems/ - the one place Chromium's GPU sandbox (sandbox/policy/mac/gpu.sb)
// lets a GPU process create, write and unlink files. out gets "<temp>/TemporaryItems/" (with the slash); 0 when temp is empty or too long.
static inline size_t n48x_sandbox_cache_base(char *out, size_t n, const char *userTempDir) {
    if (!out || !n || !userTempDir || !userTempDir[0]) return 0;
    const size_t dl = strlen(userTempDir);
    const int w = snprintf(out, n, "%s%sTemporaryItems/", userTempDir, userTempDir[dl - 1] == '/' ? "" : "/");
    return (w > 0 && (size_t)w < n) ? (size_t)w : 0;
}
// Section 4.2: prepares the isolated v2 cache directory (<parent>/<key>) AND acquires Level-1 LOCK_SH on <parent>/.ver-locks/<key>.lock.
// Falls back from ucd -> <tmpd>/TemporaryItems -> mem:<key> whenever dir prep, writability probe, OR version lock acquisition fails.
// NEVER selects an on-disk cache directory without a held verLockFd >= 0!
// Returns: 1 = primary ucd ready, 2 = TemporaryItems fallback ready, 3 = degraded to MEMORY ONLY ("mem:<key>", *verLockFdOut = -1), -1 = bad args.
static inline int n48x_setup_ver_dir(const char *ucd, const char *tmpd, const char *key, int lockTimeoutMs,
                                     char dirOut[N48X_PATH_MAX], int *verLockFdOut, int *lockErrOut) {
    if (verLockFdOut) *verLockFdOut = -1;
    if (lockErrOut) *lockErrOut = 0;
    if (!dirOut || !n48x_key_ok(key)) return -1;
    dirOut[0] = 0;
    int lastErr = 0;
    char parent[N48X_PATH_MAX];
    if (ucd && ucd[0] && n48x_parent_path(parent, sizeof parent, ucd) && n48x_dir_path(dirOut, N48X_PATH_MAX, ucd, key)) {
        if (n48x_prepare_dirs(parent, dirOut, key) == 0 && n48x_dir_writable(dirOut)) {
            const int vfd = n48x_ver_lock_sh_timed(parent, key, lockTimeoutMs);
            if (vfd >= 0) {
                if (verLockFdOut) *verLockFdOut = vfd;
                return 1;
            }
            lastErr = errno;
        } else {
            lastErr = errno;
        }
    }
    char base[N48X_PATH_MAX];
    if (tmpd && tmpd[0] && n48x_sandbox_cache_base(base, sizeof base, tmpd) && n48x_mkdir_checked(base) == 0 &&
        n48x_parent_path(parent, sizeof parent, base) && n48x_dir_path(dirOut, N48X_PATH_MAX, base, key)) {
        if (n48x_prepare_dirs(parent, dirOut, key) == 0 && n48x_dir_writable(dirOut)) {
            const int vfd = n48x_ver_lock_sh_timed(parent, key, lockTimeoutMs);
            if (vfd >= 0) {
                if (verLockFdOut) *verLockFdOut = vfd;
                return 2;
            }
            lastErr = errno;
        } else {
            lastErr = errno;
        }
    }
    snprintf(dirOut, N48X_PATH_MAX, N48XM_PREFIX "%s", key);
    if (verLockFdOut) *verLockFdOut = -1;
    if (lockErrOut) *lockErrOut = lastErr;
    return 3;
}

// ======================================================================================================================================================================
// 4. Size caps (section 1.5)
// ======================================================================================================================================================================
static inline int n48x_air_size_ok(size_t n) { return n >= 4 && n <= N48X_MAX_AIR; }
static inline int n48x_ll_size_ok(size_t n)  { return n >= 1 && n <= N48X_MAX_LL; }
static inline int n48x_spv_size_ok(size_t n) { return n >= 20 && (n & 3u) == 0 && n <= N48X_MAX_SPV; }
static inline int n48x_meta_size_ok(size_t n) { return n >= 2 && n <= N48X_MAX_META; }
