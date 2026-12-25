// SPDX-License-Identifier: AGPL-3.0-or-later
// Test-only SurfaceProvider for GPUs whose Vulkan driver has no VK_EXT_headless_surface (the NVIDIA
// proprietary driver): an UNMAPPED X11 window, never shown, only a swapchain behind it.
#pragma once
#include <cstdint>
#include <memory>
#include <vector>

#include "platform.hh"

class X11ProbeSurface : public SurfaceProvider {
 public:
    X11ProbeSurface(uint32_t w, uint32_t h);
    ~X11ProbeSurface() override;
    std::vector<const char*> instance_extensions() const override;
    VceSurface create(VceInstance instance) override;
    SurfaceExtent extent() const override { return extent_; }
 private:
    struct Impl;
    SurfaceExtent extent_;
    std::unique_ptr<Impl> impl_;
};
// True when this build has X11 and a display can be opened.
bool x11_probe_available();
