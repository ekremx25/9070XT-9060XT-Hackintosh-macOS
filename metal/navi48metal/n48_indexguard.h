// A ThreadsDynamic index fixup normally needs two launches: full groups and an
// exact-sized tail. For the independent GLD kernels only, guard a single, rounded
// launch with "if (GlobalInvocationId.x >= dispatch.threads.x) return;". The
// original entry block stays intact, including all predecessor IDs of its phis.
// Input was parsed by n48s_parse; never modify the cached module or the normal PSO.
#pragma once
static inline uint32_t *n48_index_guard(const uint32_t *w, size_t nw, N48sMod *m, size_t *outWords) {
    if (!w || !m->id || !m->has_ep || m->ep_model != 5 || nw < 5 || nw > 16384 ||
        w[3] != m->bound || m->bound > 65535) return NULL;
    uint32_t gid = 0, pc = 0, boolean = 0, u = 0, zero = 0, ptr = 0, vec = 0;
    size_t entry = 0;
    unsigned eps = 0;
    for (size_t i = 5; i < nw; ) {
        const uint32_t op = w[i] & 65535, n = w[i] >> 16;
        if (!n || n > nw - i) return NULL;
        const uint32_t *a = w + i;
        if (!entry) {
            if (op == 15) ++eps;
            if (op == 21 && n == 4 && a[2] == 32 && !a[3]) u = a[1];
            if (op == 20 && n == 2) boolean = a[1];
            if (op == 43 && n == 4 && u && a[1] == u && !a[3]) zero = a[2];
            if (op == 32 && n == 4 && u && a[2] == 9 && a[3] == u) ptr = a[1];
            if (op == 59 && n >= 4) {
                if (a[3] == 1) { // Input
                    if (gid || n48s_at(m, a[2])->builtin != 28) return NULL;
                    gid = a[2]; vec = n48s_at(m, a[1])->elem;
                } else if (a[3] == 9) { // PushConstant
                    N48sId *block = n48s_at(m, n48s_at(m, a[1])->elem);
                    if (pc || block->op != 30 || block->n != 12 || !block->moff ||
                        block->moff[0] != 0 || block->mem[0] != u) return NULL;
                    pc = a[2];
                } else if (a[3] != 12) return NULL; // only StorageBuffer otherwise
            }
            if (op == 54) { // single entry, without parameters or function variables
                if (n != 5 || a[2] != m->ep_id || nw - i < 7 || a[5] != ((2u << 16) | 248)) return NULL;
                entry = i + n;
            }
        } else {
            // No barriers, subgroup operations, calls or local variables. An unknown
            // translation simply keeps the original dispatch plan.
            switch (op) {
                case 56: case 61: case 62: case 65: case 66: case 81: case 83: // memory / extract / copy
                case 113: case 128: case 132: case 137: case 167: case 169: // integer and logical ops
                case 170: case 172: case 176: case 178: case 196: case 197:
                case 245: case 247: case 248: case 249: case 250: case 253: break;
                default: return NULL;
            }
        }
        i += n;
    }
    N48sId *v = n48s_at(m, vec);
    if (eps != 1 || !entry || !gid || !pc || !boolean || !u || !ptr || !zero ||
        v->op != 23 || v->n != 3 || v->elem != u || w[nw-1] != ((1u << 16) | 56)) return NULL;
    const uint32_t b = w[3], body = w[entry+1];
    const uint32_t guard[] = {
        (2u<<16)|248, b,                       // Label
        (4u<<16)|61, vec, b+1, gid,            // Load GlobalInvocationId
        (5u<<16)|81, u, b+2, b+1, 0,           // CompositeExtract x
        (5u<<16)|65, ptr, b+3, pc, zero,       // AccessChain threads.x
        (4u<<16)|61, u, b+4, b+3,
        (5u<<16)|176, boolean, b+5, b+2, b+4,  // ULessThan
        (3u<<16)|247, body, 0,                 // SelectionMerge
        (4u<<16)|250, b+5, body, b+6,          // BranchConditional
        (2u<<16)|248, b+6, (1u<<16)|253        // Label, Return
    };
    const size_t add = sizeof guard / sizeof *guard;
    uint32_t *out = malloc((nw + add) * sizeof *w);
    if (!out) return NULL;
    memcpy(out, w, entry * sizeof *w);
    out[3] = b + 7;
    memcpy(out + entry, guard, sizeof guard);
    memcpy(out + entry + add, w + entry, (nw - entry) * sizeof *w);
    *outWords = nw + add;
    return out;
}
