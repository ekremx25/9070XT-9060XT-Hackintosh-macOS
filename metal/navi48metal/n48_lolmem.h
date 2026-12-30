// n48_lolmem.h (n48_lol.h; host test: test-lolmem.m): League of Legends makes ~2100 pipelines from ~420 shaders. Every one hashed the AIR of
// both functions, searched it for a few names, then read, hashed and parsed the same translated files again: 1.75 ms per stage, 6.4 s per game (29 Dec 2026).
//   1. the key of a function is remembered on the function object (its AIR never changes; Metal 217 does the same for kernels). A function whose key depends on
//      the pipeline's sample count is never remembered;
//   2. the module and its meta, checked once, are kept by key. Before each use the entry's manifest must still be the file that was read and no .crash may be there.
// Only entries of this process's own cache directory with a manifest are kept. Nobody writes to a module or a meta after the lookup.
#ifndef N48_LOLMEM_H
#define N48_LOLMEM_H
#import <Foundation/Foundation.h>
#import <objc/runtime.h>
#include <pthread.h>
#include <sys/stat.h>
#define N48LOLMEM_MAX_BYTES (64u << 20)
#define N48LOLMEM_MAX_ENTRIES 8192u
typedef struct { dev_t dev; ino_t ino; off_t size; struct timespec born; } n48lolmem_id;   // not the modification time: a hit refreshes it (n48x_touch_entry)
@interface N48LolMod : NSObject { @public n48lolmem_id id_; NSData *spv; NSDictionary *meta; } @end
@implementation N48LolMod @end
static struct { pthread_mutex_t mu; __strong NSMutableDictionary<NSString *, N48LolMod *> *tab; size_t bytes; } N48LM = { .mu = PTHREAD_MUTEX_INITIALIZER };
static char n48lolmem_kSha, n48lolmem_kPlain;

static inline NSString *n48lolmem_sha(id fn) { return fn ? objc_getAssociatedObject(fn, &n48lolmem_kSha) : nil; }
static inline void n48lolmem_note(id fn, NSString *plainSha, BOOL perSampleCount) {
    if (fn && plainSha && !perSampleCount) objc_setAssociatedObject(fn, &n48lolmem_kSha, plainSha, OBJC_ASSOCIATION_COPY);
}
// The function was found to be no ray function (n48_rt_spv's quick test, or the exact one that prints the AIR: about 1.5 ms a time).
static inline BOOL n48lolmem_plain(id fn) { return fn && objc_getAssociatedObject(fn, &n48lolmem_kPlain) != nil; }
static inline void n48lolmem_set_plain(id fn) { if (fn) objc_setAssociatedObject(fn, &n48lolmem_kPlain, @YES, OBJC_ASSOCIATION_RETAIN); }

// The entry's manifest as it is now. NO = none, or the entry is quarantined: nothing is kept or served.
static inline BOOL n48lolmem_look(const char *dir, const char *sha, n48lolmem_id *out) {
    char p[N48X_PATH_MAX]; struct stat s;
    if (!n48x_file_path(p, sizeof p, dir, sha, N48X_EXT_CRASH) || lstat(p, &s) == 0 || errno != ENOENT) return NO;
    if (!n48x_file_path(p, sizeof p, dir, sha, N48X_EXT_PUB) || lstat(p, &s) != 0 || !S_ISREG(s.st_mode)) return NO;
    *out = (n48lolmem_id){ s.st_dev, s.st_ino, s.st_size, s.st_birthtimespec };
    return YES;
}
static inline BOOL n48lolmem_same(const n48lolmem_id *a, const n48lolmem_id *b) {
    return a->dev == b->dev && a->ino == b->ino && a->size == b->size && a->born.tv_sec == b->born.tv_sec && a->born.tv_nsec == b->born.tv_nsec;
}
static inline void n48lolmem_drop_locked(NSString *key) {
    N48LolMod *m = N48LM.tab[key]; if (!m) return;
    N48LM.bytes -= m->spv.length; [N48LM.tab removeObjectForKey:key];
}
// now: what n48lolmem_look said just before.
static inline N48LolMod *n48lolmem_get(NSString *dir, NSString *sha, const n48lolmem_id *now) {
    NSString *key = [dir stringByAppendingPathComponent:sha];
    pthread_mutex_lock(&N48LM.mu);
    N48LolMod *m = N48LM.tab[key];
    if (m && !n48lolmem_same(&m->id_, now)) { n48lolmem_drop_locked(key); m = nil; }
    pthread_mutex_unlock(&N48LM.mu);
    return m;
}
// before: the manifest BEFORE the files were read. An entry replaced meanwhile no longer matches it and is read again.
static inline void n48lolmem_put(NSString *dir, NSString *sha, const n48lolmem_id *before, NSData *spv, NSDictionary *meta) {
    if (!spv.length || !meta) return;
    N48LolMod *m = [N48LolMod new]; m->id_ = *before; m->spv = spv; m->meta = meta;
    NSString *key = [dir stringByAppendingPathComponent:sha];
    pthread_mutex_lock(&N48LM.mu);
    if (!N48LM.tab) N48LM.tab = [NSMutableDictionary dictionary];
    n48lolmem_drop_locked(key);
    if (N48LM.tab.count < N48LOLMEM_MAX_ENTRIES && spv.length <= N48LOLMEM_MAX_BYTES - N48LM.bytes) { N48LM.tab[key] = m; N48LM.bytes += spv.length; }
    pthread_mutex_unlock(&N48LM.mu);
}
#endif
