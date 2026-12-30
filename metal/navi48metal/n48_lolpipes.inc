// n48_lolpipes.inc (n48_lol.h): League of Legends asks for a pipeline in the frame that first draws with it, and a pipeline no
// cache holds took 8..35 ms there (135 of 2390 in one session, 27 Dec 2026). The vertex stage is most of that and few vertex functions are behind them all.
//   1. the ordinary request, with "fail when a compile is needed": a cached pipeline comes back exactly as before;
//   2. else the vertex stage + its fixed state as a library (kept, one per function / layout / pass formats), the fragment stage + output as another, linked;
//   A cached pipeline has its vertex library made on the background queue, once: 120 of 132 slow requests used a vertex function an earlier pipeline had.
//   3. the ordinary request runs on a background queue and its pipeline replaces the linked one between two encoders. The linked one lives as long as the object.
#include <stdatomic.h>
static __thread int n48lol_mode;   // The background queue: 1 = the ordinary compile, 2 = only the vertex library
static dispatch_queue_t n48lol_q(void) {
    static dispatch_queue_t q; static dispatch_once_t once;
    dispatch_once(&once, ^{ q = dispatch_queue_create("navi48.lolpipes", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0)); });
    return q;
}
static dispatch_group_t n48lol_g; static _Atomic int n48lol_ended;
static void n48lol_later(dispatch_block_t work) {
    static dispatch_once_t once; dispatch_once(&once, ^{ n48lol_g = dispatch_group_create(); });
    if (!atomic_load(&n48lol_ended)) dispatch_group_async(n48lol_g, n48lol_q(), ^{ if (!atomic_load(&n48lol_ended)) work(); });
}
// The process is ending (n48_pc_atexit): what waits in the queue is dropped, the compile that runs may finish before RADV's own exit handlers.
void n48lol_pipes_end(void) { atomic_store(&n48lol_ended, 1); if (n48lol_g) (void)dispatch_group_wait(n48lol_g, dispatch_time(DISPATCH_TIME_NOW, 2 * NSEC_PER_SEC)); }
static VkPipelineLayout n48lol_layout(VkDescriptorSetLayout a, VkDescriptorSetLayout b) {
    const VkDescriptorSetLayout l[2] = { a, b }; VkPipelineLayout p = VK_NULL_HANDLE;
    VkPipelineLayoutCreateInfo ci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .flags = VK_PIPELINE_LAYOUT_CREATE_INDEPENDENT_SETS_BIT_EXT, .setLayoutCount = 2, .pSetLayouts = l };
    return vkCreatePipelineLayout(N48R.dev, &ci, NULL, &p) == VK_SUCCESS ? p : VK_NULL_HANDLE;
}
static VkPipeline n48lol_lib(const VkGraphicsPipelineCreateInfo *g, VkGraphicsPipelineLibraryFlagsEXT parts, VkPipelineLayout l) {
    VkGraphicsPipelineLibraryCreateInfoEXT li = { .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT, .flags = parts };
    VkGraphicsPipelineCreateInfo c = *g; c.pNext = &li; c.flags = VK_PIPELINE_CREATE_LIBRARY_BIT_KHR; c.layout = l; c.stageCount = 1;
    if (parts & VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_SHADER_BIT_EXT) { c.pStages = &g->pStages[1]; c.pVertexInputState = NULL; c.pInputAssemblyState = NULL; c.pViewportState = NULL; c.pRasterizationState = NULL; }
    else { c.pMultisampleState = NULL; c.pDepthStencilState = NULL; c.pColorBlendState = NULL; }
    VkPipeline p = VK_NULL_HANDLE;
    return vkCreateGraphicsPipelines(N48R.dev, N48R.pc, 1, &c, NULL, &p) == VK_SUCCESS ? p : VK_NULL_HANDLE;
}
static NSData *n48lol_vs_hash(NSData *spv, const char *ep, size_t n) {   // The vertex module and its entry point (the whole name field)
    uint8_t h[CC_SHA256_DIGEST_LENGTH]; CC_SHA256_CTX cx; CC_SHA256_Init(&cx); CC_SHA256_Update(&cx, spv.bytes, (CC_LONG)spv.length); CC_SHA256_Update(&cx, ep, (CC_LONG)n); CC_SHA256_Final(h, &cx);
    return [NSData dataWithBytes:h length:sizeof h];
}
static NSMutableDictionary<NSData *, NSValue *> *n48lol_libs; static NSLock *n48lol_lk;   // NULL inside = being made
static void n48lol_open(void) { static dispatch_once_t once; dispatch_once(&once, ^{ n48lol_libs = [NSMutableDictionary dictionary]; n48lol_lk = [NSLock new]; }); }
static BOOL n48lol_claim(NSData *key) {   // YES once per key: the caller has the library made
    n48lol_open(); [n48lol_lk lock]; const BOOL y = !n48lol_libs[key] && n48lol_libs.count < 4096; if (y) n48lol_libs[key] = [NSValue valueWithPointer:NULL]; [n48lol_lk unlock]; return y;
}
static VkPipeline n48lol_vertex(const VkGraphicsPipelineCreateInfo *g, NSData *key, VkDescriptorSetLayout d0, BOOL *known) {   // Never destroyed
    n48lol_open(); [n48lol_lk lock]; VkPipeline v = (VkPipeline)n48lol_libs[key].pointerValue; const BOOL room = n48lol_libs[key] || n48lol_libs.count < 4096; [n48lol_lk unlock];
    *known = v != VK_NULL_HANDLE; if (v || !room) return v;
    VkPipelineLayout l = n48lol_layout(d0, VK_NULL_HANDLE); if (!l) return VK_NULL_HANDLE;
    v = n48lol_lib(g, VK_GRAPHICS_PIPELINE_LIBRARY_VERTEX_INPUT_INTERFACE_BIT_EXT | VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT, l);
    vkDestroyPipelineLayout(N48R.dev, l, NULL); if (!v) return VK_NULL_HANDLE;
    [n48lol_lk lock]; VkPipeline o = (VkPipeline)n48lol_libs[key].pointerValue; if (!o) n48lol_libs[key] = [NSValue valueWithPointer:(void *)v]; [n48lol_lk unlock];
    if (o) { vkDestroyPipeline(N48R.dev, v, NULL); v = o; }   // Another thread was first
    return v;
}
// key = everything the vertex library is made from. NULL = not possible, the caller compiles as before.
static VkPipeline n48lol_link(const VkGraphicsPipelineCreateInfo *g, NSData *key, VkDescriptorSetLayout d0, VkDescriptorSetLayout d1, BOOL *known) {
    VkPipeline v = n48lol_vertex(g, key, d0, known); if (!v) return VK_NULL_HANDLE;
    VkPipeline out = VK_NULL_HANDLE, f = VK_NULL_HANDLE; VkPipelineLayout lf = n48lol_layout(VK_NULL_HANDLE, d1), lb = n48lol_layout(d0, d1);
    if (lf && lb) f = n48lol_lib(g, VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_SHADER_BIT_EXT | VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_OUTPUT_INTERFACE_BIT_EXT, lf);
    if (f) {
        const VkPipeline two[2] = { v, f };
        VkPipelineLibraryCreateInfoKHR li = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LIBRARY_CREATE_INFO_KHR, .libraryCount = 2, .pLibraries = two };
        VkGraphicsPipelineCreateInfo c = { .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &li, .layout = lb, .renderPass = g->renderPass, .basePipelineIndex = -1 };
        if (vkCreateGraphicsPipelines(N48R.dev, VK_NULL_HANDLE, 1, &c, NULL, &out) != VK_SUCCESS) out = VK_NULL_HANDLE;
        vkDestroyPipeline(N48R.dev, f, NULL);
    }
    if (lf) vkDestroyPipelineLayout(N48R.dev, lf, NULL);
    if (lb) vkDestroyPipelineLayout(N48R.dev, lb, NULL);
    return out;
}
