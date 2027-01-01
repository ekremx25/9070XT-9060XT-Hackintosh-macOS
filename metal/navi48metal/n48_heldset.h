// n48_heldset.h: the objects a command buffer holds, as plain C (host test: test-heldset.c). A set of addresses, open addressing.
//
// Metal objects are 16-byte aligned, so the low bits of an entry are free. They remember what the object was found to be when it was bound
// for the first time in this command buffer (N48HS_*, 0 = nobody looked). The command buffer holds the object until the GPU has finished,
// so its address stands for the same object, of the same class, as long as the entry exists.
#ifndef N48_HELDSET_H
#define N48_HELDSET_H
#include <stdint.h>

enum { N48HS_BUFFER = 1, N48HS_TEXTURE, N48HS_SAMPLER, N48HS_PIPELINE, N48HS_DEPTH };
#define N48HS_OBJ(e)  ((e) & ~(uintptr_t)15)
#define N48HS_KIND(e) ((unsigned)((e) & 15u))
static inline uint32_t n48hs_at(uintptr_t k, uint32_t cap) { return (uint32_t)((k >> 4) * 2654435761u) & (cap - 1); }
// Where the object's entry is, or cap. The table is never full.
static inline uint32_t n48hs_find(const uintptr_t *t, uint32_t cap, uintptr_t k) {
    if (cap) for (uint32_t h = n48hs_at(k, cap); t[h]; h = (h + 1) & (cap - 1)) if (N48HS_OBJ(t[h]) == k) return h;
    return cap;
}
// The object is in the set and was found to be of this kind.
static inline int n48hs_known(const uintptr_t *t, uint32_t cap, uintptr_t k, unsigned kind) {
    if (cap) for (uint32_t h = n48hs_at(k, cap); t[h]; h = (h + 1) & (cap - 1)) if (t[h] == (k | kind)) return 1;
    return 0;
}
#endif
