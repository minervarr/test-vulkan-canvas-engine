// SPDX-License-Identifier: AGPL-3.0-or-later
// Does not include canvas.hh: its `struct Font` clashes with Xlib's `Font` typedef.
#include "x11_probe_surface.hh"

#ifdef VCE_HAVE_X11
#include <X11/Xlib.h>
#include <vulkan/vulkan.h>

#include <stdexcept>

struct X11ProbeSurface::Impl {
    Display* dpy = nullptr;
    Window win = 0;
};

X11ProbeSurface::X11ProbeSurface(uint32_t w, uint32_t h) : extent_{w, h}, impl_(new Impl) {
    impl_->dpy = XOpenDisplay(nullptr);
    if (!impl_->dpy) throw std::runtime_error("no X11 display");
    impl_->win = XCreateSimpleWindow(impl_->dpy, DefaultRootWindow(impl_->dpy), 0, 0, w, h, 0, 0, 0);
    XSync(impl_->dpy, False);
}
X11ProbeSurface::~X11ProbeSurface() {
    if (impl_->dpy) {
        XDestroyWindow(impl_->dpy, impl_->win);
        XCloseDisplay(impl_->dpy);
    }
}
std::vector<const char*> X11ProbeSurface::instance_extensions() const { return {"VK_KHR_surface", "VK_KHR_xlib_surface"}; }
VceSurface X11ProbeSurface::create(VceInstance inst) {
    VkInstance instance = static_cast<VkInstance>(inst);
    auto fn = reinterpret_cast<PFN_vkCreateXlibSurfaceKHR>(vkGetInstanceProcAddr(instance, "vkCreateXlibSurfaceKHR"));
    if (!fn) return 0;
    VkXlibSurfaceCreateInfoKHR ci{};
    ci.sType = VK_STRUCTURE_TYPE_XLIB_SURFACE_CREATE_INFO_KHR;
    ci.dpy = impl_->dpy;
    ci.window = impl_->win;
    VkSurfaceKHR s = VK_NULL_HANDLE;
    if (fn(instance, &ci, nullptr, &s) != VK_SUCCESS) return 0;
#if VK_USE_64_BIT_PTR_DEFINES
    return reinterpret_cast<VceSurface>(s);
#else
    return static_cast<VceSurface>(s);
#endif
}
bool x11_probe_available() { Display* d = XOpenDisplay(nullptr); if (d) XCloseDisplay(d); return d != nullptr; }
#else
#include <stdexcept>
struct X11ProbeSurface::Impl {};
X11ProbeSurface::X11ProbeSurface(uint32_t w, uint32_t h) : extent_{w, h} { throw std::runtime_error("built without X11"); }
X11ProbeSurface::~X11ProbeSurface() = default;
std::vector<const char*> X11ProbeSurface::instance_extensions() const { return {}; }
VceSurface X11ProbeSurface::create(VceInstance) { return 0; }
bool x11_probe_available() { return false; }
#endif
