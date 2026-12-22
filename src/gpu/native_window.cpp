// MCLA GPU renderer -- native window handle. See native_window.h.
//
// Design followed: reblue platform/native_window.cpp (BSD-3-Clause).

#include "native_window.h"

#include <rex/logging.h>
#include <rex/ui/window.h>

#if !defined(_WIN32) && (defined(PLUME_SDL_VULKAN_ENABLED) || defined(__ANDROID__) || defined(__APPLE__))
#include <SDL3/SDL_video.h>
#endif
#if defined(__APPLE__) && !defined(PLUME_SDL_VULKAN_ENABLED)
#include <SDL3/SDL_metal.h>

#include <rex/cvar.h>

REXCVAR_DEFINE_DOUBLE(mcla_gpu_macos_output_scale, 0.0, "MCLA/GPU",
                      "macOS: the swap chain's size as a multiple of the window's size in points (0 = the "
                      "window's own: 2 with macos_retina, else 1). 1.5 on a 1440x900 Air gives 2160x1350, "
                      "which macOS scales to the panel. Read at start.")
    .range(0.0, 3.0)
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);
#endif

#if defined(__ANDROID__)
#include <android/native_window.h>

#include <algorithm>

#include <rex/cvar.h>

REXCVAR_DEFINE_INT32(mcla_gpu_present_height, 0, "MCLA/GPU",
                     "Android: lines of the swap chain (0 = the display's own). The display hardware scales the "
                     "picture to the screen, so 720 presents the 720-line game image 1:1 instead of stretching it "
                     "to the full panel on the GPU every frame. The width follows the display's shape. Read at "
                     "start.")
    .range(0, 4320)
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);
#endif

namespace mcla::gpu {

#if defined(_WIN32)

bool GetRenderWindow(rex::ui::Window* window, plume::RenderWindow& out) {
  out = window ? static_cast<plume::RenderWindow>(window->GetNativeWindowHandle()) : nullptr;
  if (!out) {
    REXLOG_ERROR("[gpu] the window has no native HWND yet");
    return false;
  }
  return true;
}

#elif defined(PLUME_SDL_VULKAN_ENABLED)

bool GetRenderWindow(rex::ui::Window*, plume::RenderWindow& out) {
  int count = 0;
  SDL_Window** windows = SDL_GetWindows(&count);
  out = (windows && count > 0) ? windows[0] : nullptr;
  SDL_free(windows);
  if (!out) {
    REXLOG_ERROR("[gpu] no SDL window exists for the Vulkan surface");
    return false;
  }
  return true;
}

#elif defined(__ANDROID__)

// android: plume's Vulkan backend takes the ANativeWindow itself (its SDL integration is Linux only); SDL3 exposes
// the activity's window as a property of the one SDL window, as the SDK's window_sdl.cpp reads it.
bool GetRenderWindow(rex::ui::Window*, plume::RenderWindow& out) {
  int count = 0;
  SDL_Window** windows = SDL_GetWindows(&count);
  SDL_Window* window = (windows && count > 0) ? windows[0] : nullptr;
  SDL_free(windows);
  out = window ? static_cast<plume::RenderWindow>(SDL_GetPointerProperty(
                     SDL_GetWindowProperties(window), SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER, nullptr))
               : nullptr;
  if (!out) {
    REXLOG_ERROR("[gpu] no ANativeWindow behind the SDL window for the Vulkan surface");
    return false;
  }
  // android: a smaller buffer size for the window: plume sizes the swap chain from ANativeWindow_getWidth/Height,
  // and SurfaceFlinger scales the buffers to the panel (free on the GPU, which is thermally capped on phones).
  const int32_t lines = REXCVAR_GET(mcla_gpu_present_height);
  auto* native = static_cast<ANativeWindow*>(out);
  const int32_t full_w = ANativeWindow_getWidth(native);
  const int32_t full_h = ANativeWindow_getHeight(native);
  const int32_t short_side = std::min(full_w, full_h);
  if (lines > 0 && full_w > 0 && full_h > 0 && lines < short_side) {
    // The short side becomes `lines` (landscape: the height); the long side keeps the panel's shape, even.
    const int32_t long_side = (int32_t((int64_t(std::max(full_w, full_h)) * lines) / short_side) + 1) & ~1;
    const int32_t w = full_w >= full_h ? long_side : lines;
    const int32_t h = full_w >= full_h ? lines : long_side;
    if (ANativeWindow_setBuffersGeometry(native, w, h, 0) == 0) {
      REXLOG_INFO("[gpu] present size {}x{} (display {}x{}, scaled by the display hardware; "
                  "mcla_gpu_present_height)", w, h, full_w, full_h);
    } else {
      REXLOG_WARN("[gpu] could not set the present size {}x{}: the display's {}x{} stays", w, h, full_w, full_h);
    }
  }
  return true;
}

#elif defined(__APPLE__)

}  // namespace mcla::gpu

// macos: plume sizes the swap chain from the NSWindow times this scale (plume_apple.mm, weak hook). The SDK opens
// the window without Retina unless macos_retina is set, so the drawable is the window's size in points and the
// window server scales it to the panel; SDL's pixel density says which of the two the window has.
extern "C" double plume_apple_scale_factor() {
  if (const double scale = REXCVAR_GET(mcla_gpu_macos_output_scale); scale > 0.0) {
    return scale;
  }
  int count = 0;
  SDL_Window** windows = SDL_GetWindows(&count);
  SDL_Window* window = (windows && count > 0) ? windows[0] : nullptr;
  SDL_free(windows);
  return window ? double(SDL_GetWindowPixelDensity(window)) : 0.0;
}

namespace mcla::gpu {

// macos: plume's Vulkan backend (MoltenVK) takes the NSWindow (for its size) and a CAMetalLayer to make the
// VK_EXT_metal_surface from; SDL3 makes the Metal view and layer on the SDL window.
bool GetRenderWindow(rex::ui::Window*, plume::RenderWindow& out) {
  int count = 0;
  SDL_Window** windows = SDL_GetWindows(&count);
  SDL_Window* window = (windows && count > 0) ? windows[0] : nullptr;
  SDL_free(windows);
  if (!window) {
    REXLOG_ERROR("[gpu] no SDL window exists for the Metal surface");
    return false;
  }
  out.window = SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_COCOA_WINDOW_POINTER,
                                      nullptr);
  static SDL_MetalView view = nullptr;
  if (!view) view = SDL_Metal_CreateView(window);
  out.view = view ? SDL_Metal_GetLayer(view) : nullptr;
  if (!out.window || !out.view) {
    REXLOG_ERROR("[gpu] no NSWindow / CAMetalLayer behind the SDL window: {}", SDL_GetError());
    return false;
  }
  return true;
}

#else

bool GetRenderWindow(rex::ui::Window*, plume::RenderWindow&) {
  REXLOG_ERROR("[gpu] native window handles are not wired for this platform");
  return false;
}

#endif

}  // namespace mcla::gpu
