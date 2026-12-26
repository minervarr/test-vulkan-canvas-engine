// SPDX-License-Identifier: AGPL-3.0-only
// gpu_resample_test -- resampleRGBA (first_party/img_decode_kit/core/img_decode.cc) on the GPU against the CPU, byte for byte, on every
// Vulkan device. The CPU function is the real one (the .cc is included, so its private buildKernel gives the taps and float weights
// to the shader). Cases: downscale, upscale, odd sizes, 1-pixel dimensions, hard edges (negative lobes clip), random and flat images.
// --bench: total time including upload of the image and download of the result. Skips (77) without Vulkan or the shader.
#define IMG_DECODE_HAVE_TURBOJPEG 0
#undef NDEBUG
#include "img_decode.cc"
#include <cassert>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <random>
#include <string>
#include "vkc/context.hh"

static std::vector<uint32_t> g_words;
using Clock = std::chrono::steady_clock;
static double msd(Clock::time_point a) { return std::chrono::duration<double, std::milli>(Clock::now() - a).count(); }

int main(int argc, char** argv) {
    std::string spv = RESAMPLE_SPV; bool bench = false;
    for (int i = 1; i < argc; ++i) { std::string a = argv[i]; if (a == "--bench") bench = true; else if (a == "--spv" && i + 1 < argc) spv = argv[++i]; }
    std::ifstream f(spv, std::ios::binary | std::ios::ate);
    if (!f) { std::printf("SKIPPED: %s not built\n", spv.c_str()); return 77; }
    const size_t sz = f.tellg(); f.seekg(0); g_words.assign(sz / 4, 0); f.read(reinterpret_cast<char*>(g_words.data()), sz);
    auto ctx = vkc::Context::create(); if (!ctx.ok()) { std::printf("SKIPPED: no Vulkan\n"); return 77; }
    int ran = 0; long compared = 0;
    for (const vkc::Capabilities& cap : ctx.value()->enumerate()) {
        vkc::DeviceRequirements req; req.force_index = (int)cap.index; req.cache_dir = "-";
        auto dr = ctx.value()->create_device(req); if (!dr.ok()) continue; vkc::Device& dev = *dr.value(); ++ran;
        vkc::Spirv code; code.words = g_words.data(); code.count = g_words.size();
        vkc::KernelSet ks{"resample", {}}; vkc::KernelVariant v; v.name = "r"; v.code = code; v.push_constant_bytes = 20; v.storage_buffers = 5; v.local_size[0] = 16; v.local_size[1] = 16; ks.variants.push_back(v);
        auto kr = dev.create_kernel(ks); assert(kr.ok());
        auto mk = [&](size_t bytes) { vkc::BufferDesc d; d.size = std::max<size_t>(bytes, 16); d.memory = vkc::MemoryKind::DeviceLocal; d.usage = vkc::kStorage | vkc::kTransferSrc | vkc::kTransferDst; return std::move(dev.create_buffer(d).value()); };
        auto gpu = [&](const std::vector<uint8_t>& img, int sw, int sh, int dw, int dh) {
            std::vector<Taps> tx, ty; std::vector<float> wx, wy; buildKernel(sw, dw, tx, wx); buildKernel(sh, dh, ty, wy);
            std::vector<int> tp; for (auto& t : tx) { tp.push_back(t.first); tp.push_back(t.n); tp.push_back((int)t.index); }
            for (auto& t : ty) { tp.push_back(t.first); tp.push_back(t.n); tp.push_back((int)(t.index + wx.size())); }
            std::vector<float> w = wx; w.insert(w.end(), wy.begin(), wy.end());
            auto bs = mk(img.size()), bt = mk((size_t)dw * sh * 16), bd = mk((size_t)dw * dh * 4), bk = mk(tp.size() * 4), bw = mk(w.size() * 4);
            dev.upload(*bk, tp.data(), tp.size() * 4); dev.upload(*bw, w.data(), w.size() * 4);
            auto t0 = Clock::now();
            dev.upload(*bs, img.data(), img.size());
            for (int mode = 0; mode < 2; ++mode) {
                const int push[5] = {sw, sh, dw, dh, mode};
                const uint32_t gx = (dw + 15) / 16, gy = ((mode == 0 ? sh : dh) + 15) / 16;
                assert(dev.run(*kr.value(), {gx, gy, 1}, {bs.get(), bt.get(), bd.get(), bk.get(), bw.get()}, push, 20).ok());
            }
            std::vector<uint8_t> out((size_t)dw * dh * 4); dev.download(*bd, out.data(), out.size());
            return std::make_pair(out, msd(t0));
        };
        std::mt19937 rng(5);
        auto mkimg = [&](int w, int h, int kind) { std::vector<uint8_t> v((size_t)w * h * 4); for (size_t i = 0; i < v.size(); ++i) { uint32_t r = rng();
            v[i] = kind == 0 ? (uint8_t)r : kind == 1 ? 128 : (((i / 4 % w) / 7 + (i / 4 / w) / 5) & 1 ? 255 : 0); } return v; };
        struct C { int sw, sh, dw, dh; };
        for (C c : {C{64, 48, 32, 24}, C{100, 77, 31, 13}, C{17, 9, 100, 61}, C{1, 1, 5, 5}, C{1, 40, 1, 7}, C{300, 200, 299, 199}, C{257, 129, 64, 64}, C{640, 480, 160, 120}})
            for (int kind = 0; kind < 3; ++kind) {
                auto img = mkimg(c.sw, c.sh, kind); std::vector<uint8_t> ref((size_t)c.dw * c.dh * 4); resampleRGBA(img.data(), c.sw, c.sh, ref.data(), c.dw, c.dh);
                auto g = gpu(img, c.sw, c.sh, c.dw, c.dh);
                if (g.first != ref) { size_t bad = 0, first = 0; for (size_t i = 0; i < ref.size(); ++i) if (g.first[i] != ref[i]) { if (!bad++) first = i; }
                    std::printf("  MISMATCH %dx%d->%dx%d kind %d: %zu bytes differ (first at %zu: cpu %d gpu %d)\n", c.sw, c.sh, c.dw, c.dh, kind, bad, first, ref[first], g.first[first]); return 1; }
                compared += (long)ref.size();
            }
        std::printf("  %s: ok\n", cap.name.c_str());
        if (bench) for (C c : {C{640, 480, 320, 240}, C{1920, 1080, 960, 540}, C{4000, 3000, 1280, 960}}) {
            auto img = mkimg(c.sw, c.sh, 0); std::vector<uint8_t> ref((size_t)c.dw * c.dh * 4); double tc = 1e30, tg = 1e30;
            for (int r = 0; r < 3; ++r) { auto t0 = Clock::now(); resampleRGBA(img.data(), c.sw, c.sh, ref.data(), c.dw, c.dh); tc = std::min(tc, msd(t0)); }
            for (int r = 0; r < 3; ++r) { auto g = gpu(img, c.sw, c.sh, c.dw, c.dh); tg = std::min(tg, g.second); }
            std::printf("  bench %s %dx%d -> %dx%d: CPU (all cores) %8.2f ms  GPU (upload+2 passes+download) %8.2f ms\n", cap.name.c_str(), c.sw, c.sh, c.dw, c.dh, tc, tg);
        }
    }
    if (!ran) { std::printf("SKIPPED: no Vulkan device\n"); return 77; }
    std::printf("gpu_resample_test: ok on %d device(s), %ld output bytes identical to resampleRGBA\n", ran, compared); return 0;
}
