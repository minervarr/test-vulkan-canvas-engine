// SPDX-License-Identifier: AGPL-3.0-or-later
// vk_canvas <-> vk_compute seam (ADR 0011). vk_compute is an OPTIONAL, independent
// library: vk_canvas never depends on it. This test is the proof that the two can
// share one device when a consumer wants that.
//
//   1. creates a headless Renderer (vk_canvas owns the VkInstance/VkDevice),
//   2. builds a vkc::ExternalDevice from vce::vk::deviceInterop(renderer),
//   3. vkc::import_device()s it and runs one trivial kernel (v = v * 2 + 1).
//
// Today step 3 is REFUSED, by design of the Renderer: it creates a Vulkan 1.1
// instance and a device without timeline semaphores and with one queue, and
// vk_compute requires timeline semaphores. The test asserts exactly that verdict
// (Code::Unsupported, mentioning timeline semaphores), then runs the same kernel
// on vk_compute's own second device, which is the documented fallback. If a
// future Renderer enables timeline semaphores the import succeeds and the kernel
// runs on the shared device; both outcomes pass.
//
// Exit 77: built without vk_compute (no VKC_DIR), no headless surface, no
// shaders or no GPU. Needs -DVKC_DIR=<vk_compute checkout>.
#undef NDEBUG
#include <cstdio>

#if !defined(VKC_AVAILABLE)
int main() {
    std::fprintf(stderr, "vkc_interop_test: built without vk_compute (set -DVKC_DIR)\n");
    return 77;
}
#else

#include <cassert>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "asset_io.hh"
#include "headless.hh"
#include "renderer.hh"
#include "renderer_vk.hh"

#include "vkc/context.hh"
#include "vkc/device.hh"
#include "vkc/kernel.hh"
#include "vkc/memory.hh"

namespace {

// GLSL, compiled once with `glslc --target-env=vulkan1.1 -O` (Vulkan 1.1 SPIR-V 1.3):
//   #version 450
//   layout(local_size_x = 64) in;
//   layout(set = 0, binding = 0) buffer B { uint v[]; };
//   void main() { uint i = gl_GlobalInvocationID.x; v[i] = v[i] * 2u + 1u; }
const std::uint32_t kKernel[] = {
    0x07230203, 0x00010300, 0x000d000b, 0x00000022, 0x00000000, 0x00020011,
    0x00000001, 0x0006000b, 0x00000001, 0x4c534c47, 0x6474732e, 0x3035342e,
    0x00000000, 0x0003000e, 0x00000000, 0x00000001, 0x0006000f, 0x00000005,
    0x00000004, 0x6e69616d, 0x00000000, 0x0000000b, 0x00060010, 0x00000004,
    0x00000011, 0x00000040, 0x00000001, 0x00000001, 0x00040047, 0x0000000b,
    0x0000000b, 0x0000001c, 0x00040047, 0x00000010, 0x00000006, 0x00000004,
    0x00030047, 0x00000011, 0x00000002, 0x00050048, 0x00000011, 0x00000000,
    0x00000023, 0x00000000, 0x00040047, 0x00000013, 0x00000021, 0x00000000,
    0x00040047, 0x00000013, 0x00000022, 0x00000000, 0x00040047, 0x00000021,
    0x0000000b, 0x00000019, 0x00020013, 0x00000002, 0x00030021, 0x00000003,
    0x00000002, 0x00040015, 0x00000006, 0x00000020, 0x00000000, 0x00040017,
    0x00000009, 0x00000006, 0x00000003, 0x00040020, 0x0000000a, 0x00000001,
    0x00000009, 0x0004003b, 0x0000000a, 0x0000000b, 0x00000001, 0x0004002b,
    0x00000006, 0x0000000c, 0x00000000, 0x00040020, 0x0000000d, 0x00000001,
    0x00000006, 0x0003001d, 0x00000010, 0x00000006, 0x0003001e, 0x00000011,
    0x00000010, 0x00040020, 0x00000012, 0x0000000c, 0x00000011, 0x0004003b,
    0x00000012, 0x00000013, 0x0000000c, 0x00040015, 0x00000014, 0x00000020,
    0x00000001, 0x0004002b, 0x00000014, 0x00000015, 0x00000000, 0x00040020,
    0x00000018, 0x0000000c, 0x00000006, 0x0004002b, 0x00000006, 0x0000001b,
    0x00000002, 0x0004002b, 0x00000006, 0x0000001d, 0x00000001, 0x0004002b,
    0x00000006, 0x00000020, 0x00000040, 0x0006002c, 0x00000009, 0x00000021,
    0x00000020, 0x0000001d, 0x0000001d, 0x00050036, 0x00000002, 0x00000004,
    0x00000000, 0x00000003, 0x000200f8, 0x00000005, 0x00050041, 0x0000000d,
    0x0000000e, 0x0000000b, 0x0000000c, 0x0004003d, 0x00000006, 0x0000000f,
    0x0000000e, 0x00060041, 0x00000018, 0x00000019, 0x00000013, 0x00000015,
    0x0000000f, 0x0004003d, 0x00000006, 0x0000001a, 0x00000019, 0x00050084,
    0x00000006, 0x0000001c, 0x0000001a, 0x0000001b, 0x00050080, 0x00000006,
    0x0000001e, 0x0000001c, 0x0000001d, 0x0003003e, 0x00000019, 0x0000001e,
    0x000100fd, 0x00010038
};

struct RootReader : AssetReader {
    std::string root;
    bool read(const char* path, std::vector<uint8_t>& out) override {
        std::string full = path;
        if (path[0] != '/') full = root + path;
        FILE* f = std::fopen(full.c_str(), "rb");
        if (!f) return false;
        std::fseek(f, 0, SEEK_END);
        long n = std::ftell(f);
        if (n < 0) { std::fclose(f); return false; }
        std::fseek(f, 0, SEEK_SET);
        out.resize(static_cast<size_t>(n));
        size_t got = std::fread(out.data(), 1, out.size(), f);
        std::fclose(f);
        return got == out.size() && !out.empty();
    }
};

bool shaders_present(RootReader& assets) {
    const char* required[] = {
        "shaders/composite_vert.spv", "shaders/composite_frag.spv",
        "shaders/tiling.spv", "shaders/coverage.spv",
        "shaders/overlay_vert.spv", "shaders/overlay_frag.spv",
        "shaders/image_vert.spv", "shaders/image_frag.spv",
        "shaders/shape_vert.spv", "shaders/shape_frag.spv",
    };
    std::vector<uint8_t> bytes;
    for (const char* path : required)
        if (!assets.read(path, bytes)) return false;
    return true;
}

// v = v * 2 + 1 on 256 integers; true when every result is right.
bool run_kernel(vkc::Device& dev) {
    vkc::KernelSet set;
    set.name = "interop_double_plus_one";
    vkc::KernelVariant v;
    v.name = "plain";
    v.code = {kKernel, sizeof(kKernel) / sizeof(kKernel[0])};
    v.storage_buffers = 1;
    v.local_size[0] = 64;
    set.variants.push_back(v);
    auto kernel = dev.create_kernel(set);
    if (!kernel.ok()) { std::fprintf(stderr, "create_kernel: %s\n", kernel.status().message.c_str()); return false; }
    const std::size_t n = 256;
    std::vector<std::uint32_t> in(n), out(n, 0);
    for (std::size_t i = 0; i < n; ++i) in[i] = static_cast<std::uint32_t>(i * 3);
    vkc::BufferDesc bd;
    bd.size = n * 4;
    auto buf = dev.create_buffer(bd);
    if (!buf.ok()) return false;
    if (!dev.upload(*buf.value(), in.data(), n * 4).ok()) return false;
    if (!dev.run(*kernel.value(), {static_cast<std::uint32_t>(n / 64), 1, 1}, {buf.value().get()}).ok()) return false;
    if (!dev.download(*buf.value(), out.data(), n * 4).ok()) return false;
    for (std::size_t i = 0; i < n; ++i)
        if (out[i] != in[i] * 2u + 1u) return false;
    return true;
}

}  // namespace

int main() {
    if (!headless_surface_supported()) {
        std::fprintf(stderr, "vkc_interop_test: no headless surface\n");
        return 77;
    }
    RootReader assets;
    assets.root = VKC_INTEROP_ASSET_ROOT;
    if (!shaders_present(assets)) {
        std::fprintf(stderr, "vkc_interop_test: shaders missing under %s\n", assets.root.c_str());
        return 77;
    }

    try {
        HeadlessSurfaceProvider surface(64, 64);
        Renderer renderer(surface, assets, 3);
        const vce::vk::DeviceInterop info = vce::vk::deviceInterop(renderer);
        assert(info.device && info.instance && info.physicalDevice && info.getInstanceProcAddr);
        assert(info.queueFamily == renderer.queueFamily());

        vkc::ExternalDevice ext;
        ext.get_instance_proc_addr = reinterpret_cast<void*>(info.getInstanceProcAddr);
        ext.instance        = info.instance;
        ext.physical_device = info.physicalDevice;
        ext.device          = info.device;
        ext.queue_family    = info.queueFamily;
        ext.queue_index     = info.queueIndex;
        ext.timeline_semaphore    = info.enabled.timelineSemaphore;
        ext.fp64                  = info.enabled.shaderFloat64;
        ext.int64                 = info.enabled.shaderInt64;
        ext.int16                 = info.enabled.shaderInt16;
        ext.int8                  = info.enabled.shaderInt8;
        ext.storage_16bit         = info.enabled.storage16bit;
        ext.storage_8bit          = info.enabled.storage8bit;
        ext.buffer_device_address = info.enabled.bufferDeviceAddress;
        ext.memory_budget         = info.enabled.memoryBudget;
        ext.cache_dir = "-";  // no on-disk pipeline cache for a test

        std::vector<vkc::Advisory> adv;
        auto imported = vkc::import_device(ext, &adv);
        if (imported.ok()) {
            std::printf("import accepted (%s, family %u, queue %u of %u): one device\n",
                        renderer.deviceName().c_str(), ext.queue_family, ext.queue_index, info.queueCount);
            if (!run_kernel(*imported.value())) { std::fprintf(stderr, "kernel on the shared device failed\n"); return 1; }
            std::puts("kernel on the shared device: ok");
            return 0;
        }
        // The documented verdict: refused, because the Renderer's device has no timeline semaphores.
        std::printf("import refused (%s): %s\n", renderer.deviceName().c_str(), imported.status().message.c_str());
        assert(imported.status().code == vkc::Code::Unsupported);
        assert(imported.status().message.find("timeline") != std::string::npos);
        assert(!info.enabled.timelineSemaphore && info.queueCount == 1 && info.instanceApiVersion == VK_API_VERSION_1_1);

        // Fallback (ADR 0011): vk_compute opens its own device; the two never share handles.
        auto ctx = vkc::Context::create();
        if (!ctx.ok()) { std::fprintf(stderr, "vkc_interop_test: no vk_compute context\n"); return 77; }
        vkc::DeviceRequirements req;
        req.cache_dir = "-";
        auto own = ctx.value()->create_device(req);
        if (!own.ok()) { std::fprintf(stderr, "vkc_interop_test: no compute device: %s\n", own.status().message.c_str()); return 77; }
        if (!run_kernel(*own.value())) { std::fprintf(stderr, "kernel on the second device failed\n"); return 1; }
        std::printf("kernel on vk_compute's own device (%s): ok (two devices)\n", own.value()->capabilities().name.c_str());
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "vkc_interop_test: renderer unavailable: %s\n", e.what());
        return 77;
    }
}

#endif  // VKC_AVAILABLE
