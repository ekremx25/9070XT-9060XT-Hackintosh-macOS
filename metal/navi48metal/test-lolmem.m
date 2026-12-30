// Host test of n48_lolmem.h with real cache files: what is kept, and when a kept shader must be read again.
#define _DARWIN_C_SOURCE
#import <Foundation/Foundation.h>
#include <errno.h>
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
#include "n48_xlate.h"
#include "n48_lolmem.h"
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); return 1; } } while (0)
static void file(NSString *p, const char *text) { [[NSData dataWithBytes:text length:strlen(text)] writeToFile:p atomically:YES]; }
int main(void) { @autoreleasepool {
    char t[] = "/tmp/n48lolmem.XXXXXX"; CHECK(mkdtemp(t)); NSString *dir = @(t);
    NSString *sha = [@"" stringByPaddingToLength:64 withString:@"ab" startingAtIndex:0], *other = [@"" stringByPaddingToLength:64 withString:@"cd" startingAtIndex:0];
    NSString *pub = [dir stringByAppendingPathComponent:[sha stringByAppendingString:@".pub"]], *crash = [dir stringByAppendingPathComponent:[sha stringByAppendingString:@".crash"]];
    NSData *spv = [NSMutableData dataWithLength:64]; NSDictionary *meta = @{ @"stage": @"Vertex" };
    n48lolmem_id a, b;
    CHECK(!n48lolmem_look(t, sha.UTF8String, &a) && !n48lolmem_look(t, "../x", &a));          // no manifest, no entry; a bad key
    file(pub, "one"); CHECK(n48lolmem_look(t, sha.UTF8String, &a));
    CHECK(!n48lolmem_get(dir, sha, &a)); n48lolmem_put(dir, sha, &a, spv, meta);
    N48LolMod *m = n48lolmem_get(dir, sha, &a); CHECK(m && m->spv == spv && m->meta == meta && N48LM.bytes == 64);
    CHECK(!n48lolmem_get(dir, other, &a) && !n48lolmem_get(@"/elsewhere", sha, &a));
    struct timeval tv[2]; gettimeofday(&tv[0], NULL); tv[0].tv_sec += 100; tv[1] = tv[0]; CHECK(!utimes(pub.fileSystemRepresentation, tv));
    CHECK(n48lolmem_look(t, sha.UTF8String, &b) && n48lolmem_get(dir, sha, &b));               // a refreshed time is no new entry
    file(crash, "x"); CHECK(!n48lolmem_look(t, sha.UTF8String, &b)); CHECK(!unlink(crash.fileSystemRepresentation));   // quarantined
    file(pub, "two"); CHECK(n48lolmem_look(t, sha.UTF8String, &b) && !n48lolmem_same(&a, &b));  // replaced, the same size
    CHECK(!n48lolmem_get(dir, sha, &b) && N48LM.bytes == 0 && N48LM.tab.count == 0);
    n48lolmem_put(dir, sha, &a, spv, meta); CHECK(!n48lolmem_get(dir, sha, &b));                // replaced while it was read
    n48lolmem_put(dir, sha, &b, spv, nil); n48lolmem_put(dir, sha, &b, [NSData data], meta); CHECK(N48LM.tab.count == 0);
    n48lolmem_put(dir, sha, &b, spv, meta); n48lolmem_put(dir, sha, &b, spv, meta); CHECK(N48LM.bytes == 64);   // stored twice, counted once
    n48lolmem_put(dir, other, &b, [NSMutableData dataWithLength:N48LOLMEM_MAX_BYTES], meta); CHECK(N48LM.tab.count == 1 && N48LM.bytes == 64);   // over the limit
    CHECK(!unlink(pub.fileSystemRepresentation) && !n48lolmem_look(t, sha.UTF8String, &b));
    CHECK(!symlink("/etc/hosts", pub.fileSystemRepresentation) && !n48lolmem_look(t, sha.UTF8String, &b) && !unlink(pub.fileSystemRepresentation));
    NSObject *f = [NSObject new], *g = [NSObject new];
    CHECK(!n48lolmem_sha(f) && !n48lolmem_sha(nil) && !n48lolmem_plain(f)); n48lolmem_note(f, sha, YES); CHECK(!n48lolmem_sha(f));   // the key depends on the sample count
    n48lolmem_note(f, sha, NO); n48lolmem_note(nil, sha, NO); n48lolmem_set_plain(f); CHECK([n48lolmem_sha(f) isEqual:sha] && n48lolmem_plain(f) && !n48lolmem_sha(g) && !n48lolmem_plain(g));
    file(pub, "three"); CHECK(n48lolmem_look(t, sha.UTF8String, &b)); n48lolmem_put(dir, sha, &b, spv, meta); const n48lolmem_id c = b; _Atomic int bad = 0, *pb = &bad;
    dispatch_apply(20000, dispatch_get_global_queue(0, 0), ^(size_t i) { if (i % 7 == 0) n48lolmem_put(dir, sha, &c, spv, meta); else { N48LolMod *x = n48lolmem_get(dir, sha, &c); if (!x || x->spv.length != 64) atomic_fetch_add(pb, 1); } });
    CHECK(!bad && N48LM.bytes == 64);
    CHECK(!unlink(pub.fileSystemRepresentation) && !rmdir(t)); puts("test-lolmem: PASS"); return 0; } }
