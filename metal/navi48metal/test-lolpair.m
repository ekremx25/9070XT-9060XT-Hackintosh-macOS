// Host test of n48_lolpair.inc: a packed reflection comes back whole, the table's limits, and who destroys the shader modules.
#define _DARWIN_C_SOURCE
#import <Foundation/Foundation.h>
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <mach-o/dyld.h>
#define N48S_NO_VULKAN_H
typedef enum { VK_FORMAT_R8_UINT = 13, VK_FORMAT_R8G8_UINT = 20, VK_FORMAT_R8G8B8_UINT = 27, VK_FORMAT_R8G8B8A8_UINT = 41, VK_FORMAT_R16_UINT = 74,
   VK_FORMAT_R16_SFLOAT = 76, VK_FORMAT_R16G16_UINT = 81, VK_FORMAT_R16G16_SFLOAT = 83, VK_FORMAT_R16G16B16_UINT = 88, VK_FORMAT_R16G16B16_SFLOAT = 90,
   VK_FORMAT_R16G16B16A16_UINT = 95, VK_FORMAT_R16G16B16A16_SFLOAT = 97, VK_FORMAT_R32_UINT = 98, VK_FORMAT_R32_SFLOAT = 100, VK_FORMAT_R32G32_UINT = 101,
   VK_FORMAT_R32G32_SFLOAT = 103, VK_FORMAT_R32G32B32_UINT = 104, VK_FORMAT_R32G32B32_SFLOAT = 106, VK_FORMAT_R32G32B32A32_UINT = 107,
   VK_FORMAT_R32G32B32A32_SFLOAT = 109, VK_FORMAT_R64_SFLOAT = 112, VK_FORMAT_R64G64_SFLOAT = 115, VK_FORMAT_R64G64B64_SFLOAT = 118,
   VK_FORMAT_R64G64B64A64_SFLOAT = 121 } VkFormat;
typedef enum { VK_DESCRIPTOR_TYPE_SAMPLER = 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER = 1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE = 2, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE = 3,
   VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER = 4, VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER = 5, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER = 6, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER = 7,
   VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT = 10, VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR = 1000150000 } VkDescriptorType;
typedef enum { VK_VERTEX_INPUT_RATE_VERTEX = 0 } VkVertexInputRate;
typedef struct { uint32_t location, binding; VkFormat format; uint32_t offset; } VkVertexInputAttributeDescription;
typedef struct { uint32_t binding, stride; VkVertexInputRate inputRate; } VkVertexInputBindingDescription;
#pragma clang diagnostic ignored "-Wunused-function"
#include "n48_spvrefl.h"
typedef struct VkMod_T *VkShaderModule;
#define VK_NULL_HANDLE NULL
static struct { int ok; void *dev; } N48R = { 1, NULL };
static _Atomic int destroyed;
static void vkDestroyShaderModule(void *d, VkShaderModule m, void *a) { (void)d; (void)m; (void)a; atomic_fetch_add(&destroyed, 1); }
#include "n48_lolpair.inc"
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); return 1; } } while (0)
static NSData *key(uint32_t i) { return [NSData dataWithBytes:&i length:sizeof i]; }
static N48LolPair *made(size_t n, uintptr_t m) { N48LolPair *p = [N48LolPair new]; p->vsd = [NSMutableData dataWithLength:n]; p->fsp = [NSMutableData dataWithLength:n]; p->vs = (VkShaderModule)m; p->fs = (VkShaderModule)(m ? m + 1 : 0); return p; }
static void fill(void *p, size_t n, unsigned seed) { for (size_t i = 0; i < n; i++) ((unsigned char *)p)[i] = (unsigned char)(seed = seed * 1103515245u + 12345u, seed >> 16); }
int main(void) {
    N48sRefl *a = calloc(1, sizeof *a), *b; CHECK(a);
    for (int set = 0; set < 2; set++) for (int round = 0; round < 3; round++) {                 // no binding, some, every one
        memset(a, 0, sizeof *a); fill(&a->maxset, N48LOL_TAIL, 7u + (unsigned)round);
        uint32_t used = 0; for (uint32_t i = 0; i < N48S_MAXBIND; i++) if (round == 2 || (round == 1 && (i % 37 == 0 || i == N48S_MAXBIND - 1))) { fill(&a->bind[set][i], sizeof a->bind[set][i], i); a->bind[set][i].used = 1; used++; }
        NSData *d = n48lol_pack(a, set); CHECK(d.length == N48LOL_TAIL + used * sizeof(n48lol_row)); b = n48lol_unpack(d, set); CHECK(b);
        CHECK(!memcmp(a->bind[set], b->bind[set], sizeof a->bind[set]) && !memcmp(&a->maxset, &b->maxset, N48LOL_TAIL)); free(b);
    }
    free(a);
    @autoreleasepool {
        CHECK(!n48lol_pair_find(nil) && !n48lol_pair_find(key(1)) && !n48lol_pairHits);
        @autoreleasepool { N48LolPair *p = made(100, 0x10); CHECK(n48lol_pair_keep(key(1), p) && N48LPAIR.bytes == 400); }
        CHECK(!destroyed && n48lol_pair_find(key(1))->vs == (VkShaderModule)0x10 && n48lol_pairHits == 1);  // the table holds it
        N48LolPair *q = made(100, 0x20); CHECK(!n48lol_pair_keep(key(1), q) && N48LPAIR.bytes == 400);        // another thread was first
        q->vs = q->fs = VK_NULL_HANDLE; q = nil; CHECK(!destroyed);                                          // those modules stay the pipeline's
        CHECK(!n48lol_pair_keep(key(2), made(N48LOL_PAIR_BYTES / 4, 0))); CHECK(!n48lol_pair_find(key(2)));   // over the limit by what is kept already
        _Atomic int bad = 0, *pb = &bad;
        dispatch_apply(20000, dispatch_get_global_queue(0, 0), ^(size_t i) { const uint32_t k = 10 + (uint32_t)i % 500; N48LolPair *x = n48lol_pair_find(key(k)); if (!x) (void)n48lol_pair_keep(key(k), made(k, 0)); x = n48lol_pair_find(key(k)); if (!x || x->vsd.length != k) atomic_fetch_add(pb, 1); });
        CHECK(!bad && N48LPAIR.tab.count == 501 && n48lol_pairKept == 501);
        for (uint32_t i = 1000; N48LPAIR.tab.count < N48LOL_PAIRS; i++) CHECK(n48lol_pair_keep(key(i), made(1, 0)));
        CHECK(!n48lol_pair_keep(key(900000), made(1, 0)) && N48LPAIR.tab.count == N48LOL_PAIRS);
    }
    @autoreleasepool { [N48LPAIR.tab removeAllObjects]; }
    CHECK(destroyed == 2); puts("test-lolpair: PASS"); return 0;
}
