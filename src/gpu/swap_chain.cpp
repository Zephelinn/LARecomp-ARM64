// MCLA GPU renderer -- the swap chain. See swap_chain.h.

#include "swap_chain.h"

#include <format>

#include <rex/logging.h>

#include "backend.h"
#include "device.h"
#include "frame.h"
#include "thread_load.h"

namespace mcla::gpu {

SwapChain::~SwapChain() {
  Shutdown();
}

bool SwapChain::Initialize(Device& device, plume::RenderWindow window, const Options& options) {
  if (swap_chain_) {
    return true;
  }
  device_ = &device;
  present_wait_ = options.present_wait && device.capabilities().presentWait;
  if (options.present_wait && !present_wait_) {
    REXLOG_WARN("[gpu] present wait requested but {} does not support it; vsync paces presents",
                device.backend_info());
  }
#if defined(__ANDROID__)
  // android: frame generation holds three back buffers at once -- the last frame's real one,
  // still waiting in the presenter, and this frame's two (framegen.h). An acquire past
  // (image count - the surface's minimum) fails, so the chain needs that many more than the
  // compositor's own.
  constexpr uint32_t kBufferCount = 8;
#else
  constexpr uint32_t kBufferCount = kFramesInFlight + 1;
#endif
  const plume::RenderSwapChainDesc desc(window, kFormat, kBufferCount, present_wait_,
                                        kFramesInFlight);
  swap_chain_ = device.present_queue()->createSwapChain(desc);  // android: device.h
  if (!swap_chain_) {
    REXLOG_ERROR("[gpu] Plume could not create the swap chain");
    device_ = nullptr;
    return false;
  }
  swap_chain_->setVsyncEnabled(options.vsync);
  if (SwapChainNeedsInitialResize()) {
    swap_chain_->resize();
  }
  if (swap_chain_->isEmpty()) {
    // A window with no client area yet still gets a chain; the first present
    // rebuilds it. Anything else empty here is a failure.
    if (swap_chain_->getWidth() != 0 && swap_chain_->getHeight() != 0) {
      REXLOG_ERROR("[gpu] the swap chain came back empty");
      swap_chain_.reset();
      device_ = nullptr;
      return false;
    }
    REXLOG_WARN("[gpu] window has no area yet; the swap chain is built at the first present");
    return true;
  }
  if (!BuildPerImageObjects()) {
    swap_chain_.reset();
    device_ = nullptr;
    return false;
  }
  REXLOG_INFO("[gpu] swap chain {}x{}, {} buffers, latency {}, vsync {}, present wait {}",
              width(), height(), image_count(), kFramesInFlight, options.vsync ? "on" : "off",
              present_wait_ ? "on" : "off");
  return true;
}

void SwapChain::Shutdown() {
  // Framebuffers name the back buffers, so they go before the chain.
  framebuffers_.clear();
  render_semaphores_.clear();
  swap_chain_.reset();
  device_ = nullptr;
}

bool SwapChain::NeedsRebuild() const {
  return swap_chain_ && (swap_chain_->needsResize() || framebuffers_.empty());
}

bool SwapChain::Rebuild() {
  if (!swap_chain_) {
    return false;
  }
  // Plume's D3D12 resize() releases the back buffers, so nothing may still
  // reference them.
  framebuffers_.clear();
  render_semaphores_.clear();
  if (!swap_chain_->resize()) {
    // Zero-sized (minimised) windows land here every frame; only a real size
    // that the backend refused is worth a line.
    if (swap_chain_->getWidth() != 0 && swap_chain_->getHeight() != 0) {
      REXLOG_ERROR("[gpu] swap chain resize to {}x{} failed", swap_chain_->getWidth(),
                   swap_chain_->getHeight());
    }
    return false;
  }
  if (!BuildPerImageObjects()) {
    return false;
  }
  REXLOG_INFO("[gpu] swap chain rebuilt at {}x{}", width(), height());
  return true;
}

bool SwapChain::empty() const {
  return !swap_chain_ || swap_chain_->isEmpty() || framebuffers_.empty();
}

bool SwapChain::Acquire(plume::RenderCommandSemaphore* signal, uint32_t* image) {
  if (empty()) {
    return false;
  }
  const ScopedGpuWait wait;  // may block for a free image
  return swap_chain_->acquireTexture(signal, image);
}

bool SwapChain::Present(uint32_t image) {
  plume::RenderCommandSemaphore* waits[] = {render_semaphores_[image].get()};
  const ScopedGpuWait wait;  // may block on the queue of presents
  return swap_chain_->present(image, waits, 1);
}

bool SwapChain::PresentAt(uint32_t image, uint64_t desired_ns) {
  plume::RenderCommandSemaphore* waits[] = {render_semaphores_[image].get()};
  // Not under queue_mutex(): the present queue is Plume's to lock, and an Adreno present blocks
  // until its frame is done, which would hold every submission back.
  swap_chain_->setNextPresentTime(desired_ns);
  return swap_chain_->present(image, waits, 1);
}

bool SwapChain::display_timing() const {
  return device_ && device_->capabilities().displayTiming;
}

void SwapChain::SetVsync(bool vsync) {
#if defined(__ANDROID__)
  // android: Vulkan's isVsyncEnabled() is true for MAILBOX as well, so the test below never moves
  // MAILBOX to FIFO; setting the mode wanted is cheap, and a change rebuilds through NeedsRebuild.
  if (swap_chain_) {
    swap_chain_->setVsyncEnabled(vsync);
  }
#else
  if (swap_chain_ && swap_chain_->isVsyncEnabled() != vsync) {
    swap_chain_->setVsyncEnabled(vsync);
  }
#endif
}

void SwapChain::WaitForPresentSlot() {
  if (present_wait_ && swap_chain_ && !swap_chain_->isEmpty()) {
    const ScopedGpuWait wait;
    swap_chain_->wait();
  }
}

plume::RenderTexture* SwapChain::texture(uint32_t image) const {
  return swap_chain_->getTexture(image);
}

uint32_t SwapChain::width() const {
  return swap_chain_ ? swap_chain_->getWidth() : 0;
}

uint32_t SwapChain::height() const {
  return swap_chain_ ? swap_chain_->getHeight() : 0;
}

bool SwapChain::BuildPerImageObjects() {
  framebuffers_.clear();
  render_semaphores_.clear();
  const uint32_t count = swap_chain_->getTextureCount();
  framebuffers_.reserve(count);
  render_semaphores_.reserve(count);
  for (uint32_t i = 0; i < count; ++i) {
    plume::RenderTexture* back = swap_chain_->getTexture(i);
    back->setName(std::format("swap chain image {}", i));
    const plume::RenderTexture* colors[] = {back};
    auto fb = device_->device()->createFramebuffer(plume::RenderFramebufferDesc(colors, 1));
    auto sem = device_->device()->createCommandSemaphore();
    if (!fb || !sem) {
      REXLOG_ERROR("[gpu] could not create the framebuffer/semaphore of back buffer {}", i);
      // All or nothing: a partial set would make empty() lie.
      framebuffers_.clear();
      render_semaphores_.clear();
      return false;
    }
    framebuffers_.push_back(std::move(fb));
    render_semaphores_.push_back(std::move(sem));
  }
  return true;
}

}  // namespace mcla::gpu
