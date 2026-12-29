// Apple GLD maps Managed buffers, then unmaps many small regions before the next
// draw. Snapshot the bytes at didModifyRange: the CPU copy can change again
// immediately. Only one batch is open under qlock. After vkCmdUpdateBuffer the
// bytes live in the command buffer, so only the handles and owners need slots.
// Separate pool: no nested locking of the one-shot command pool during submit.
#define N48GL_REGIONS 32
#define N48GL_BYTES 65536u
struct n48gl_upload {
    VkCommandBuffer cmd;
    _Atomic BOOL busy;
    unsigned n;
    __strong id owners[N48GL_REGIONS];
};
struct n48gl_range { VkBuffer dst; NSUInteger off, size, start; };
static struct {
    VkCommandPool pool;
    n48gl_upload slots[32], *pending;
    struct n48gl_range ranges[N48GL_REGIONS];
    uint32_t bytes[N48GL_BYTES / 4];
    NSUInteger used;
    unsigned writes;
    uint64_t generation;
    BOOL armed;
} n48up;

// A timeout is not a completed fence. Quarantine that slot instead of recycling
// a command buffer in flight. Releasing a no-copy owner can run application code:
// retire on the completion path, outside qlock, before making the slot available.
void n48gl_upload_done(n48gl_upload *p, VkResult status) {
    if (!p || status != VK_SUCCESS) return;
    while (p->n) p->owners[--p->n] = nil;
    atomic_store_explicit(&p->busy, NO, memory_order_release);
}
static n48gl_upload *n48gl_upload_take(void) {
    if (!n48up.pool) {
        VkCommandPoolCreateInfo ci = { .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
            .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, .queueFamilyIndex = N48R.qfi };
        if (vkCreateCommandPool(N48R.dev, &ci, NULL, &n48up.pool) != VK_SUCCESS) return NULL;
    }
    for (unsigned i = 0; i < sizeof n48up.slots / sizeof n48up.slots[0]; i++) {
        n48gl_upload *p = &n48up.slots[i];
        if (atomic_load_explicit(&p->busy, memory_order_acquire)) continue;
        if (!p->cmd) {
            VkCommandBufferAllocateInfo ai = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                .commandPool = n48up.pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1 };
            if (vkAllocateCommandBuffers(N48R.dev, &ai, &p->cmd) != VK_SUCCESS) return NULL;
        }
        atomic_store_explicit(&p->busy, YES, memory_order_relaxed);
        return p;
    }
    return NULL;
}

static VkResult n48gl_upload_record(n48gl_upload *p) {
    VkCommandBufferBeginInfo bi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
    VkResult r = vkBeginCommandBuffer(p->cmd, &bi); // implicit reset, pool has RESET_COMMAND_BUFFER
    if (r != VK_SUCCESS) return r;
    VkMemoryBarrier mb = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT, .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT };
    vkCmdPipelineBarrier(p->cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
    for (unsigned i = 0; i < p->n; i++) {
        const struct n48gl_range a = n48up.ranges[i];
        // Non-consecutive overlapping writes must still execute in API order.
        for (unsigned j = 0; j < i; j++) {
            const struct n48gl_range b = n48up.ranges[j];
            if (a.dst == b.dst && a.off < b.off+b.size && b.off < a.off+a.size) {
                vkCmdPipelineBarrier(p->cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
                break;
            }
        }
        N48DO.glUpload(p->cmd, a.dst, a.off, a.size, n48up.bytes + a.start/4);
    }
    mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    vkCmdPipelineBarrier(p->cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
    return vkEndCommandBuffer(p->cmd);
}

// All queue submissions (including synchronous readback and larger uploads)
// pass here with qlock held. If recording fails, keep the snapshot for retry
// and fail the consumer rather than letting it observe stale bytes.
VkResult n48_submit_locked(const VkCommandBuffer *cmd, uint32_t count, VkFence fence, n48gl_upload **prefix) {
    n48gl_upload *p = n48up.pending;
    VkCommandBuffer combined[N48B_MAX+1];
    VkSubmitInfo si = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = count, .pCommandBuffers = cmd };
    *prefix = NULL;
    if (!p) { const VkResult q = vkQueueSubmit(N48R.q, 1, &si, fence); if (q == VK_SUCCESS) atomic_fetch_add(&n48_on_gpu, 1); return q; }
    if (count > N48B_MAX) return VK_ERROR_INITIALIZATION_FAILED;
    VkResult r = n48gl_upload_record(p);
    if (r != VK_SUCCESS) return r;
    combined[0] = p->cmd;
    if (count) memcpy(combined+1, cmd, count*sizeof *cmd);
    si.pCommandBuffers = combined;
    si.commandBufferCount++;
    r = vkQueueSubmit(N48R.q, 1, &si, fence);
    if (r != VK_SUCCESS) return r;
    atomic_fetch_add(&n48_on_gpu, 1);
    *prefix = p;
    n48up.pending = NULL;
    atomic_fetch_add(&N48DO.uploadWrites, n48up.writes);
    atomic_fetch_add(&N48DO.uploadRegions, p->n);
    if (count) atomic_fetch_add(&N48DO.uploadJoined, 1);
    else atomic_fetch_add(&N48DO.uploadAlone, 1);
    return VK_SUCCESS;
}

// Idle clients must not pin the last batch indefinitely. This path is also
// used before an explicit queue idle; normal draws reuse their own fence.
VkResult n48gl_upload_drain_locked(void) {
    if (!n48up.pending) return VK_SUCCESS;
    VkFence f;
    VkFenceCreateInfo fi = { .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
    VkResult r = vkCreateFence(N48R.dev, &fi, NULL, &f);
    if (r != VK_SUCCESS) return r;
    n48gl_upload *p;
    r = n48_submit_locked(NULL, 0, f, &p);
    if (r != VK_SUCCESS) { vkDestroyFence(N48R.dev, f, NULL); return r; }
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
        VkResult w = vkWaitForFences(N48R.dev, 1, &f, VK_TRUE, 60000000000ull); n48_gpu_done(w);
        if (w != VK_SUCCESS) { N48LOG("GL upload: idle fence failed %d", w); return; }
        vkDestroyFence(N48R.dev, f, NULL);
        n48gl_upload_done(p, w);
    });
    return VK_SUCCESS;
}

static void n48gl_upload_arm(void) {
    const uint64_t generation = n48up.generation;
    n48up.armed = YES;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 8 * NSEC_PER_MSEC), dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
        pthread_mutex_lock(&N48R.qlock);
        n48up.armed = NO;
        if (n48up.pending) {
            if (generation != n48up.generation) n48gl_upload_arm();
            else {
                VkResult r = n48gl_upload_drain_locked();
                if (r != VK_SUCCESS) N48LOG("GL upload: idle submit failed %d", r);
            }
        }
        pthread_mutex_unlock(&N48R.qlock);
    });
}

BOOL n48gl_upload_add(id buffer, VkBuffer dst, NSRange r, const void *bytes) {
    // Never place a later write in front of an older, already batched draw.
    // Same lock order as n48b_flush_locked; no CPU fence wait here.
    pthread_mutex_lock(&N48B.mu);
    if (n48b_cbs.count) n48b_flush_locked(N48B_OTHER);
    pthread_mutex_lock(&N48R.qlock);
    n48gl_upload *p = n48up.pending;
    if (!p && (p = n48gl_upload_take())) {
        n48up.pending = p;
        n48up.used = n48up.writes = 0;
        n48up.generation++;
        if (!n48up.armed) n48gl_upload_arm();
    }
    BOOL ok = p && p->n < N48GL_REGIONS && r.length <= N48GL_BYTES - n48up.used;
    if (ok) {
        uint8_t *data = (uint8_t *)n48up.bytes;
        struct n48gl_range *tail = p->n ? &n48up.ranges[p->n-1] : NULL;
        if (tail && tail->dst == dst && r.location <= tail->off+tail->size && NSMaxRange(r) >= tail->off) {
            NSUInteger lo = MIN(r.location, tail->off), hi = MAX(NSMaxRange(r), tail->off+tail->size);
            if (lo < tail->off) memmove(data+tail->start+(tail->off-lo), data+tail->start, tail->size);
            tail->off = lo;
            tail->size = hi-lo;
        } else {
            p->owners[p->n] = buffer;
            tail = &n48up.ranges[p->n++];
            *tail = (struct n48gl_range){ dst, r.location, r.length, n48up.used };
        }
        memcpy(data+tail->start+(r.location-tail->off), bytes, r.length);
        n48up.used = tail->start+tail->size;
        n48up.writes++;
    }
    pthread_mutex_unlock(&N48R.qlock);
    pthread_mutex_unlock(&N48B.mu);
    return ok;
}
