// SPDX-License-Identifier: AGPL-3.0-or-later
// canvas_bench --x11: an unmapped X11 window as the Vulkan surface, for drivers
// without VK_EXT_headless_surface (the NVIDIA proprietary one). Own TU because
// <X11/Xlib.h> collides with the engine's `Font` type.
#pragma once
#include "platform.hh"
#include <cstdint>
#include <memory>

// nullptr when there is no X11 display.
std::unique_ptr<SurfaceProvider> makeX11BenchSurface(uint32_t w, uint32_t h);
