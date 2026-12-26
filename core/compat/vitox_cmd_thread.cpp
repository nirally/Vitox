// Vitox 0.5.0.82 PERF: GPU command recording on a second CPU core.
//
// On the slow CPU cores of an Xbox One, a scene with 2900 draws kept Vita3K's render thread busy for ~75 ms: half of it
// inside Dozen (Vulkan -> D3D12) and the D3D12 driver. Everything the render thread records (vkCmd*, begin/end of command
// buffers, vkUpdateDescriptorSets, vkResetCommandPool, vkQueueSubmit) is copied into a ring and executed by one worker
// thread in the same order, so Vita3K prepares the next draws while Dozen translates the previous ones.
//
// The rules that keep this correct:
// - one producer (the render thread, vitox_cmd_thread_claim) and one consumer, strict order.
// - a call that needs an answer about recorded work (waits, vkDeviceWaitIdle, frees of command buffers) first makes the
//   recorded work visible to the worker (publish), or waits until the worker has finished it (drain).
// - Vulkan's own rules already forbid destroying or rewriting anything that recorded work uses before its fence signals;
//   the fence of queued work cannot signal before the worker has submitted it.
// - other threads call the driver directly; the queue itself is guarded by queue_m.
// - anything unusual (pNext chains that are not copied here, huge data) is executed directly after a drain.
#define VULKAN_HPP_DISPATCH_LOADER_DYNAMIC 1
#include <vulkan/vulkan.hpp>

#include "vitox_cmd_thread.h"
#include "vitox_timeline.h"

#include <util/log.h>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <intrin.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <new>
#include <thread>
#include <tuple>
#include <utility>

extern int vitox_texdiag_mode; // vitox_homebrew_launcher.cpp

// 0.5.0.86 DIAGNOSTIC timeline (texdiag >= 60): what the busy threads do during a short capture (vitox_homebrew_launcher.cpp
// starts one now and then and logs it)
VitoxTlEvent vitox_tl_events[VITOX_TL_MAX];
std::atomic<unsigned> vitox_tl_count{ VITOX_TL_MAX }; // VITOX_TL_MAX = off
extern "C" long long vitox_tl_now() {
    if (vitox_tl_count.load(std::memory_order_relaxed) >= VITOX_TL_MAX)
        return 0;
    LARGE_INTEGER q;
    QueryPerformanceCounter(&q);
    return q.QuadPart;
}
extern "C" void vitox_tl_add(const char *what, long long t0, uint32_t a, uint32_t b, unsigned min_us) {
    if (!t0)
        return;
    LARGE_INTEGER q;
    QueryPerformanceCounter(&q);
    static const long long per_us = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return f.QuadPart / 1000000;
    }();
    if (q.QuadPart - t0 < min_us * per_us)
        return;
    const unsigned i = vitox_tl_count.fetch_add(1, std::memory_order_relaxed);
    if (i < VITOX_TL_MAX)
        vitox_tl_events[i] = { t0, q.QuadPart, GetCurrentThreadId(), a, b, what };
    else
        vitox_tl_count.store(VITOX_TL_MAX, std::memory_order_relaxed);
}

namespace {

// ---- the ring ----
using RunFn = void (*)(const uint8_t *payload);
struct Header {
    RunFn fn; // nullptr = skip to the start of the ring
    uint64_t size; // header + payload, a multiple of 16
};
static_assert(sizeof(Header) == 16);

constexpr uint64_t kRing = 16ull << 20; // bytes, a power of two
constexpr uint64_t kPublish = 4096; // the worker sees new work in batches: the shared counter is not touched for every call

alignas(16) uint8_t *g_ring = nullptr;
alignas(64) std::atomic<uint64_t> g_head{ 0 }; // published by the producer
alignas(64) std::atomic<uint64_t> g_tail{ 0 }; // finished by the worker
alignas(64) std::atomic<uint32_t> g_worker_sleeps{ 0 };
std::atomic<uint32_t> g_tail_waiters{ 0 };
alignas(64) uint64_t g_write = 0; // producer only
uint64_t g_published = 0; // producer only
uint64_t g_tail_seen = 0; // producer only

std::atomic<bool> g_enabled{ false };
bool g_installed = false;
std::mutex g_queue_m; // the VkQueue is externally synchronised; the worker and direct submits share it
std::atomic<uint32_t> g_errors{ 0 };
thread_local bool t_producer = false;

void publish() {
    if (g_published == g_write)
        return;
    g_published = g_write;
    g_head.store(g_write, std::memory_order_seq_cst);
    if (g_worker_sleeps.load(std::memory_order_seq_cst))
        g_head.notify_one();
}

void wait_tail(uint64_t target) {
    for (int i = 0; i < 2000; ++i) {
        if (g_tail.load(std::memory_order_acquire) >= target)
            return;
        _mm_pause();
    }
    g_tail_waiters.fetch_add(1, std::memory_order_seq_cst);
    for (uint64_t t; (t = g_tail.load(std::memory_order_seq_cst)) < target;)
        g_tail.wait(t);
    g_tail_waiters.fetch_sub(1, std::memory_order_seq_cst);
}

// producer: everything recorded so far has reached the driver when this returns
void drain() {
    publish();
    wait_tail(g_write);
}
// any other thread: what is published now
void drain_published() {
    wait_tail(g_head.load(std::memory_order_acquire));
}

uint8_t *begin_record(RunFn fn, size_t payload) {
    const uint64_t size = (sizeof(Header) + payload + 15) & ~15ull;
    const uint64_t left = kRing - (g_write & (kRing - 1));
    const uint64_t need = size > left ? left + size : size;
    if (g_write + need - g_tail_seen > kRing) {
        g_tail_seen = g_tail.load(std::memory_order_acquire);
        if (g_write + need - g_tail_seen > kRing) {
            publish();
            wait_tail(g_write + need - kRing);
            g_tail_seen = g_tail.load(std::memory_order_acquire);
        }
    }
    if (size > left) {
        new (g_ring + (g_write & (kRing - 1))) Header{ nullptr, left };
        g_write += left;
    }
    uint8_t *at = g_ring + (g_write & (kRing - 1));
    new (at) Header{ fn, size };
    g_write += size;
    return at + sizeof(Header);
}
void end_record() {
    if (g_write - g_published >= kPublish)
        publish();
}
constexpr size_t kLargest = kRing / 8; // a bigger record is executed directly

void worker() {
    SetThreadDescription(GetCurrentThread(), L"Vitox GPU commands");
    uint64_t t = 0;
    for (;;) {
        uint64_t h = g_head.load(std::memory_order_acquire);
        if (h == t) {
            const long long tl = vitox_tl_now();
            for (int i = 0; i < 3000 && h == t; ++i) {
                _mm_pause();
                h = g_head.load(std::memory_order_acquire);
            }
            if (h == t) {
                g_worker_sleeps.store(1, std::memory_order_seq_cst);
                while ((h = g_head.load(std::memory_order_seq_cst)) == t)
                    g_head.wait(t);
                g_worker_sleeps.store(0, std::memory_order_seq_cst);
            }
            vitox_tl_add("worker-idle", tl, 0, 0, 100);
        }
        uint64_t told = t;
        while (t != h) {
            const auto *r = reinterpret_cast<const Header *>(g_ring + (t & (kRing - 1)));
            const uint64_t size = r->size; // the producer may reuse the record as soon as the tail has passed it
            if (r->fn)
                r->fn(reinterpret_cast<const uint8_t *>(r + 1));
            t += size;
            if (t - told >= 256 * 1024) {
                told = t;
                g_tail.store(t, std::memory_order_seq_cst);
                if (g_tail_waiters.load(std::memory_order_seq_cst))
                    g_tail.notify_all();
            }
        }
        g_tail.store(t, std::memory_order_seq_cst);
        if (g_tail_waiters.load(std::memory_order_seq_cst))
            g_tail.notify_all();
    }
}

void note_error(const char *what, VkResult r) {
    if (r != VK_SUCCESS && g_errors.fetch_add(1) < 8)
        LOG_ERROR("Vitox command thread: {} -> {}", what, vk::to_string(static_cast<vk::Result>(r)));
}

// ---- records: a fixed part followed by the arrays it points to ----
struct Writer {
    uint8_t *at;
    template <typename T>
    const T *copy(const T *src, size_t n) {
        T *dst = reinterpret_cast<T *>(at);
        if (n)
            memcpy(dst, src, n * sizeof(T));
        at += (n * sizeof(T) + 7) & ~size_t{ 7 };
        return dst; // the ring does not move: the pointer is valid for the worker as well
    }
};
template <typename T>
constexpr size_t bytes(size_t n) { return (n * sizeof(T) + 7) & ~size_t{ 7 }; }

// calls without pointers: the arguments are the record
template <auto &Real, typename Pfn>
struct Plain;
template <auto &Real, typename R, typename... A>
struct Plain<Real, R(VKAPI_PTR *)(A...)> {
    using Args = std::tuple<A...>;
    static void run(const uint8_t *p) {
        if constexpr (std::is_void_v<R>)
            std::apply(Real, *reinterpret_cast<const Args *>(p));
        else
            note_error("command buffer call", std::apply(Real, *reinterpret_cast<const Args *>(p)));
    }
    static R VKAPI_CALL call(A... a) {
        if (!t_producer)
            return Real(a...);
        new (begin_record(&run, sizeof(Args))) Args(a...);
        end_record();
        if constexpr (!std::is_void_v<R>)
            return VK_SUCCESS;
    }
};

// calls with arrays: `Fixed` holds the arguments with the pointers replaced by the copies
#define VITOX_REAL(name) PFN_##name real_##name = nullptr
VITOX_REAL(vkCmdBindPipeline);
VITOX_REAL(vkCmdSetViewport);
VITOX_REAL(vkCmdSetScissor);
VITOX_REAL(vkCmdSetLineWidth);
VITOX_REAL(vkCmdSetDepthBias);
VITOX_REAL(vkCmdSetStencilCompareMask);
VITOX_REAL(vkCmdSetStencilWriteMask);
VITOX_REAL(vkCmdSetStencilReference);
VITOX_REAL(vkCmdBindDescriptorSets);
VITOX_REAL(vkCmdBindIndexBuffer);
VITOX_REAL(vkCmdBindVertexBuffers);
VITOX_REAL(vkCmdDraw);
VITOX_REAL(vkCmdDrawIndexed);
VITOX_REAL(vkCmdDispatch);
VITOX_REAL(vkCmdCopyBuffer);
VITOX_REAL(vkCmdCopyImage);
VITOX_REAL(vkCmdBlitImage);
VITOX_REAL(vkCmdCopyBufferToImage);
VITOX_REAL(vkCmdCopyImageToBuffer);
VITOX_REAL(vkCmdUpdateBuffer);
VITOX_REAL(vkCmdFillBuffer);
VITOX_REAL(vkCmdClearColorImage);
VITOX_REAL(vkCmdClearDepthStencilImage);
VITOX_REAL(vkCmdClearAttachments);
VITOX_REAL(vkCmdPipelineBarrier);
VITOX_REAL(vkCmdBeginQuery);
VITOX_REAL(vkCmdEndQuery);
VITOX_REAL(vkCmdResetQueryPool);
VITOX_REAL(vkCmdCopyQueryPoolResults);
VITOX_REAL(vkCmdPushConstants);
VITOX_REAL(vkCmdBeginRenderPass);
VITOX_REAL(vkCmdNextSubpass);
VITOX_REAL(vkCmdEndRenderPass);
VITOX_REAL(vkBeginCommandBuffer);
VITOX_REAL(vkEndCommandBuffer);
VITOX_REAL(vkResetCommandBuffer);
VITOX_REAL(vkResetCommandPool);
VITOX_REAL(vkUpdateDescriptorSets);
VITOX_REAL(vkQueueSubmit);
VITOX_REAL(vkQueueWaitIdle);
VITOX_REAL(vkDeviceWaitIdle);
VITOX_REAL(vkWaitForFences);
VITOX_REAL(vkGetFenceStatus);
VITOX_REAL(vkAllocateCommandBuffers);
VITOX_REAL(vkFreeCommandBuffers);
VITOX_REAL(vkDestroyCommandPool);
VITOX_REAL(vkGetQueryPoolResults);
#undef VITOX_REAL

#define VITOX_DIRECT_IF(condition, ...) \
    if (condition) {                    \
        drain();                        \
        return __VA_ARGS__;             \
    }

VKAPI_ATTR void VKAPI_CALL cmd_set_viewport(VkCommandBuffer cb, uint32_t first, uint32_t n, const VkViewport *v) {
    if (!t_producer)
        return real_vkCmdSetViewport(cb, first, n, v);
    struct P { VkCommandBuffer cb; uint32_t first, n; const VkViewport *v; };
    uint8_t *m = begin_record([](const uint8_t *b) { const P &p = *reinterpret_cast<const P *>(b); real_vkCmdSetViewport(p.cb, p.first, p.n, p.v); }, sizeof(P) + bytes<VkViewport>(n));
    Writer w{ m + sizeof(P) };
    new (m) P{ cb, first, n, w.copy(v, n) };
    end_record();
}
VKAPI_ATTR void VKAPI_CALL cmd_set_scissor(VkCommandBuffer cb, uint32_t first, uint32_t n, const VkRect2D *v) {
    if (!t_producer)
        return real_vkCmdSetScissor(cb, first, n, v);
    struct P { VkCommandBuffer cb; uint32_t first, n; const VkRect2D *v; };
    uint8_t *m = begin_record([](const uint8_t *b) { const P &p = *reinterpret_cast<const P *>(b); real_vkCmdSetScissor(p.cb, p.first, p.n, p.v); }, sizeof(P) + bytes<VkRect2D>(n));
    Writer w{ m + sizeof(P) };
    new (m) P{ cb, first, n, w.copy(v, n) };
    end_record();
}
VKAPI_ATTR void VKAPI_CALL cmd_bind_descriptor_sets(VkCommandBuffer cb, VkPipelineBindPoint bp, VkPipelineLayout layout, uint32_t first, uint32_t n,
    const VkDescriptorSet *sets, uint32_t nd, const uint32_t *dyn) {
    if (!t_producer)
        return real_vkCmdBindDescriptorSets(cb, bp, layout, first, n, sets, nd, dyn);
    struct P { VkCommandBuffer cb; VkPipelineLayout layout; const VkDescriptorSet *sets; const uint32_t *dyn; VkPipelineBindPoint bp; uint32_t first, n, nd; };
    uint8_t *m = begin_record([](const uint8_t *b) {
        const P &p = *reinterpret_cast<const P *>(b);
        real_vkCmdBindDescriptorSets(p.cb, p.bp, p.layout, p.first, p.n, p.sets, p.nd, p.dyn); }, sizeof(P) + bytes<VkDescriptorSet>(n) + bytes<uint32_t>(nd));
    Writer w{ m + sizeof(P) };
    const VkDescriptorSet *s = w.copy(sets, n);
    new (m) P{ cb, layout, s, w.copy(dyn, nd), bp, first, n, nd };
    end_record();
}
VKAPI_ATTR void VKAPI_CALL cmd_bind_vertex_buffers(VkCommandBuffer cb, uint32_t first, uint32_t n, const VkBuffer *bufs, const VkDeviceSize *offs) {
    if (!t_producer)
        return real_vkCmdBindVertexBuffers(cb, first, n, bufs, offs);
    struct P { VkCommandBuffer cb; uint32_t first, n; const VkBuffer *bufs; const VkDeviceSize *offs; };
    uint8_t *m = begin_record([](const uint8_t *b) { const P &p = *reinterpret_cast<const P *>(b); real_vkCmdBindVertexBuffers(p.cb, p.first, p.n, p.bufs, p.offs); },
        sizeof(P) + bytes<VkBuffer>(n) + bytes<VkDeviceSize>(n));
    Writer w{ m + sizeof(P) };
    const VkBuffer *b = w.copy(bufs, n);
    new (m) P{ cb, first, n, b, w.copy(offs, n) };
    end_record();
}
VKAPI_ATTR void VKAPI_CALL cmd_copy_buffer(VkCommandBuffer cb, VkBuffer s, VkBuffer d, uint32_t n, const VkBufferCopy *r) {
    if (!t_producer)
        return real_vkCmdCopyBuffer(cb, s, d, n, r);
    VITOX_DIRECT_IF(n * sizeof(VkBufferCopy) > kLargest, real_vkCmdCopyBuffer(cb, s, d, n, r))
    struct P { VkCommandBuffer cb; VkBuffer s, d; const VkBufferCopy *r; uint32_t n; };
    uint8_t *m = begin_record([](const uint8_t *b) { const P &p = *reinterpret_cast<const P *>(b); real_vkCmdCopyBuffer(p.cb, p.s, p.d, p.n, p.r); }, sizeof(P) + bytes<VkBufferCopy>(n));
    Writer w{ m + sizeof(P) };
    new (m) P{ cb, s, d, w.copy(r, n), n };
    end_record();
}
VKAPI_ATTR void VKAPI_CALL cmd_copy_image(VkCommandBuffer cb, VkImage s, VkImageLayout sl, VkImage d, VkImageLayout dl, uint32_t n, const VkImageCopy *r) {
    if (!t_producer)
        return real_vkCmdCopyImage(cb, s, sl, d, dl, n, r);
    struct P { VkCommandBuffer cb; VkImage s, d; VkImageLayout sl, dl; const VkImageCopy *r; uint32_t n; };
    uint8_t *m = begin_record([](const uint8_t *b) { const P &p = *reinterpret_cast<const P *>(b); real_vkCmdCopyImage(p.cb, p.s, p.sl, p.d, p.dl, p.n, p.r); }, sizeof(P) + bytes<VkImageCopy>(n));
    Writer w{ m + sizeof(P) };
    new (m) P{ cb, s, d, sl, dl, w.copy(r, n), n };
    end_record();
}
VKAPI_ATTR void VKAPI_CALL cmd_blit_image(VkCommandBuffer cb, VkImage s, VkImageLayout sl, VkImage d, VkImageLayout dl, uint32_t n, const VkImageBlit *r, VkFilter f) {
    if (!t_producer)
        return real_vkCmdBlitImage(cb, s, sl, d, dl, n, r, f);
    struct P { VkCommandBuffer cb; VkImage s, d; VkImageLayout sl, dl; const VkImageBlit *r; uint32_t n; VkFilter f; };
    uint8_t *m = begin_record([](const uint8_t *b) { const P &p = *reinterpret_cast<const P *>(b); real_vkCmdBlitImage(p.cb, p.s, p.sl, p.d, p.dl, p.n, p.r, p.f); }, sizeof(P) + bytes<VkImageBlit>(n));
    Writer w{ m + sizeof(P) };
    new (m) P{ cb, s, d, sl, dl, w.copy(r, n), n, f };
    end_record();
}
VKAPI_ATTR void VKAPI_CALL cmd_copy_buffer_to_image(VkCommandBuffer cb, VkBuffer s, VkImage d, VkImageLayout l, uint32_t n, const VkBufferImageCopy *r) {
    if (!t_producer)
        return real_vkCmdCopyBufferToImage(cb, s, d, l, n, r);
    struct P { VkCommandBuffer cb; VkBuffer s; VkImage d; VkImageLayout l; uint32_t n; const VkBufferImageCopy *r; };
    uint8_t *m = begin_record([](const uint8_t *b) { const P &p = *reinterpret_cast<const P *>(b); real_vkCmdCopyBufferToImage(p.cb, p.s, p.d, p.l, p.n, p.r); }, sizeof(P) + bytes<VkBufferImageCopy>(n));
    Writer w{ m + sizeof(P) };
    new (m) P{ cb, s, d, l, n, w.copy(r, n) };
    end_record();
}
VKAPI_ATTR void VKAPI_CALL cmd_copy_image_to_buffer(VkCommandBuffer cb, VkImage s, VkImageLayout l, VkBuffer d, uint32_t n, const VkBufferImageCopy *r) {
    if (!t_producer)
        return real_vkCmdCopyImageToBuffer(cb, s, l, d, n, r);
    struct P { VkCommandBuffer cb; VkImage s; VkBuffer d; VkImageLayout l; uint32_t n; const VkBufferImageCopy *r; };
    uint8_t *m = begin_record([](const uint8_t *b) { const P &p = *reinterpret_cast<const P *>(b); real_vkCmdCopyImageToBuffer(p.cb, p.s, p.l, p.d, p.n, p.r); }, sizeof(P) + bytes<VkBufferImageCopy>(n));
    Writer w{ m + sizeof(P) };
    new (m) P{ cb, s, d, l, n, w.copy(r, n) };
    end_record();
}
VKAPI_ATTR void VKAPI_CALL cmd_update_buffer(VkCommandBuffer cb, VkBuffer d, VkDeviceSize off, VkDeviceSize size, const void *data) {
    if (!t_producer)
        return real_vkCmdUpdateBuffer(cb, d, off, size, data);
    struct P { VkCommandBuffer cb; VkBuffer d; VkDeviceSize off, size; const void *data; }; // Vulkan limits the size to 64 KB
    uint8_t *m = begin_record([](const uint8_t *b) { const P &p = *reinterpret_cast<const P *>(b); real_vkCmdUpdateBuffer(p.cb, p.d, p.off, p.size, p.data); }, sizeof(P) + bytes<uint8_t>(size));
    Writer w{ m + sizeof(P) };
    new (m) P{ cb, d, off, size, w.copy(static_cast<const uint8_t *>(data), size) };
    end_record();
}
VKAPI_ATTR void VKAPI_CALL cmd_clear_color_image(VkCommandBuffer cb, VkImage i, VkImageLayout l, const VkClearColorValue *c, uint32_t n, const VkImageSubresourceRange *r) {
    if (!t_producer)
        return real_vkCmdClearColorImage(cb, i, l, c, n, r);
    struct P { VkCommandBuffer cb; VkImage i; VkClearColorValue c; VkImageLayout l; uint32_t n; const VkImageSubresourceRange *r; };
    uint8_t *m = begin_record([](const uint8_t *b) { const P &p = *reinterpret_cast<const P *>(b); real_vkCmdClearColorImage(p.cb, p.i, p.l, &p.c, p.n, p.r); }, sizeof(P) + bytes<VkImageSubresourceRange>(n));
    Writer w{ m + sizeof(P) };
    new (m) P{ cb, i, *c, l, n, w.copy(r, n) };
    end_record();
}
VKAPI_ATTR void VKAPI_CALL cmd_clear_depth_stencil_image(VkCommandBuffer cb, VkImage i, VkImageLayout l, const VkClearDepthStencilValue *c, uint32_t n, const VkImageSubresourceRange *r) {
    if (!t_producer)
        return real_vkCmdClearDepthStencilImage(cb, i, l, c, n, r);
    struct P { VkCommandBuffer cb; VkImage i; VkClearDepthStencilValue c; VkImageLayout l; uint32_t n; const VkImageSubresourceRange *r; };
    uint8_t *m = begin_record([](const uint8_t *b) { const P &p = *reinterpret_cast<const P *>(b); real_vkCmdClearDepthStencilImage(p.cb, p.i, p.l, &p.c, p.n, p.r); }, sizeof(P) + bytes<VkImageSubresourceRange>(n));
    Writer w{ m + sizeof(P) };
    new (m) P{ cb, i, *c, l, n, w.copy(r, n) };
    end_record();
}
VKAPI_ATTR void VKAPI_CALL cmd_clear_attachments(VkCommandBuffer cb, uint32_t na, const VkClearAttachment *a, uint32_t nr, const VkClearRect *r) {
    if (!t_producer)
        return real_vkCmdClearAttachments(cb, na, a, nr, r);
    struct P { VkCommandBuffer cb; uint32_t na, nr; const VkClearAttachment *a; const VkClearRect *r; };
    uint8_t *m = begin_record([](const uint8_t *b) { const P &p = *reinterpret_cast<const P *>(b); real_vkCmdClearAttachments(p.cb, p.na, p.a, p.nr, p.r); },
        sizeof(P) + bytes<VkClearAttachment>(na) + bytes<VkClearRect>(nr));
    Writer w{ m + sizeof(P) };
    const VkClearAttachment *ac = w.copy(a, na);
    new (m) P{ cb, na, nr, ac, w.copy(r, nr) };
    end_record();
}
VKAPI_ATTR void VKAPI_CALL cmd_pipeline_barrier(VkCommandBuffer cb, VkPipelineStageFlags ss, VkPipelineStageFlags ds, VkDependencyFlags f, uint32_t nm, const VkMemoryBarrier *mb,
    uint32_t nb, const VkBufferMemoryBarrier *bb, uint32_t ni, const VkImageMemoryBarrier *ib) {
    if (!t_producer)
        return real_vkCmdPipelineBarrier(cb, ss, ds, f, nm, mb, nb, bb, ni, ib);
    bool chained = false;
    for (uint32_t i = 0; i < nm; ++i)
        chained |= mb[i].pNext != nullptr;
    for (uint32_t i = 0; i < nb; ++i)
        chained |= bb[i].pNext != nullptr;
    for (uint32_t i = 0; i < ni; ++i)
        chained |= ib[i].pNext != nullptr;
    VITOX_DIRECT_IF(chained, real_vkCmdPipelineBarrier(cb, ss, ds, f, nm, mb, nb, bb, ni, ib))
    struct P { VkCommandBuffer cb; VkPipelineStageFlags ss, ds; VkDependencyFlags f; uint32_t nm, nb, ni; const VkMemoryBarrier *mb; const VkBufferMemoryBarrier *bb; const VkImageMemoryBarrier *ib; };
    uint8_t *m = begin_record([](const uint8_t *b) {
        const P &p = *reinterpret_cast<const P *>(b);
        real_vkCmdPipelineBarrier(p.cb, p.ss, p.ds, p.f, p.nm, p.mb, p.nb, p.bb, p.ni, p.ib); },
        sizeof(P) + bytes<VkMemoryBarrier>(nm) + bytes<VkBufferMemoryBarrier>(nb) + bytes<VkImageMemoryBarrier>(ni));
    Writer w{ m + sizeof(P) };
    const VkMemoryBarrier *m2 = w.copy(mb, nm);
    const VkBufferMemoryBarrier *b2 = w.copy(bb, nb);
    new (m) P{ cb, ss, ds, f, nm, nb, ni, m2, b2, w.copy(ib, ni) };
    end_record();
}
VKAPI_ATTR void VKAPI_CALL cmd_push_constants(VkCommandBuffer cb, VkPipelineLayout l, VkShaderStageFlags st, uint32_t off, uint32_t size, const void *v) {
    if (!t_producer)
        return real_vkCmdPushConstants(cb, l, st, off, size, v);
    struct P { VkCommandBuffer cb; VkPipelineLayout l; VkShaderStageFlags st; uint32_t off, size; const void *v; };
    uint8_t *m = begin_record([](const uint8_t *b) { const P &p = *reinterpret_cast<const P *>(b); real_vkCmdPushConstants(p.cb, p.l, p.st, p.off, p.size, p.v); }, sizeof(P) + bytes<uint8_t>(size));
    Writer w{ m + sizeof(P) };
    new (m) P{ cb, l, st, off, size, w.copy(static_cast<const uint8_t *>(v), size) };
    end_record();
}
VKAPI_ATTR void VKAPI_CALL cmd_begin_render_pass(VkCommandBuffer cb, const VkRenderPassBeginInfo *bi, VkSubpassContents c) {
    if (!t_producer)
        return real_vkCmdBeginRenderPass(cb, bi, c);
    VITOX_DIRECT_IF(bi->pNext, real_vkCmdBeginRenderPass(cb, bi, c))
    struct P { VkCommandBuffer cb; VkSubpassContents c; VkRenderPassBeginInfo bi; };
    uint8_t *m = begin_record([](const uint8_t *b) { const P &p = *reinterpret_cast<const P *>(b); real_vkCmdBeginRenderPass(p.cb, &p.bi, p.c); }, sizeof(P) + bytes<VkClearValue>(bi->clearValueCount));
    Writer w{ m + sizeof(P) };
    P *p = new (m) P{ cb, c, *bi };
    p->bi.pClearValues = w.copy(bi->pClearValues, bi->clearValueCount);
    end_record();
}
VKAPI_ATTR VkResult VKAPI_CALL begin_command_buffer(VkCommandBuffer cb, const VkCommandBufferBeginInfo *bi) {
    if (!t_producer)
        return real_vkBeginCommandBuffer(cb, bi);
    VITOX_DIRECT_IF(bi->pNext || bi->pInheritanceInfo, real_vkBeginCommandBuffer(cb, bi))
    struct P { VkCommandBuffer cb; VkCommandBufferBeginInfo bi; };
    uint8_t *m = begin_record([](const uint8_t *b) { const P &p = *reinterpret_cast<const P *>(b); note_error("vkBeginCommandBuffer", real_vkBeginCommandBuffer(p.cb, &p.bi)); }, sizeof(P));
    new (m) P{ cb, *bi };
    end_record();
    return VK_SUCCESS;
}
VKAPI_ATTR void VKAPI_CALL update_descriptor_sets(VkDevice dev, uint32_t nw, const VkWriteDescriptorSet *w, uint32_t nc, const VkCopyDescriptorSet *c) {
    if (!t_producer)
        return real_vkUpdateDescriptorSets(dev, nw, w, nc, c);
    if (!nw && !nc)
        return;
    size_t extra = 0;
    bool direct = nc != 0;
    for (uint32_t i = 0; i < nw && !direct; ++i) {
        direct = w[i].pNext || !w[i].pImageInfo
            || (w[i].descriptorType != VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER && w[i].descriptorType != VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE
                && w[i].descriptorType != VK_DESCRIPTOR_TYPE_STORAGE_IMAGE && w[i].descriptorType != VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT);
        extra += bytes<VkDescriptorImageInfo>(w[i].descriptorCount);
    }
    VITOX_DIRECT_IF(direct || extra > kLargest, real_vkUpdateDescriptorSets(dev, nw, w, nc, c))
    struct P { VkDevice dev; uint32_t nw; const VkWriteDescriptorSet *w; };
    uint8_t *m = begin_record([](const uint8_t *b) { const P &p = *reinterpret_cast<const P *>(b); real_vkUpdateDescriptorSets(p.dev, p.nw, p.w, 0, nullptr); },
        sizeof(P) + bytes<VkWriteDescriptorSet>(nw) + extra);
    Writer wr{ m + sizeof(P) };
    auto *cw = const_cast<VkWriteDescriptorSet *>(wr.copy(w, nw));
    for (uint32_t i = 0; i < nw; ++i)
        cw[i].pImageInfo = wr.copy(w[i].pImageInfo, w[i].descriptorCount);
    new (m) P{ dev, nw, cw };
    end_record();
}

VkResult submit_locked(VkQueue q, uint32_t n, const VkSubmitInfo *s, VkFence f) {
    const std::lock_guard<std::mutex> lock(g_queue_m);
    return real_vkQueueSubmit(q, n, s, f);
}
VKAPI_ATTR VkResult VKAPI_CALL queue_submit(VkQueue q, uint32_t n, const VkSubmitInfo *s, VkFence f) {
    if (!t_producer)
        return submit_locked(q, n, s, f);
    size_t extra = bytes<VkSubmitInfo>(n);
    bool direct = false;
    for (uint32_t i = 0; i < n; ++i) {
        const auto *t = static_cast<const VkTimelineSemaphoreSubmitInfo *>(s[i].pNext);
        direct |= t && (t->sType != VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO || t->pNext);
        extra += bytes<VkCommandBuffer>(s[i].commandBufferCount) + bytes<VkSemaphore>(s[i].waitSemaphoreCount) + bytes<VkPipelineStageFlags>(s[i].waitSemaphoreCount)
            + bytes<VkSemaphore>(s[i].signalSemaphoreCount);
        if (t && !direct)
            extra += bytes<VkTimelineSemaphoreSubmitInfo>(1) + bytes<uint64_t>(t->waitSemaphoreValueCount) + bytes<uint64_t>(t->signalSemaphoreValueCount);
    }
    VITOX_DIRECT_IF(direct, submit_locked(q, n, s, f))
    struct P { VkQueue q; VkFence f; const VkSubmitInfo *s; uint32_t n; };
    uint8_t *m = begin_record([](const uint8_t *b) { const P &p = *reinterpret_cast<const P *>(b); note_error("vkQueueSubmit", submit_locked(p.q, p.n, p.s, p.f)); }, sizeof(P) + extra);
    Writer w{ m + sizeof(P) };
    auto *c = const_cast<VkSubmitInfo *>(w.copy(s, n));
    for (uint32_t i = 0; i < n; ++i) {
        c[i].pCommandBuffers = w.copy(s[i].pCommandBuffers, s[i].commandBufferCount);
        c[i].pWaitSemaphores = w.copy(s[i].pWaitSemaphores, s[i].waitSemaphoreCount);
        c[i].pWaitDstStageMask = w.copy(s[i].pWaitDstStageMask, s[i].waitSemaphoreCount);
        c[i].pSignalSemaphores = w.copy(s[i].pSignalSemaphores, s[i].signalSemaphoreCount);
        if (const auto *t = static_cast<const VkTimelineSemaphoreSubmitInfo *>(s[i].pNext)) {
            auto *tc = const_cast<VkTimelineSemaphoreSubmitInfo *>(w.copy(t, 1));
            tc->pWaitSemaphoreValues = w.copy(t->pWaitSemaphoreValues, t->waitSemaphoreValueCount);
            tc->pSignalSemaphoreValues = w.copy(t->pSignalSemaphoreValues, t->signalSemaphoreValueCount);
            c[i].pNext = tc;
        }
    }
    new (m) P{ q, f, c, n };
    publish(); // the GPU can start, and a wait for this fence can finish
    return VK_SUCCESS;
}

// ---- calls that need an answer ----
VKAPI_ATTR VkResult VKAPI_CALL queue_wait_idle(VkQueue q) {
    t_producer ? drain() : drain_published();
    const std::lock_guard<std::mutex> lock(g_queue_m);
    return real_vkQueueWaitIdle(q);
}
VKAPI_ATTR VkResult VKAPI_CALL device_wait_idle(VkDevice d) {
    t_producer ? drain() : drain_published();
    const std::lock_guard<std::mutex> lock(g_queue_m);
    return real_vkDeviceWaitIdle(d);
}
VKAPI_ATTR VkResult VKAPI_CALL wait_for_fences(VkDevice d, uint32_t n, const VkFence *f, VkBool32 all, uint64_t timeout) {
    if (t_producer)
        publish();
    return real_vkWaitForFences(d, n, f, all, timeout);
}
VKAPI_ATTR VkResult VKAPI_CALL get_fence_status(VkDevice d, VkFence f) {
    if (t_producer)
        publish();
    return real_vkGetFenceStatus(d, f);
}
VKAPI_ATTR VkResult VKAPI_CALL get_query_pool_results(VkDevice d, VkQueryPool p, uint32_t first, uint32_t n, size_t size, void *data, VkDeviceSize stride, VkQueryResultFlags flags) {
    if (t_producer)
        drain();
    return real_vkGetQueryPoolResults(d, p, first, n, size, data, stride, flags);
}
VKAPI_ATTR VkResult VKAPI_CALL allocate_command_buffers(VkDevice d, const VkCommandBufferAllocateInfo *i, VkCommandBuffer *c) {
    if (t_producer)
        drain();
    return real_vkAllocateCommandBuffers(d, i, c);
}
VKAPI_ATTR void VKAPI_CALL free_command_buffers(VkDevice d, VkCommandPool p, uint32_t n, const VkCommandBuffer *c) {
    if (t_producer)
        drain();
    real_vkFreeCommandBuffers(d, p, n, c);
}
VKAPI_ATTR void VKAPI_CALL destroy_command_pool(VkDevice d, VkCommandPool p, const VkAllocationCallbacks *a) {
    if (t_producer)
        drain();
    real_vkDestroyCommandPool(d, p, a);
}

} // namespace

extern "C" void vitox_cmd_thread_enable(bool on) { g_enabled = on; }

void vitox_cmd_thread_install(VkDevice device) {
    if (!g_enabled) {
        g_installed = false;
        return;
    }
    auto &d = VULKAN_HPP_DEFAULT_DISPATCHER;
    unsigned hooked = 0, missing = 0;
    // the driver's own entry point, whatever other hooks are in the dispatcher; only an unhooked member is replaced
    const auto hook = [&](auto &real, auto &member, auto fn, const char *name) {
        using Pfn = std::remove_reference_t<decltype(real)>;
        const Pfn p = reinterpret_cast<Pfn>(d.vkGetDeviceProcAddr(device, name));
        if (!p) {
            ++missing;
            return;
        }
        real = p;
        if (member == p) {
            member = fn;
            ++hooked;
        }
    };
#define VITOX_HOOK(name, fn) hook(real_##name, d.name, static_cast<PFN_##name>(fn), #name)
#define VITOX_PLAIN(name) hook(real_##name, d.name, static_cast<PFN_##name>(&Plain<real_##name, PFN_##name>::call), #name)
    VITOX_PLAIN(vkCmdBindPipeline);
    VITOX_HOOK(vkCmdSetViewport, &cmd_set_viewport);
    VITOX_HOOK(vkCmdSetScissor, &cmd_set_scissor);
    VITOX_PLAIN(vkCmdSetLineWidth);
    VITOX_PLAIN(vkCmdSetDepthBias);
    VITOX_PLAIN(vkCmdSetStencilCompareMask);
    VITOX_PLAIN(vkCmdSetStencilWriteMask);
    VITOX_PLAIN(vkCmdSetStencilReference);
    VITOX_HOOK(vkCmdBindDescriptorSets, &cmd_bind_descriptor_sets);
    VITOX_PLAIN(vkCmdBindIndexBuffer);
    VITOX_HOOK(vkCmdBindVertexBuffers, &cmd_bind_vertex_buffers);
    VITOX_PLAIN(vkCmdDraw);
    VITOX_PLAIN(vkCmdDrawIndexed);
    VITOX_PLAIN(vkCmdDispatch);
    VITOX_HOOK(vkCmdCopyBuffer, &cmd_copy_buffer);
    VITOX_HOOK(vkCmdCopyImage, &cmd_copy_image);
    VITOX_HOOK(vkCmdBlitImage, &cmd_blit_image);
    VITOX_HOOK(vkCmdCopyBufferToImage, &cmd_copy_buffer_to_image);
    VITOX_HOOK(vkCmdCopyImageToBuffer, &cmd_copy_image_to_buffer);
    VITOX_HOOK(vkCmdUpdateBuffer, &cmd_update_buffer);
    VITOX_PLAIN(vkCmdFillBuffer);
    VITOX_HOOK(vkCmdClearColorImage, &cmd_clear_color_image);
    VITOX_HOOK(vkCmdClearDepthStencilImage, &cmd_clear_depth_stencil_image);
    VITOX_HOOK(vkCmdClearAttachments, &cmd_clear_attachments);
    VITOX_HOOK(vkCmdPipelineBarrier, &cmd_pipeline_barrier);
    VITOX_PLAIN(vkCmdBeginQuery);
    VITOX_PLAIN(vkCmdEndQuery);
    VITOX_PLAIN(vkCmdResetQueryPool);
    VITOX_PLAIN(vkCmdCopyQueryPoolResults);
    VITOX_HOOK(vkCmdPushConstants, &cmd_push_constants);
    VITOX_HOOK(vkCmdBeginRenderPass, &cmd_begin_render_pass);
    VITOX_PLAIN(vkCmdNextSubpass);
    VITOX_PLAIN(vkCmdEndRenderPass);
    VITOX_HOOK(vkBeginCommandBuffer, &begin_command_buffer);
    VITOX_PLAIN(vkEndCommandBuffer);
    VITOX_PLAIN(vkResetCommandBuffer);
    VITOX_PLAIN(vkResetCommandPool);
    VITOX_HOOK(vkUpdateDescriptorSets, &update_descriptor_sets);
    VITOX_HOOK(vkQueueSubmit, &queue_submit);
    VITOX_HOOK(vkQueueWaitIdle, &queue_wait_idle);
    VITOX_HOOK(vkDeviceWaitIdle, &device_wait_idle);
    VITOX_HOOK(vkWaitForFences, &wait_for_fences);
    VITOX_HOOK(vkGetFenceStatus, &get_fence_status);
    VITOX_HOOK(vkAllocateCommandBuffers, &allocate_command_buffers);
    VITOX_HOOK(vkFreeCommandBuffers, &free_command_buffers);
    VITOX_HOOK(vkDestroyCommandPool, &destroy_command_pool);
    VITOX_HOOK(vkGetQueryPoolResults, &get_query_pool_results);
#undef VITOX_HOOK
#undef VITOX_PLAIN
    if (!g_ring) {
        g_ring = static_cast<uint8_t *>(_aligned_malloc(kRing, 64));
        std::thread(worker).detach();
    }
    if (hooked)
        LOG_INFO("Vitox command thread: {} Vulkan calls hooked, {} not offered by the driver", hooked, missing);
    g_installed = true;
}

void vitox_cmd_thread_claim() {
    if (t_producer || !g_installed || !g_enabled)
        return;
    if (vitox_texdiag_mode >= 60 && (vitox_texdiag_mode % 10 == 2 || vitox_texdiag_mode % 10 == 3)) // DIAGNOSTIC: 62/63/72/73 = without the worker (the mode is not known yet at install)
        return;
    // the worker is idle here: a previous session's render thread released it, or nothing was ever recorded
    drain_published();
    g_write = g_published = g_tail_seen = g_tail.load();
    t_producer = true;
    LOG_INFO("Vitox command thread: GPU commands of thread {} are recorded by a worker thread", GetCurrentThreadId());
}

extern "C" void vitox_cmd_thread_release() {
    if (!t_producer)
        return;
    drain();
    t_producer = false;
}

bool vitox_cmd_thread_active() { return t_producer; }

VkResult vitox_cmd_thread_submit(VkQueue queue, uint32_t count, const VkSubmitInfo *submits, VkFence fence) {
    return queue_submit(queue, count, submits, fence);
}
