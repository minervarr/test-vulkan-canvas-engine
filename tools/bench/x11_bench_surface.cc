// SPDX-License-Identifier: AGPL-3.0-or-later
#define VK_USE_PLATFORM_XLIB_KHR 1
#include "x11_bench_surface.hh"
#include <X11/Xlib.h>
#include <vulkan/vulkan.h>

namespace {
class X11BenchSurface : public SurfaceProvider {
public:
    X11BenchSurface(uint32_t w, uint32_t h) : extent_{w, h} {
        dpy_ = XOpenDisplay(nullptr);
        if (dpy_) { win_ = XCreateSimpleWindow(dpy_, DefaultRootWindow(dpy_), 0, 0, w, h, 0, 0, 0); XSync(dpy_, False); }
    }
    ~X11BenchSurface() override { if (dpy_) { XDestroyWindow(dpy_, win_); XCloseDisplay(dpy_); } }
    bool ok() const { return dpy_ != nullptr; }
    std::vector<const char*> instance_extensions() const override { return {"VK_KHR_surface", "VK_KHR_xlib_surface"}; }
    VceSurface create(VceInstance instance) override {
        const VkInstance inst = static_cast<VkInstance>(instance);
        auto fn = reinterpret_cast<PFN_vkCreateXlibSurfaceKHR>(vkGetInstanceProcAddr(inst, "vkCreateXlibSurfaceKHR"));
        if (!fn) return 0;
        VkXlibSurfaceCreateInfoKHR ci{};
        ci.sType = VK_STRUCTURE_TYPE_XLIB_SURFACE_CREATE_INFO_KHR;
        ci.dpy = dpy_; ci.window = win_;
        VkSurfaceKHR sf = VK_NULL_HANDLE;
        return fn(inst, &ci, nullptr, &sf) == VK_SUCCESS ? static_cast<VceSurface>(reinterpret_cast<uint64_t>(sf)) : 0;
    }
    SurfaceExtent extent() const override { return extent_; }
private:
    SurfaceExtent extent_;
    Display* dpy_ = nullptr;
    Window win_ = 0;
};
}  // namespace

std::unique_ptr<SurfaceProvider> makeX11BenchSurface(uint32_t w, uint32_t h) {
    auto s = std::make_unique<X11BenchSurface>(w, h);
    if (!s->ok()) return nullptr;
    return s;
}
