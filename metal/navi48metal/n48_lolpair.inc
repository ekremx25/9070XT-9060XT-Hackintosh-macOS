// n48_lolpair.inc (n48_lol.h, MEM): League of Legends asks for a pipeline in the frame that first draws with it, up to 17 in one frame, and 181 of 182 of
// them (30 Dec 2026) join two shaders an earlier pipeline had joined: another blend state, vertex layout or attachment format. What depends on the two
// shaders alone is made once and kept: the modules handed to Vulkan, the fragment stage's own set and locations, the reflection, the hash of n48_lolpipes.inc.
// n48lol_pair_key (Navi48Pipelines.m) looks at the two cache entries as they are now, so a replaced or quarantined one is another key or none.
// Not kept: linked, ray, per-sample-count, OpenGL, patch and visible-function stages, and a stage that reads the resource heap.
enum { N48LOL_PAIRS = 4096, N48LOL_PAIR_BYTES = 64 << 20 };
@interface N48LolPair : NSObject { @public NSData *vsd, *fsp, *rv, *rf, *hash; NSDictionary *mv, *mf; NSString *vn, *fn; char vep[128], fep[128]; VkShaderModule vs, fs; } @end
@implementation N48LolPair
- (void)dealloc { if (N48R.ok) { if (vs) vkDestroyShaderModule(N48R.dev, vs, NULL); if (fs) vkDestroyShaderModule(N48R.dev, fs, NULL); } }   // The last pipeline made from them is gone too
@end
_Atomic uint64_t n48lol_pairHits, n48lol_pairKept;
static struct { pthread_mutex_t mu; __strong NSMutableDictionary<NSData *, N48LolPair *> *tab; size_t bytes; } N48LPAIR = { .mu = PTHREAD_MUTEX_INITIALIZER };
static N48LolPair *n48lol_pair_find(NSData *key) {
    if (!key) return nil;
    pthread_mutex_lock(&N48LPAIR.mu); N48LolPair *p = N48LPAIR.tab[key]; pthread_mutex_unlock(&N48LPAIR.mu);
    if (p) atomic_fetch_add(&n48lol_pairHits, 1);
    return p;
}
static BOOL n48lol_pair_keep(NSData *key, N48LolPair *p) {   // NO = no room, or another thread was first: the pipeline keeps its modules to itself
    const size_t add = 2 * (p->vsd.length + p->fsp.length); BOOL y = NO;
    pthread_mutex_lock(&N48LPAIR.mu);
    if (!N48LPAIR.tab) N48LPAIR.tab = [NSMutableDictionary dictionary];
    if (!N48LPAIR.tab[key] && N48LPAIR.tab.count < N48LOL_PAIRS && add <= N48LOL_PAIR_BYTES - N48LPAIR.bytes) { N48LPAIR.tab[key] = p; N48LPAIR.bytes += add; y = YES; }
    pthread_mutex_unlock(&N48LPAIR.mu);
    if (y) atomic_fetch_add(&n48lol_pairKept, 1);
    return y;
}
// The reflection is 640 KB, almost all of it empty: only the stage's own set and what follows the table are kept.
typedef struct { uint32_t b; N48sBind v; } n48lol_row;
enum { N48LOL_TAIL = sizeof(N48sRefl) - offsetof(N48sRefl, maxset) };
static NSData *n48lol_pack(const N48sRefl *r, int set) {
    NSMutableData *d = [NSMutableData dataWithBytes:&r->maxset length:N48LOL_TAIL];
    for (uint32_t b = 0; b < N48S_MAXBIND; b++) if (r->bind[set][b].used) { n48lol_row w; memset(&w, 0, sizeof w); w.b = b; w.v = r->bind[set][b]; [d appendBytes:&w length:sizeof w]; }
    return d;
}
static N48sRefl *n48lol_unpack(NSData *d, int set) {   // The other sets are NOT cleared: nothing reads a set the stage does not have (maxset)
    N48sRefl *r = malloc(sizeof *r); if (!r) return NULL;
    const char *p = d.bytes; memset(r->bind[set], 0, sizeof r->bind[set]); memcpy(&r->maxset, p, N48LOL_TAIL);
    for (size_t o = N48LOL_TAIL; o + sizeof(n48lol_row) <= d.length; o += sizeof(n48lol_row)) { n48lol_row w; memcpy(&w, p + o, sizeof w); r->bind[set][w.b] = w.v; }
    return r;
}
