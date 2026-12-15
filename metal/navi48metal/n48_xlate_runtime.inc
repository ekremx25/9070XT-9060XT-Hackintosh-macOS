// n48_xlate_runtime.inc — part of n48_xlate.h: LLVM reader, translator binding and retry queue
// ======================================================================================================================================================================
// 11. The reader: Apple's LLVM from the OS (section 1.1, option A)
// ======================================================================================================================================================================
typedef struct {
    void *h; char path[N48X_PATH_MAX];
    void *(*ContextCreate)(void);
    void (*ContextDispose)(void *);
    void (*ContextSetDiagnosticHandler)(void *, void (*)(void *, void *), void *);
    void *(*CreateMemoryBufferWithMemoryRangeCopy)(const char *, size_t, const char *);
    void (*DisposeMemoryBuffer)(void *);
    int (*ParseBitcodeInContext2)(void *, void *, void **);
    char *(*PrintModuleToString)(void *);
    void (*DisposeModule)(void *);
    void (*DisposeMessage)(char *);
    char *(*GetDiagInfoDescription)(void *);
    void (*SetOpaquePointers)(void *, int);   // OPTIONAL 11th symbol, llvm::LLVMContext::setOpaquePointers(bool) const (LLVM 15/16's public C++ method, exported by GPUCompiler's libLLVM): see n48x_reader_bind
    // Metal 144, all OPTIONAL: the new pass manager's C entry (LLVMRunPasses) and its options, for the loop-simplify retry.
    void *(*RunPasses)(void *module, const char *passes, void *targetMachine, void *options);
    void *(*CreatePassBuilderOptions)(void);
    void (*DisposePassBuilderOptions)(void *);
    void (*ConsumeError)(void *);
} n48x_reader;

static inline int n48x_reader_bind(n48x_reader *r, void *h) {
#define N48X_SYM(F) do { *(void **)&r->F = dlsym(h, "LLVM" #F); if (!r->F) return 0; } while (0)
    N48X_SYM(ContextCreate); N48X_SYM(ContextDispose); N48X_SYM(ContextSetDiagnosticHandler); N48X_SYM(CreateMemoryBufferWithMemoryRangeCopy); N48X_SYM(DisposeMemoryBuffer);
    N48X_SYM(ParseBitcodeInContext2); N48X_SYM(PrintModuleToString); N48X_SYM(DisposeModule); N48X_SYM(DisposeMessage); N48X_SYM(GetDiagInfoDescription);
#undef N48X_SYM
    // Apple's GPUCompiler LLVM is an older LLVM that prints TYPED pointers (`%struct._sampler_t addrspace(2)*`, `bitcast ... to ...` constants) unless the context is switched to opaque pointers before
    // the module is read; the translator reads LLVM 23's text (`ptr addrspace(2)`). The switch is the public C++ method, found by its mangled name; a library without it (an LLVM 17+, which is
    // opaque-only, or a future OS) simply prints what it prints.
    *(void **)&r->SetOpaquePointers = dlsym(h, "_ZNK4llvm11LLVMContext17setOpaquePointersEb");
    *(void **)&r->RunPasses = dlsym(h, "LLVMRunPasses"); *(void **)&r->CreatePassBuilderOptions = dlsym(h, "LLVMCreatePassBuilderOptions");
    *(void **)&r->DisposePassBuilderOptions = dlsym(h, "LLVMDisposePassBuilderOptions"); *(void **)&r->ConsumeError = dlsym(h, "LLVMConsumeError");
    r->h = h;
    return 1;
}
static inline int n48x_num_desc(const void *a, const void *b) {
    const unsigned long x = strtoul(*(const char *const *)a, NULL, 10), y = strtoul(*(const char *const *)b, NULL, 10);
    return x < y ? 1 : (x > y ? -1 : 0);
}
// Candidate paths, in order: Versions/Current, then every numeric Versions/<n>/ directory (highest first). Returns the count (<= max).
static inline size_t n48x_reader_candidates(const char *base, char out[][N48X_PATH_MAX], size_t max) {
    size_t n = 0;
    if (n < max) snprintf(out[n++], N48X_PATH_MAX, "%s/Current/Libraries/libLLVM.dylib", base);
    DIR *d = opendir(base);
    if (!d) return n;
    char *names[64]; size_t nn = 0; struct dirent *e;
    while ((e = readdir(d)) != NULL && nn < 64) {
        const char *s = e->d_name; size_t i = 0;
        if (!*s) continue;
        while (s[i] >= '0' && s[i] <= '9') i++;
        if (s[i] != 0 || i == 0 || i > 12) continue;
        names[nn++] = strdup(s);
    }
    closedir(d);
    qsort(names, nn, sizeof names[0], n48x_num_desc);
    for (size_t i = 0; i < nn; i++) { if (n < max) snprintf(out[n++], N48X_PATH_MAX, "%s/%s/Libraries/libLLVM.dylib", base, names[i]); free(names[i]); }
    return n;
}
// override != NULL: only that path (tests; the bundle honours it for N48M_ALLOW root tools only). Otherwise the candidates under base. 0 = loaded.
static inline int n48x_reader_load(n48x_reader *r, const char *base, const char *override, char *err, size_t errn) {
    memset(r, 0, sizeof *r);
    char cand[16][N48X_PATH_MAX]; size_t n = 0;
    if (override && override[0]) { snprintf(cand[0], N48X_PATH_MAX, "%s", override); n = 1; }
    else n = n48x_reader_candidates(base, cand, 16);
    for (size_t i = 0; i < n; i++) {
        void *h = dlopen(cand[i], RTLD_NOW | RTLD_LOCAL);
        if (!h) continue;
        if (n48x_reader_bind(r, h)) { snprintf(r->path, sizeof r->path, "%s", cand[i]); return 0; }
        dlclose(h);
    }
    n48x_set_err(err, errn, "no usable LLVM bitcode reader (%s)", override && override[0] ? override : base);
    return -1;
}
typedef struct { const n48x_reader *r; char msg[256]; } n48x_diag;
static inline void n48x_diag_cb(void *info, void *opaque) {
    n48x_diag *d = (n48x_diag *)opaque;
    if (d->msg[0] || !info) return;
    char *s = d->r->GetDiagInfoDescription(info);
    if (s) { snprintf(d->msg, sizeof d->msg, "%s", s); d->r->DisposeMessage(s); }
}
#include "n48_glir_impl.inc"   // M84: loaded only for GLIR, never for ordinary AIR
#define N48X_PASSES_2 "function(lowerswitch,fix-irreducible,unify-loop-exits,structurizecfg)"   /* Metal 146: what LLVM's GPU back ends run to get a structured CFG */
#define N48X_SIMPLIFY_PASSES "function(loop-simplify)"   /* dedicated preheaders, exits and a single latch per loop: what the translator's structured tier accepts */
static inline int n48x_reader_can_simplify(const n48x_reader *r) { return r && r->RunPasses && r->CreatePassBuilderOptions && r->DisposePassBuilderOptions; }
static inline int n48x_reader_print_x(const n48x_reader *r, const uint8_t *air, size_t n, int simplify, char **text, size_t *len, char *err, size_t errn) {
    if (n48glir_is(air, n)) { if (simplify) { *text = NULL; *len = 0; n48x_set_err(err, errn, "no pass runs on GLIR%s", ""); return -1; } return n48glir_to_text(air, n, text, len, err, errn); }
    if (simplify && !n48x_reader_can_simplify(r)) { *text = NULL; *len = 0; n48x_set_err(err, errn, "this LLVM has no LLVMRunPasses%s", ""); return -1; }
    *text = NULL; *len = 0;
    n48x_diag dg; dg.r = r; dg.msg[0] = 0;
    void *ctx = r->ContextCreate();
    if (!ctx) { n48x_set_err(err, errn, "LLVMContextCreate failed%s", ""); return -1; }
    if (r->SetOpaquePointers) r->SetOpaquePointers(ctx, 1);   // before anything is read into the context
    r->ContextSetDiagnosticHandler(ctx, n48x_diag_cb, &dg);
    void *buf = r->CreateMemoryBufferWithMemoryRangeCopy((const char *)air, n, "air");
    void *mod = NULL; int rc = -1;
    int passFailed = 0;
    if (buf && r->ParseBitcodeInContext2(ctx, buf, &mod) == 0 && mod && simplify) {   // Metal 144
        void *opts = r->CreatePassBuilderOptions();
        const char *passes = simplify >= 2 ? N48X_PASSES_2 : N48X_SIMPLIFY_PASSES;   // `simplify` is the pass level
        void *e = opts ? r->RunPasses(mod, passes, NULL, opts) : (void *)1;
        if (e) { passFailed = 1; if (opts && r->ConsumeError) r->ConsumeError(e); n48x_set_err(err, errn, "LLVM refused the passes %s", passes); }
        if (opts) r->DisposePassBuilderOptions(opts);
    }
    if (passFailed) { /* nothing is printed */ }
    else if (buf && mod) {
        char *s = r->PrintModuleToString(mod);
        if (s) {
            const size_t l = strlen(s);
            char *copy = (char *)malloc(l + 1);   // the library's string is released with LLVMDisposeMessage; hand out our own so the caller frees it with free()
            if (copy) { memcpy(copy, s, l + 1); *text = copy; *len = l; rc = 0; }
            r->DisposeMessage(s);
        }
    } else n48x_set_err(err, errn, "bitcode not readable: %s", dg.msg[0] ? dg.msg : "parse failed");
    if (mod) r->DisposeModule(mod);
    if (buf) r->DisposeMemoryBuffer(buf);
    r->ContextDispose(ctx);
    return rc;
}
static inline int n48x_reader_print(const n48x_reader *r, const uint8_t *air, size_t n, char **text, size_t *len, char *err, size_t errn) { return n48x_reader_print_x(r, air, n, 0, text, len, err, errn); }

// ======================================================================================================================================================================
// 12. The translator library (Resources/libn48xlate.dylib)
// ======================================================================================================================================================================
typedef struct {
    void *h;
    uint32_t (*abi_version)(void);
    int (*translate)(const uint8_t *, size_t, const uint32_t *, uint8_t **, size_t *, uint8_t **, size_t *, char *, size_t);
    void (*freep)(uint8_t *, size_t);
    int (*translate_linked)(const uint8_t *, size_t, const uint32_t *, const void *, size_t, uint8_t **, size_t *, uint8_t **, size_t *, char *, size_t);   // build 18 (P3), ABI 2
    void (*set_rsc)(uint32_t);   // Optional (n48x_set_raster_sample_count)
    int (*translate_reflected)(const uint8_t *, size_t, const uint32_t *, uint8_t **, size_t *, uint8_t **, size_t *, char *, size_t);   // Optional (n48x_translate_reflected_v1)
} n48x_xlib;
static inline int n48x_xlib_load(n48x_xlib *x, const char *path, char *err, size_t errn) {
    memset(x, 0, sizeof *x);
    void *h = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!h) { n48x_set_err(err, errn, "cannot load the translator library %s", path); return -1; }
    *(void **)&x->abi_version = dlsym(h, "n48x_abi_version");
    *(void **)&x->translate = dlsym(h, "n48x_translate");
    *(void **)&x->freep = dlsym(h, "n48x_free");
    *(void **)&x->translate_linked = dlsym(h, "n48x_translate_linked");
    *(void **)&x->set_rsc = dlsym(h, "n48x_set_raster_sample_count");   // Optional
    *(void **)&x->translate_reflected = dlsym(h, "n48x_translate_reflected_v1");   // Optional
    if (!x->abi_version || !x->translate || !x->freep || !x->translate_linked) { dlclose(h); memset(x, 0, sizeof *x); n48x_set_err(err, errn, "the translator library lacks the n48x_* entry points: %s", path); return -1; }
    if (x->abi_version() != N48X_ABI_VERSION) { dlclose(h); memset(x, 0, sizeof *x); n48x_set_err(err, errn, "the translator library has an unknown ABI version: %s", path); return -1; }
    x->h = h;
    return 0;
}

typedef struct { n48x_reader rd; n48x_xlib xl; } n48x_real;
static inline int n48x_real_air_to_text(void *c, const uint8_t *air, size_t n, char **t, size_t *l, char *e, size_t en) { return n48x_reader_print(&((n48x_real *)c)->rd, air, n, t, l, e, en); }
static inline int n48x_real_air_to_text_simplified(void *c, const uint8_t *air, size_t n, char **t, size_t *l, char *e, size_t en) { return n48x_reader_print_x(&((n48x_real *)c)->rd, air, n, 1, t, l, e, en); }
static inline int n48x_real_air_to_text_level(void *c, const uint8_t *air, size_t n, int level, char **t, size_t *l, char *e, size_t en) { return n48x_reader_print_x(&((n48x_real *)c)->rd, air, n, level < 1 ? 1 : level > 2 ? 2 : level, t, l, e, en); }
static inline void n48x_real_free_text(void *c, char *t) { (void)c; free(t); }
static inline int n48x_real_translate(void *c, const char *ll, size_t ll_len, const uint32_t *local, uint8_t **spv, size_t *sl, uint8_t **meta, size_t *ml, char *e, size_t en) {
    return ((n48x_real *)c)->xl.translate((const uint8_t *)ll, ll_len, local, spv, sl, meta, ml, e, en);
}
static inline void n48x_real_release(void *c, uint8_t *p, size_t n) { ((n48x_real *)c)->xl.freep(p, n); }
static inline int n48x_real_reflect(void *c, const char *ll, size_t ll_len, uint8_t **meta, size_t *ml, char *e, size_t en) {   // Metal 149
    n48x_real *r = (n48x_real *)c; uint8_t *spv = NULL; size_t sl = 0;
    const int rc = r->xl.translate_reflected((const uint8_t *)ll, ll_len, NULL, &spv, &sl, meta, ml, e, en);
    if (spv) r->xl.freep(spv, sl);
    return rc;
}
static inline void n48x_real_set_rsc(void *c, uint32_t rsc) { if (((n48x_real *)c)->xl.set_rsc) ((n48x_real *)c)->xl.set_rsc(rsc); }
// The library's N48xDep: { symbol, symbol_len, ll, ll_len }.
typedef struct { const uint8_t *symbol; size_t symbol_len; const uint8_t *ll; size_t ll_len; } n48x_cdep;
static inline int n48x_real_translate_linked(void *c, const char *ll, size_t ll_len, const uint32_t *local, const n48x_ldep_ll *deps, size_t nd, uint8_t **spv, size_t *sl, uint8_t **meta, size_t *ml, char *e, size_t en) {
    n48x_cdep *cd = (n48x_cdep *)calloc(nd ? nd : 1, sizeof *cd);
    if (!cd) { n48x_set_err(e, en, "out of memory%s", ""); return 3; }
    for (size_t i = 0; i < nd; i++) { cd[i].symbol = (const uint8_t *)deps[i].symbol; cd[i].symbol_len = strlen(deps[i].symbol); cd[i].ll = (const uint8_t *)deps[i].ll; cd[i].ll_len = deps[i].llLen; }
    const int rc = ((n48x_real *)c)->xl.translate_linked((const uint8_t *)ll, ll_len, local, cd, nd, spv, sl, meta, ml, e, en);
    free(cd);
    return rc;
}
// Loads both libraries (reader override only for tests / root tools). 0 = ready; dp is filled.
static inline int n48x_real_open(n48x_real *r, n48x_deps *dp, const char *gpucBase, const char *readerOverride, const char *xlPath, char *err, size_t errn) {
    memset(r, 0, sizeof *r);
    if (n48x_reader_load(&r->rd, gpucBase, readerOverride, err, errn) != 0) return -1;
    if (n48x_xlib_load(&r->xl, xlPath, err, errn) != 0) return -1;
    dp->ctx = r; dp->air_to_text = n48x_real_air_to_text; dp->free_text = n48x_real_free_text; dp->translate = n48x_real_translate; dp->release = n48x_real_release; dp->translate_linked = n48x_real_translate_linked;
    dp->set_rsc = r->xl.set_rsc ? n48x_real_set_rsc : NULL;
    dp->air_to_text_simplified = n48x_reader_can_simplify(&r->rd) ? n48x_real_air_to_text_simplified : NULL;   // Metal 144
    dp->air_to_text_level = n48x_reader_can_simplify(&r->rd) ? n48x_real_air_to_text_level : NULL;   // Metal 146
    dp->reflect = r->xl.translate_reflected ? n48x_real_reflect : NULL;   // Metal 149
    return 0;
}

// ======================================================================================================================================================================
// 13. The engine: one worker thread, jobs one at a time, the caller waits up to a deadline (section 1.5)
// ======================================================================================================================================================================
typedef struct n48x_job {
    struct n48x_job *next;
    char dir[N48X_PATH_MAX], sha[65], name[128];
    uint8_t *air; size_t airLen;
    n48x_ldep *deps; size_t nd;   // build 18 (P3): owned copies (name + bitcode) of the linked dependencies
    uint32_t rsc;                 // Raster sample count for this translation (0 = none); part of the caller's key, so jobs never mix
    int refs, done, rc; char err[256];
    int mode; char *out; size_t outLen;   // Mode 1 = a varyings job (n48x_vary_job): nothing is written, the array text comes back in out
} n48x_job;
typedef struct n48x_engine {
    pthread_mutex_t mu; pthread_cond_t cvWork, cvDone;
    n48x_job *head, *tail, *running;
    int started, tried, ready; size_t stack;
    n48x_deps deps; n48x_real real;
    int useReal; char gpucBase[N48X_PATH_MAX], readerOverride[N48X_PATH_MAX], xlPath[N48X_PATH_MAX];
    char sweptDir[N48X_PATH_MAX];
    char loadErr[256];
} n48x_engine;

// deps != NULL: use those (tests). deps == NULL: load the real reader and translator on the worker thread, on the first job. stack: the worker's stack size (N48X_WORKER_STACK in the bundle).
static inline void n48x_engine_init(n48x_engine *e, const n48x_deps *deps, const char *gpucBase, const char *readerOverride, const char *xlPath, size_t stack) {
    memset(e, 0, sizeof *e);
    pthread_mutex_init(&e->mu, NULL); pthread_cond_init(&e->cvWork, NULL); pthread_cond_init(&e->cvDone, NULL);
    e->stack = stack;
    if (deps) { e->deps = *deps; e->ready = 1; }
    else {
        e->useReal = 1;
        snprintf(e->gpucBase, sizeof e->gpucBase, "%s", gpucBase ? gpucBase : N48X_GPUC_BASE);
        snprintf(e->readerOverride, sizeof e->readerOverride, "%s", readerOverride ? readerOverride : "");
        snprintf(e->xlPath, sizeof e->xlPath, "%s", xlPath ? xlPath : "");
    }
}
static inline void n48x_job_unref(n48x_engine *e, n48x_job *j) {   // caller holds e->mu
    (void)e;
    if (--j->refs == 0) { for (size_t i = 0; i < j->nd; i++) { free((void *)j->deps[i].symbol); free((void *)j->deps[i].air); } free(j->deps); free(j->air); free(j->out); free(j); }
}
static inline void *n48x_worker_main(void *arg) {
    n48x_engine *e = (n48x_engine *)arg;
    pthread_mutex_lock(&e->mu);
    for (;;) {
        while (!e->head) pthread_cond_wait(&e->cvWork, &e->mu);
        n48x_job *j = e->head; e->head = j->next; if (!e->head) e->tail = NULL;
        e->running = j;
        if (!e->ready && !e->tried) {   // first job: load the reader and the translator, here, off the caller's thread
            e->tried = 1;
            pthread_mutex_unlock(&e->mu);
            const int lr = n48x_real_open(&e->real, &e->deps, e->gpucBase, e->readerOverride[0] ? e->readerOverride : NULL, e->xlPath, e->loadErr, sizeof e->loadErr);
            pthread_mutex_lock(&e->mu);
            e->ready = (lr == 0);
        }
        pthread_mutex_unlock(&e->mu);
        int rc;
        if (!e->ready) { rc = N48X_E_UNAVAILABLE; snprintf(j->err, sizeof j->err, "%s", e->loadErr[0] ? e->loadErr : "translator unavailable"); }
        else if (j->mode == 1) {   // Metal 149; Metal 233: a function asking air.get_num_samples is read for the pipeline's sample count (j->rsc)
            if (j->rsc && e->deps.set_rsc) e->deps.set_rsc(e->deps.ctx, j->rsc);
            rc = n48x_vary_job(&e->deps, j->air, j->airLen, &j->out, &j->outLen, j->err, sizeof j->err);
            if (j->rsc && e->deps.set_rsc) e->deps.set_rsc(e->deps.ctx, 0);
        }
        else if (j->mode == 2) rc = n48x_airtext_job(&e->deps, j->air, j->airLen, &j->out, &j->outLen, j->err, sizeof j->err);   // Metal 177
        else {
            if (strcmp(e->sweptDir, j->dir) != 0) {
                (void)n48x_sweep(j->dir);
                char vpar[N48X_PATH_MAX], vkey[17];
                if (n48x_split_ver_dir(j->dir, vpar, vkey)) (void)n48x_gc_stale_versions(vpar, vkey, N48X_GC_DEFAULT_KEEP);
                snprintf(e->sweptDir, sizeof e->sweptDir, "%s", j->dir);
            }   // the first miss in a directory: dead markers become .retry or .crash, and inactive stale versions are safely GC'd off the render thread
            if (j->rsc && !e->deps.set_rsc) { rc = N48X_E_UNAVAILABLE; snprintf(j->err, sizeof j->err, "the translator library cannot take a raster sample count"); }
            else {
                if (e->deps.set_rsc) e->deps.set_rsc(e->deps.ctx, j->rsc);   // On this (worker) thread, for this job only
                rc = n48x_translate_job_x(&e->deps, j->dir, j->sha, j->name, j->air, j->airLen, j->deps, j->nd, j->err, sizeof j->err);
                if (e->deps.set_rsc && j->rsc) e->deps.set_rsc(e->deps.ctx, 0);
            }
        }
        pthread_mutex_lock(&e->mu);
        j->rc = rc; j->done = 1; e->running = NULL;
        pthread_cond_broadcast(&e->cvDone);
        n48x_job_unref(e, j);
    }
    return NULL;
}
static inline n48x_job *n48x_find_job(n48x_engine *e, const char *dir, const char *sha) {   // caller holds e->mu
    for (n48x_job *j = e->head; j; j = j->next) if (!strcmp(j->sha, sha) && !strcmp(j->dir, dir)) return j;
    if (e->running && !strcmp(e->running->sha, sha) && !strcmp(e->running->dir, dir)) return e->running;
    return NULL;
}
// Submits one translation and waits up to waitMs (0 = do not wait; the worker still finishes it and installs the result). A second request for a sha already queued or running shares that job.
// Returns the job's code, or N48X_E_TIMEOUT when the wait ran out. err (optional) gets a message.
static inline int n48x_engine_run_linked_rsc(n48x_engine *e, const char *dir, const char *sha, const char *fname, const uint8_t *air, size_t airLen, const n48x_ldep *ld, size_t nld, uint32_t rsc, int waitMs, char *err, size_t errn);
static inline int n48x_engine_run_linked(n48x_engine *e, const char *dir, const char *sha, const char *fname, const uint8_t *air, size_t airLen, const n48x_ldep *ld, size_t nld, int waitMs, char *err, size_t errn) {
    return n48x_engine_run_linked_rsc(e, dir, sha, fname, air, airLen, ld, nld, 0, waitMs, err, errn);
}
// The same with a raster sample count (rsc 0 = none). The caller's sha must already include rsc (Navi48Pipelines.m n48_rsc_key).
static inline int n48x_engine_run_linked_rsc(n48x_engine *e, const char *dir, const char *sha, const char *fname, const uint8_t *air, size_t airLen, const n48x_ldep *ld, size_t nld, uint32_t rsc, int waitMs, char *err, size_t errn) {
    if (err && errn) err[0] = 0;
    if (nld > N48X_MAX_DEPS || (nld && !ld)) { n48x_set_err(err, errn, "too many linked dependencies%s", ""); return N48X_E_CAP; }
    { size_t tot = 0; for (size_t i = 0; i < nld; i++) { tot += ld[i].airLen; if (!ld[i].symbol || !ld[i].symbol[0] || !n48x_air_size_ok(ld[i].airLen) || !ld[i].air || tot > N48X_MAX_DEP_AIR) { if (err && errn) snprintf(err, errn, "linked dependency %zu: bad name or bitcode outside the caps", i); return N48X_E_CAP; } } }
    if (!n48x_air_size_ok(airLen) || !air) { n48x_set_err(err, errn, "bitcode size outside 4 bytes .. 4 MiB%s", ""); return N48X_E_CAP; }
    if (!n48x_sha_ok(sha) || !dir || strlen(dir) >= N48X_PATH_MAX) return N48X_E_IO;
    pthread_mutex_lock(&e->mu);
    n48x_job *j = n48x_find_job(e, dir, sha);
    if (j) j->refs++;
    else {
        j = (n48x_job *)calloc(1, sizeof *j);
        uint8_t *copy = (uint8_t *)malloc(airLen);
        if (!j || !copy) { free(j); free(copy); pthread_mutex_unlock(&e->mu); return N48X_E_IO; }
        memcpy(copy, air, airLen);
        j->air = copy; j->airLen = airLen; j->refs = 2;   // the waiter and the worker
        if (nld) {   // build 18 (P3): the worker outlives the caller's arrays
            j->deps = (n48x_ldep *)calloc(nld, sizeof *j->deps);
            int bad = j->deps == NULL;
            for (size_t i = 0; i < nld && !bad; i++) {
                char *sy = strdup(ld[i].symbol); uint8_t *ab = (uint8_t *)malloc(ld[i].airLen);
                if (!sy || !ab) { free(sy); free(ab); bad = 1; break; }
                memcpy(ab, ld[i].air, ld[i].airLen); j->deps[i].symbol = sy; j->deps[i].air = ab; j->deps[i].airLen = ld[i].airLen; j->nd = i + 1;
            }
            if (bad) { j->refs = 1; n48x_job_unref(e, j); pthread_mutex_unlock(&e->mu); return N48X_E_IO; }
        }
        snprintf(j->dir, sizeof j->dir, "%s", dir); memcpy(j->sha, sha, 65); snprintf(j->name, sizeof j->name, "%s", fname ? fname : ""); j->rsc = rsc;
        if (!e->started) {
            pthread_t t;
            if (n48x_spawn(&t, n48x_worker_main, e, e->stack) != 0) { j->refs = 1; n48x_job_unref(e, j); pthread_mutex_unlock(&e->mu); return N48X_E_IO; }
            e->started = 1;
        }
        if (e->tail) e->tail->next = j; else e->head = j;
        e->tail = j;
        pthread_cond_signal(&e->cvWork);
    }
    int rc = N48X_E_TIMEOUT;
    if (waitMs > 0) {
        struct timeval tv; gettimeofday(&tv, NULL);
        struct timespec ts; ts.tv_sec = tv.tv_sec + waitMs / 1000; ts.tv_nsec = (long)tv.tv_usec * 1000 + (long)(waitMs % 1000) * 1000000L;
        if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }
        while (!j->done) { if (pthread_cond_timedwait(&e->cvDone, &e->mu, &ts) == ETIMEDOUT) break; }
    }
    if (j->done) { rc = j->rc; if (err && errn) snprintf(err, errn, "%s", j->err); }
    n48x_job_unref(e, j);
    pthread_mutex_unlock(&e->mu);
    return rc;
}
// One function's varyings (see n48x_vary_extract). sha: the plain sha-256 of the bitcode. Waits up to waitMs; *out is a malloc'ed copy of the array text.
#define N48X_VARY_DIR "vary:"   // the job's "directory": only a name that keeps these jobs apart from translations of the same sha
static inline int n48x_engine_run_mode(n48x_engine *e, int mode, const char *jobdir, const char *sha, const uint8_t *air, size_t airLen, uint32_t rsc, int waitMs, char **out, size_t *outLen, char *err, size_t errn) {
    if (err && errn) err[0] = 0;
    *out = NULL; if (outLen) *outLen = 0;
    if (!n48x_air_size_ok(airLen) || !air) { n48x_set_err(err, errn, "bitcode size outside 4 bytes .. 4 MiB%s", ""); return N48X_E_CAP; }
    if (!n48x_sha_ok(sha)) return N48X_E_IO;
    pthread_mutex_lock(&e->mu);
    n48x_job *j = n48x_find_job(e, jobdir, sha);
    if (j) j->refs++;
    else {
        j = (n48x_job *)calloc(1, sizeof *j);
        uint8_t *copy = (uint8_t *)malloc(airLen);
        if (!j || !copy) { free(j); free(copy); pthread_mutex_unlock(&e->mu); return N48X_E_IO; }
        memcpy(copy, air, airLen);
        j->air = copy; j->airLen = airLen; j->refs = 2; j->mode = mode; j->rsc = rsc;   // The caller's sha already names rsc
        snprintf(j->dir, sizeof j->dir, "%s", jobdir); memcpy(j->sha, sha, 65);
        if (!e->started) {
            pthread_t t;
            if (n48x_spawn(&t, n48x_worker_main, e, e->stack) != 0) { j->refs = 1; n48x_job_unref(e, j); pthread_mutex_unlock(&e->mu); return N48X_E_IO; }
            e->started = 1;
        }
        if (e->tail) e->tail->next = j; else e->head = j;
        e->tail = j;
        pthread_cond_signal(&e->cvWork);
    }
    int rc = N48X_E_TIMEOUT;
    if (waitMs > 0) {
        struct timeval tv; gettimeofday(&tv, NULL);
        struct timespec ts; ts.tv_sec = tv.tv_sec + waitMs / 1000; ts.tv_nsec = (long)tv.tv_usec * 1000 + (long)(waitMs % 1000) * 1000000L;
        if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }
        while (!j->done) { if (pthread_cond_timedwait(&e->cvDone, &e->mu, &ts) == ETIMEDOUT) break; }
    }
    if (j->done) {
        rc = j->rc; if (err && errn) snprintf(err, errn, "%s", j->err);
        if (rc == N48X_OK && j->out) { char *o = (char *)malloc(j->outLen + 1); if (o) { memcpy(o, j->out, j->outLen + 1); *out = o; if (outLen) *outLen = j->outLen; } else rc = N48X_E_IO; }
    }
    n48x_job_unref(e, j);
    pthread_mutex_unlock(&e->mu);
    return rc;
}
static inline int n48x_engine_run_vary(n48x_engine *e, const char *sha, const uint8_t *air, size_t airLen, uint32_t rsc, int waitMs, char **out, size_t *outLen, char *err, size_t errn) {
    return n48x_engine_run_mode(e, 1, N48X_VARY_DIR, sha, air, airLen, rsc, waitMs, out, outLen, err, errn);
}
#define N48X_AIRTEXT_DIR "<airtext>"
static inline int n48x_engine_run_airtext(n48x_engine *e, const char *sha, const uint8_t *air, size_t airLen, int waitMs, char **out, size_t *outLen, char *err, size_t errn) {
    return n48x_engine_run_mode(e, 2, N48X_AIRTEXT_DIR, sha, air, airLen, 0, waitMs, out, outLen, err, errn);
}
// The unlinked request (every caller before build 18).
static inline int n48x_engine_run(n48x_engine *e, const char *dir, const char *sha, const char *fname, const uint8_t *air, size_t airLen, int waitMs, char *err, size_t errn) {
    return n48x_engine_run_linked(e, dir, sha, fname, air, airLen, NULL, 0, waitMs, err, errn);
}
static inline int n48x_engine_has_job(n48x_engine *e, const char *dir, const char *sha) {
    if (!e || !dir || !sha) return 0;
    pthread_mutex_lock(&e->mu);
    const int active = (n48x_find_job(e, dir, sha) != NULL);
    pthread_mutex_unlock(&e->mu);
    return active;
}
// Single-key reverify using real libLLVM + libn48xlate + spirv-val in an isolated staging directory.
static inline int n48x_reverify_one_real_ex(const char *dir, const char *sha, const char *fname, const char *expectedStage,
                                            const uint8_t *air, size_t airLen, const n48x_ldep *ld, size_t nld, uint32_t rsc,
                                            const char *gpucBase, const char *readerOverride, const char *xlPath,
                                            const char *spirvValPath, uint64_t *genOut, char *err, size_t errn) {
    n48x_real r; n48x_deps dp; memset(&dp, 0, sizeof dp);
    if (n48x_real_open(&r, &dp, gpucBase ? gpucBase : N48X_GPUC_BASE, readerOverride, xlPath, err, errn) != 0) return N48X_E_UNAVAILABLE;
    return n48x_reverify_one_stage(&dp, dir, sha, fname, expectedStage, air, airLen, ld, nld, rsc, spirvValPath, genOut, err, errn);
}
static inline int n48x_reverify_one_real(const char *dir, const char *sha, const char *fname, const uint8_t *air, size_t airLen,
                                         const n48x_ldep *ld, size_t nld, uint32_t rsc, const char *gpucBase, const char *readerOverride,
                                         const char *xlPath, const char *spirvValPath, char *err, size_t errn) {
    return n48x_reverify_one_real_ex(dir, sha, fname, NULL, air, airLen, ld, nld, rsc, gpucBase, readerOverride, xlPath, spirvValPath, NULL, err, errn);
}
// Key- and version-dir-verified real single-key reverify used by n48-reverify-one CLI.
static inline int n48x_reverify_one_real_verified(const char *dir, const char *expectedSha, const char *fname, const char *expectedStage,
                                                  const uint8_t *air, size_t airLen, const n48x_ldep *ld, size_t nld, int linkedMode,
                                                  uint32_t sampleCount, int sampleCountExplicit,
                                                  const char *gpucBase, const char *readerOverride, const char *xlPath,
                                                  const char *osVersionOverride, const char *expectedDirKey, int forceVerifyDirKey,
                                                  const char *spirvValPath, uint64_t *genOut, char *err, size_t errn) {
    char canonDir[N48X_PATH_MAX];
    if (!n48x_canonical_dir(dir, canonDir)) {
        n48x_set_err(err, errn, "cache directory unavailable%s", "");
        return N48X_E_IO;
    }
    char computed[65]; uint32_t effRsc = 0;
    int rc = n48x_verify_reverify_key(expectedSha, air, airLen, ld, nld, linkedMode, sampleCount, sampleCountExplicit,
                                      expectedStage, computed, &effRsc, err, errn);
    if (rc != N48X_OK) return rc;
    rc = n48x_verify_dir_key(canonDir, xlPath, readerOverride, osVersionOverride, expectedDirKey, forceVerifyDirKey, NULL, err, errn);
    if (rc != N48X_OK) return rc;
    n48x_real r; n48x_deps dp; memset(&dp, 0, sizeof dp);
    if (n48x_real_open(&r, &dp, gpucBase ? gpucBase : N48X_GPUC_BASE, readerOverride, xlPath, err, errn) != 0) return N48X_E_UNAVAILABLE;
    return n48x_reverify_one_stage(&dp, canonDir, computed, fname, expectedStage, air, airLen, ld, nld, effRsc, spirvValPath, genOut, err, errn);
}

// ======================================================================================================================================================================
// 14. Immutable request snapshot & deduplicated bounded recovery queue for background hot-swap recovery (Navi48Pipelines.m + test-xlate.c)
// ======================================================================================================================================================================
#define N48X_RECOVER_MAX_TRIES  4
#define N48X_RECOVER_MAX_TICKS  240
#define N48X_RECOVER_MAX_ITEMS  256

typedef struct n48x_rq_item {
    struct n48x_rq_item *next;
    char dir[N48X_PATH_MAX];
    char sha[65];
    char fname[128];
    char stage[16];
    uint32_t sampleCount;   // snapshotted thread-local pipeline sampleCount at creation
    uint32_t rsc;           // effective translator rsc (0 when unlinked without get_num_samples or when linked)
    uint8_t *air;
    size_t airLen;
    n48x_ldep *deps;
    size_t nd;
    int attempts;
    int ticks;
    int watchers;
    int bound;
    int busy;
    int terminal;           // 0 = active pending recovery, 1 = recovered (.spv+.meta.json ready), -1 = terminal (gave up / .crash / .fail)
} n48x_rq_item;

typedef struct n48x_rq {
    pthread_mutex_t mu;
    int init;
    n48x_rq_item *head;
    size_t count;
    size_t active_count;
    size_t dedup_hits;
    size_t submitted;
    size_t recovered;
    size_t gave_up;
} n48x_rq;

static inline void n48x_rq_init(n48x_rq *rq) {
    memset(rq, 0, sizeof *rq);
    pthread_mutex_init(&rq->mu, NULL);
    rq->init = 1;
}
static inline void n48x_rq_free_payload(n48x_rq_item *it) {
    if (!it) return;
    free(it->air); it->air = NULL; it->airLen = 0;
    for (size_t i = 0; i < it->nd; i++) { free((void *)it->deps[i].symbol); free((void *)it->deps[i].air); }
    free(it->deps); it->deps = NULL; it->nd = 0;
}
static inline void n48x_rq_clear(n48x_rq *rq) {
    if (!rq || !rq->init) return;
    pthread_mutex_lock(&rq->mu);
    n48x_rq_item *it = rq->head;
    while (it) {
        n48x_rq_item *nx = it->next;
        n48x_rq_free_payload(it);
        free(it);
        it = nx;
    }
    rq->head = NULL; rq->count = 0; rq->active_count = 0;
    rq->dedup_hits = 0; rq->submitted = 0; rq->recovered = 0; rq->gave_up = 0;
    pthread_mutex_unlock(&rq->mu);
}
static inline n48x_rq_item *n48x_rq_find_locked(n48x_rq *rq, const char *dir, const char *sha) {
    for (n48x_rq_item *it = rq->head; it; it = it->next) {
        if (strcmp(it->sha, sha) == 0 && (!dir || strcmp(it->dir, dir) == 0)) return it;
    }
    return NULL;
}
// Snapshots all immutable translation inputs for (dir, sha), deduplicated per key.
// Returns 0 on new snapshot recorded, 1 on deduplicated hit (already tracked), -1 on invalid input / cap / OOM.
static inline int n48x_rq_record(n48x_rq *rq, const char *dir, const char *sha, const char *fname, const char *stage,
                                 uint32_t sampleCount, uint32_t rsc, const uint8_t *air, size_t airLen, const n48x_ldep *ld, size_t nld) {
    if (!rq || !rq->init || !dir || !dir[0] || strlen(dir) >= N48X_PATH_MAX || !n48x_sha_ok(sha) || !n48x_air_size_ok(airLen) || !air) return -1;
    if (nld > N48X_MAX_DEPS || (nld && !ld)) return -1;
    size_t totDep = 0;
    for (size_t i = 0; i < nld; i++) {
        if (!ld[i].symbol || !ld[i].symbol[0] || !ld[i].air || !n48x_air_size_ok(ld[i].airLen)) return -1;
        totDep += ld[i].airLen;
        if (totDep > N48X_MAX_DEP_AIR) return -1;
    }
    pthread_mutex_lock(&rq->mu);
    n48x_rq_item *ex = n48x_rq_find_locked(rq, dir, sha);
    if (ex) {
        if (ex->terminal == 0) {
            rq->dedup_hits++;
            pthread_mutex_unlock(&rq->mu);
            return 1;
        }
        if (ex->terminal == -1 || ex->busy) {
            pthread_mutex_unlock(&rq->mu);
            return 1;
        }
        // ex->terminal == 1 (previously recovered): if the file was later LRU-trimmed, allow re-Populate in place.
        if (!n48xm_is(dir) && n48x_pair_landed(dir, sha)) {
            pthread_mutex_unlock(&rq->mu);
            return 1;
        }
    }
    if (!ex && rq->count >= N48X_RECOVER_MAX_ITEMS) {
        // Reclaim finished non-busy items first if table is full.
        n48x_rq_item **pp = &rq->head;
        while (*pp) {
            n48x_rq_item *cur = *pp;
            if (cur->terminal != 0 && !cur->busy && cur->watchers <= 0) {
                *pp = cur->next;
                n48x_rq_free_payload(cur);
                free(cur);
                rq->count--;
            } else pp = &cur->next;
        }
        if (rq->count >= N48X_RECOVER_MAX_ITEMS) { pthread_mutex_unlock(&rq->mu); return -1; }
    }

    uint8_t *acopy = (uint8_t *)malloc(airLen);
    if (!acopy) { pthread_mutex_unlock(&rq->mu); return -1; }
    memcpy(acopy, air, airLen);
    n48x_ldep *dcopy = NULL;
    if (nld) {
        dcopy = (n48x_ldep *)calloc(nld, sizeof *dcopy);
        if (!dcopy) { free(acopy); pthread_mutex_unlock(&rq->mu); return -1; }
        for (size_t i = 0; i < nld; i++) {
            char *sy = strdup(ld[i].symbol);
            uint8_t *ab = (uint8_t *)malloc(ld[i].airLen);
            if (!sy || !ab) {
                free(sy); free(ab);
                for (size_t k = 0; k < i; k++) { free((void *)dcopy[k].symbol); free((void *)dcopy[k].air); }
                free(dcopy); free(acopy);
                pthread_mutex_unlock(&rq->mu);
                return -1;
            }
            memcpy(ab, ld[i].air, ld[i].airLen);
            dcopy[i].symbol = sy; dcopy[i].air = ab; dcopy[i].airLen = ld[i].airLen;
        }
    }
    if (!ex) {
        ex = (n48x_rq_item *)calloc(1, sizeof *ex);
        if (!ex) {
            for (size_t k = 0; k < nld; k++) { free((void *)dcopy[k].symbol); free((void *)dcopy[k].air); }
            free(dcopy); free(acopy);
            pthread_mutex_unlock(&rq->mu);
            return -1;
        }
        ex->next = rq->head;
        rq->head = ex;
        rq->count++;
    } else {
        n48x_rq_free_payload(ex);
    }
    snprintf(ex->dir, sizeof ex->dir, "%s", dir);
    memcpy(ex->sha, sha, 65);
    snprintf(ex->fname, sizeof ex->fname, "%s", fname ? fname : "");
    snprintf(ex->stage, sizeof ex->stage, "%s", stage ? stage : "");
    ex->sampleCount = sampleCount;
    ex->rsc = rsc;
    ex->air = acopy;
    ex->airLen = airLen;
    ex->deps = dcopy;
    ex->nd = nld;
    ex->attempts = 0;
    ex->ticks = 0;
    ex->terminal = 0;
    rq->active_count++;
    pthread_mutex_unlock(&rq->mu);
    return 0;
}

static inline void n48x_rq_watch_add(n48x_rq *rq, const char *sha) {
    if (!rq || !rq->init || !n48x_sha_ok(sha)) return;
    pthread_mutex_lock(&rq->mu);
    for (n48x_rq_item *it = rq->head; it; it = it->next) {
        if (strcmp(it->sha, sha) == 0) { it->watchers++; it->bound = 1; }
    }
    pthread_mutex_unlock(&rq->mu);
}
static inline void n48x_rq_watch_drop(n48x_rq *rq, const char *sha) {
    if (!rq || !rq->init || !n48x_sha_ok(sha)) return;
    pthread_mutex_lock(&rq->mu);
    n48x_rq_item **pp = &rq->head;
    while (*pp) {
        n48x_rq_item *it = *pp;
        if (strcmp(it->sha, sha) == 0) {
            if (it->watchers > 0) it->watchers--;
            if (it->bound && it->watchers == 0 && !it->busy) {
                if (it->terminal == 0 && rq->active_count > 0) rq->active_count--;
                *pp = it->next;
                n48x_rq_free_payload(it);
                free(it);
                rq->count--;
                continue;
            }
        }
        pp = &it->next;
    }
    pthread_mutex_unlock(&rq->mu);
}
// Returns 0 = untracked, 1 = active, 2 = recovered, -1 = terminal gave up / .crash / .fail.
static inline int n48x_rq_status(n48x_rq *rq, const char *dir, const char *sha, int *attemptsOut) {
    if (attemptsOut) *attemptsOut = 0;
    if (!rq || !rq->init || !n48x_sha_ok(sha)) return 0;
    pthread_mutex_lock(&rq->mu);
    n48x_rq_item *it = n48x_rq_find_locked(rq, dir, sha);
    if (!it) { pthread_mutex_unlock(&rq->mu); return 0; }
    if (attemptsOut) *attemptsOut = it->attempts;
    const int st = (it->terminal == 0) ? 1 : (it->terminal == 1 ? 2 : -1);
    pthread_mutex_unlock(&rq->mu);
    return st;
}

// Non-blocking tick driven from the serial hot-swap watcher: never waits synchronously on translation (submits with waitMs = 0),
// skips keys still running on the engine worker or still in backoff/live state, and bounds retry count to N48X_RECOVER_MAX_TRIES.
static inline size_t n48x_rq_tick(n48x_rq *rq, n48x_engine *eng) {
    if (!rq || !rq->init || !eng) return 0;
    size_t kicked = 0;
    pthread_mutex_lock(&rq->mu);
    for (n48x_rq_item *it = rq->head; it; it = it->next) {
        if (it->terminal != 0 || it->busy) continue;
        it->busy = 1;
        char dir[N48X_PATH_MAX], sha[65], fname[128];
        snprintf(dir, sizeof dir, "%s", it->dir);
        memcpy(sha, it->sha, 65);
        snprintf(fname, sizeof fname, "%s", it->fname);
        const uint32_t rsc = it->rsc;
        pthread_mutex_unlock(&rq->mu);

        int nextTerm = 0, doSubmit = 0, incTick = 0;
        if (!n48x_engine_has_job(eng, dir, sha)) {
            if (n48xm_is(dir)) {
                char mn[N48XM_NAME_MAX];
                if (n48xm_name(mn, sizeof mn, sha, N48X_EXT_SPV) && n48xm_has(n48xm_shared(), mn)) nextTerm = 1;
                else if (n48xm_name(mn, sizeof mn, sha, N48X_EXT_FAIL) && n48xm_has(n48xm_shared(), mn)) nextTerm = -1;
                else doSubmit = 1;
            } else if (n48x_pair_landed(dir, sha)) {
                nextTerm = 1;
            } else {
                const int pl = n48x_probe(dir, sha);
                if (n48x_pair_landed(dir, sha)) nextTerm = 1;
                else if (pl == N48X_PL_SKIP_CRASH || pl == N48X_PL_PROMOTE_THEN_SKIP || pl == N48X_PL_SKIP_FAIL) nextTerm = -1;
                else if (pl == N48X_PL_SKIP_BACKOFF || pl == N48X_PL_SKIP_LIVE) incTick = 1;
                else if (pl == N48X_PL_TRANSLATE) doSubmit = 1;
            }
        }

        pthread_mutex_lock(&rq->mu);
        if (nextTerm != 0) {
            it->terminal = nextTerm;
            if (rq->active_count > 0) rq->active_count--;
            if (nextTerm == 1) rq->recovered++; else rq->gave_up++;
            n48x_rq_free_payload(it);
            it->busy = 0;
            continue;
        }
        if (incTick) {
            it->ticks++;
            if (it->ticks >= N48X_RECOVER_MAX_TICKS) {
                it->terminal = -1;
                if (rq->active_count > 0) rq->active_count--;
                rq->gave_up++;
                n48x_rq_free_payload(it);
            }
            it->busy = 0;
            continue;
        }
        if (doSubmit) {
            if (it->attempts >= N48X_RECOVER_MAX_TRIES || !it->air) {
                it->terminal = -1;
                if (rq->active_count > 0) rq->active_count--;
                rq->gave_up++;
                n48x_rq_free_payload(it);
                it->busy = 0;
                continue;
            }
            it->attempts++;
            rq->submitted++;
            const uint8_t *airPtr = it->air; const size_t airLen = it->airLen;
            const n48x_ldep *depsPtr = it->deps; const size_t nd = it->nd;
            pthread_mutex_unlock(&rq->mu);

            char jerr[256];
            const int subRc = n48x_engine_run_linked_rsc(eng, dir, sha, fname, airPtr, airLen, depsPtr, nd, rsc, 0, jerr, sizeof jerr);
            kicked++;

            pthread_mutex_lock(&rq->mu);
            if (subRc != N48X_OK && subRc != N48X_E_TIMEOUT && subRc != N48X_E_SKIP_BACKOFF && subRc != N48X_E_SKIP_LIVE && subRc != N48X_E_IO) {
                it->terminal = -1;
                if (rq->active_count > 0) rq->active_count--;
                rq->gave_up++;
                n48x_rq_free_payload(it);
            }
        }
        it->busy = 0;
    }
    pthread_mutex_unlock(&rq->mu);
    return kicked;
}
