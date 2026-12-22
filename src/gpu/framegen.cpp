// MCLA GPU renderer -- frame generation (android). See framegen.h.

#include "framegen.h"

#include <algorithm>
#include <format>

#include <rex/cvar.h>
#include <rex/logging.h>

#include "descriptors.h"
#include "device.h"
#include "gpu.h"
#include "host_shaders.h"
#include "pass_timing.h"
#include "swap_chain.h"

REXCVAR_DEFINE_BOOL(
    mcla_gpu_framegen, false, "MCLA/GPU",
    "Frame generation: a frame made from the motion between the last two guest frames, presented "
    "halfway between them (about twice the frames on screen, about half a frame more latency). "
    "The HUD is kept from the real frame. Skipped while the game runs above 100 or below 20 fps. "
    "Live.")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_BOOL(
    mcla_gpu_framegen_only_generated, false, "MCLA/GPU",
    "Frame generation diagnostic: every frame that has a generated one shows it instead of "
    "itself, to look at what generation makes. Live.")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);

REXCVAR_DEFINE_BOOL(
    mcla_gpu_framegen_fifo, true, "MCLA/GPU",
    "Frame generation diagnostic: present in FIFO (off: the vsync setting's mode).")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_BOOL(
    mcla_gpu_framegen_timing, true, "MCLA/GPU",
    "Frame generation diagnostic: show the real frame half a guest frame after the generated one "
    "by a desired present time (off: by a sleep before presenting it).")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);

namespace mcla::gpu {

namespace {

constexpr plume::RenderFormat kSceneFormat = plume::RenderFormat::R8G8B8A8_UNORM;
constexpr plume::RenderFormat kPyramidFormat = plume::RenderFormat::R8G8_UNORM;
constexpr plume::RenderFormat kMotionFormat = plume::RenderFormat::R16G16_FLOAT;
constexpr int32_t kCoarseRadius = 6;          // texels of the 1/16 level: +-96 pixels
constexpr uint32_t kFieldLevel = 1;           // the field used: 1/4 of the front buffer
constexpr float kHudThreshold = 3.0f / 255.0f;

}  // namespace

FrameGen::~FrameGen() {
  Shutdown();
}

bool FrameGen::Initialize(Device& device, HostPasses& passes, EdramTargets& edram,
                          PassTiming& pass_timing, SwapChain& swap_chain) {
  device_ = &device;
  passes_ = &passes;
  edram_ = &edram;
  pass_timing_ = &pass_timing;
  swap_chain_ = &swap_chain;
  const auto shader = [&](HostShaderBlob blob) {
    return passes.CreateShader(blob.data, blob.size, blob.name);
  };
  capture_shader_ = shader(PostLumaPixelShader());
  pyramid_first_shader_ = shader(FgPyramidPixelShader(true));
  pyramid_shader_ = shader(FgPyramidPixelShader(false));
  motion_shader_ = shader(FgMotionPixelShader());
  order_shader_ = shader(FgOrderPixelShader());
  interp_shader_ = shader(FgInterpPixelShader());
  if (!capture_shader_ || !pyramid_first_shader_ || !pyramid_shader_ || !motion_shader_ ||
      !order_shader_ || !interp_shader_) {
    return false;
  }
  capture_pipeline_ = passes.CreatePipeline(*capture_shader_, kSceneFormat, "framegen capture");
  pyramid_first_pipeline_ =
      passes.CreatePipeline(*pyramid_first_shader_, kPyramidFormat, "framegen pyramid 0");
  pyramid_pipeline_ = passes.CreatePipeline(*pyramid_shader_, kPyramidFormat, "framegen pyramid");
  motion_pipeline_ = passes.CreatePipeline(*motion_shader_, kMotionFormat, "framegen motion");
  order_pipeline_ = passes.CreatePipeline(*order_shader_, kPyramidFormat, "framegen order");
  interp_pipeline_ = passes.CreatePipeline(*interp_shader_, kSceneFormat, "framegen interp");
  if (!capture_pipeline_ || !pyramid_first_pipeline_ || !pyramid_pipeline_ || !motion_pipeline_ ||
      !order_pipeline_ || !interp_pipeline_) {
    return false;
  }
  plume::RenderDevice* dev = device.device();
  for (Job& job : jobs_) {
    job.acquire = dev->createCommandSemaphore();
    if (!job.acquire) {
      REXLOG_ERROR("[gpu] framegen: could not create the jobs' semaphores");
      return false;
    }
  }
  stop_ = false;
  display_timing_ = swap_chain.display_timing();
  presenter_ = std::thread([this] { PresenterMain(); });
  REXLOG_INFO("[gpu] framegen: ready; real frames timed by {}; separate present queue: {}",
              display_timing_ ? "VK_GOOGLE_display_timing" : "a sleep",
              device.present_queue() != device.queue() ? "yes" : "no");
  return true;
}

void FrameGen::Shutdown() {
  if (presenter_.joinable()) {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      stop_ = true;
    }
    cv_.notify_all();
    presenter_.join();
  }
  for (Job& job : jobs_) {
    job = Job{};
  }
  queue_.clear();
  for (HostImage& image : history_) image = HostImage{};
  for (HostImage& image : pyramid_) image = HostImage{};
  for (HostImage& image : motion_) image = HostImage{};
  order_ = HostImage{};
  generated_ = HostImage{};
  interp_pipeline_.reset();
  order_pipeline_.reset();
  motion_pipeline_.reset();
  pyramid_pipeline_.reset();
  pyramid_first_pipeline_.reset();
  capture_pipeline_.reset();
  interp_shader_.reset();
  order_shader_.reset();
  motion_shader_.reset();
  pyramid_shader_.reset();
  pyramid_first_shader_.reset();
  capture_shader_.reset();
  device_ = nullptr;
}

bool FrameGen::OnlyGenerated() const {
  return REXCVAR_GET(mcla_gpu_framegen_only_generated);
}

bool FrameGen::Wanted() const {
  return device_ && REXCVAR_GET(mcla_gpu_framegen);
}

// ---------------------------------------------------------------------------
// the scene and the generated frame (render thread)
// ---------------------------------------------------------------------------

void FrameGen::Capture(plume::RenderCommandList* list, EdramTargets::Target& target,
                       uint32_t width, uint32_t height) {
  if (!list || width == 0 || height == 0 || target.key.depth || target.key.samples != 1 ||
      target.format != kSceneFormat) {
    return;
  }
  // One capture a frame: the first composite is the scene.
  if (history_frame_[history_cur_] == frame_) {
    return;
  }
  const uint32_t w = std::min(width, target.width) * target.scale;
  const uint32_t h = std::min(height, target.height) * target.scale;
  uint32_t sample_slot = kInvalidBindlessSlot;
  uint32_t stencil_slot = kInvalidBindlessSlot;
  const uint32_t next = history_cur_ ^ 1u;
  if (!edram_->SampleSlots(target, &sample_slot, &stencil_slot) ||
      !passes_->EnsureImage(history_[next], w, h, kSceneFormat, "framegen scene")) {
    return;
  }
  edram_->Transition(list, target, plume::RenderTextureLayout::SHADER_READ);
  pass_timing_->Mark(list, "framegen capture");
  const uint32_t push = sample_slot;
  passes_->DrawInto(list, history_[next], capture_pipeline_.get(), &push, sizeof(push));
  edram_->Transition(list, target, plume::RenderTextureLayout::COLOR_WRITE);
  history_cur_ = next;
  history_frame_[next] = frame_;
  ++stats_.captured;
}

void FrameGen::OnGuestPresent() {
  const auto now = std::chrono::steady_clock::now();
  if (last_present_.time_since_epoch().count() != 0) {
    const double ms = std::chrono::duration<double, std::milli>(now - last_present_).count();
    // A slow average: one long frame (a hitch, a load) moves it little.
    interval_ms_ = std::clamp(interval_ms_ * 0.9 + std::min(ms, 100.0) * 0.1, 1.0, 100.0);
  }
  last_present_ = now;
}

bool FrameGen::Generate(plume::RenderCommandList* list, uint32_t front_slot, uint32_t width,
                        uint32_t height, uint32_t* slot) {
  const uint64_t frame = frame_++;
  if (interval_ms_ < kMinIntervalMs || interval_ms_ > kMaxIntervalMs) {
    ++stats_.skipped_interval;
    return false;
  }
  const HostImage& cur = history_[history_cur_];
  const HostImage& prev = history_[history_cur_ ^ 1u];
  if (history_frame_[history_cur_] != frame || history_frame_[history_cur_ ^ 1u] != frame - 1 ||
      cur.width != width || cur.height != height || prev.width != width ||
      prev.height != height) {
    ++stats_.skipped_history;
    if (history_frame_[history_cur_] != frame) {
      ++stats_.no_capture;
    } else if (history_frame_[history_cur_ ^ 1u] != frame - 1) {
      ++stats_.no_previous;
    } else {
      ++stats_.other_size;
    }
    return false;
  }
  uint32_t w = width;
  uint32_t h = height;
  for (uint32_t i = 0; i < kLevels; ++i) {
    w = std::max(w / 2, 1u);
    h = std::max(h / 2, 1u);
    if (!passes_->EnsureImage(pyramid_[i], w, h, kPyramidFormat, "framegen pyramid") ||
        (i >= kFieldLevel &&
         !passes_->EnsureImage(motion_[i], w, h, kMotionFormat, "framegen motion"))) {
      return false;
    }
  }
  if (!passes_->EnsureImage(order_, 1, 1, kPyramidFormat, "framegen order") ||
      !passes_->EnsureImage(generated_, width, height, kSceneFormat, "framegen frame")) {
    return false;
  }
  pass_timing_->Mark(list, "framegen pyramid");
  {
    const PyramidPush push{prev.slot, cur.slot};
    passes_->DrawInto(list, pyramid_[0], pyramid_first_pipeline_.get(), &push, sizeof(push));
  }
  for (uint32_t i = 1; i < kLevels; ++i) {
    const PyramidPush push{pyramid_[i - 1].slot, 0};
    passes_->DrawInto(list, pyramid_[i], pyramid_pipeline_.get(), &push, sizeof(push));
  }
  pass_timing_->Mark(list, "framegen motion");
  for (uint32_t i = kLevels; i-- > kFieldLevel;) {
    MotionPush push{};
    push.pyramid = pyramid_[i].slot;
    push.coarse = i + 1 < kLevels ? motion_[i + 1].slot : 0;
    push.scale = float(2u << i);
    push.radius = i + 1 < kLevels ? 0 : kCoarseRadius;
    passes_->DrawInto(list, motion_[i], motion_pipeline_.get(), &push, sizeof(push));
  }
  pass_timing_->Mark(list, "framegen interp");
  {
    const OrderPush push{front_slot, cur.slot};
    passes_->DrawInto(list, order_, order_pipeline_.get(), &push, sizeof(push));
  }
  {
    InterpPush push{};
    push.prev = prev.slot;
    push.cur = cur.slot;
    push.front = front_slot;
    push.motion = motion_[kFieldLevel].slot;
    push.order = order_.slot;
    push.hud_threshold = kHudThreshold;
    push.pyramid = pyramid_[0].slot;
    passes_->DrawInto(list, generated_, interp_pipeline_.get(), &push, sizeof(push));
  }
  ++stats_.generated;
  *slot = generated_.slot;
  return true;
}

// ---------------------------------------------------------------------------
// the jobs and the watcher
// ---------------------------------------------------------------------------

FrameGen::Job* FrameGen::BeginJob() {
  std::unique_lock<std::mutex> lock(mutex_);
  Job* job = &jobs_[next_job_];
  cv_.wait(lock, [&] { return !job->busy || stop_; });
  if (stop_) {
    return nullptr;
  }
  next_job_ = (next_job_ + 1) % kJobs;
  job->busy = true;
  job->has_generated = false;
  return job;
}

void FrameGen::CancelJob(Job* job) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    job->busy = false;
  }
  cv_.notify_all();
}

bool FrameGen::WantsFifo() const {
  return REXCVAR_GET(mcla_gpu_framegen_fifo);
}

void FrameGen::SubmitJob(Job* job) {
  job->half_interval_ms = half_interval_ms();
  {
    std::lock_guard<std::mutex> lock(mutex_);
    queue_.push_back(job);
  }
  cv_.notify_all();
}

void FrameGen::WaitIdle() {
  std::unique_lock<std::mutex> lock(mutex_);
  cv_.wait(lock, [&] {
    return std::none_of(jobs_.begin(), jobs_.end(), [](const Job& j) { return j.busy; }) || stop_;
  });
}

bool FrameGen::Present(uint32_t image, uint64_t desired_ns) {
  const auto start = std::chrono::steady_clock::now();
  const bool ok = swap_chain_->PresentAt(image, desired_ns);
  const uint64_t us = uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(
                                   std::chrono::steady_clock::now() - start)
                                   .count());
  present_us_.fetch_add(us, std::memory_order_relaxed);
  if (us > present_max_us_.load(std::memory_order_relaxed)) {
    present_max_us_.store(us, std::memory_order_relaxed);
  }
  if (ok) {
    presents_.fetch_add(1, std::memory_order_relaxed);
    NoteFrameDisplayed();  // the FPS counter counts generated frames too
  } else {
    present_failures_.fetch_add(1, std::memory_order_relaxed);
    rebuild_.store(true, std::memory_order_release);
  }
  return ok;
}

void FrameGen::PresenterMain() {
  for (;;) {
    Job* job = nullptr;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      cv_.wait(lock, [&] { return !queue_.empty() || stop_; });
      if (queue_.empty()) {
        return;  // stopping, nothing left
      }
      job = queue_.front();
      queue_.pop_front();
    }
    if (job->has_generated) {
      // Returns once the frame is done where the present blocks on its semaphore (Adreno);
      // the real one is due half a guest frame later.
      Present(job->generated_image, 0);
      const auto due = std::chrono::steady_clock::now() +
                       std::chrono::duration<double, std::milli>(job->half_interval_ms);
      if (display_timing_ && REXCVAR_GET(mcla_gpu_framegen_timing)) {
        Present(job->real_image,
                uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
                             std::chrono::time_point_cast<std::chrono::nanoseconds>(due)
                                 .time_since_epoch())
                             .count()));
      } else {
        std::this_thread::sleep_until(due);
        Present(job->real_image, 0);
      }
    } else {
      Present(job->real_image, 0);
    }
    {
      std::lock_guard<std::mutex> lock(mutex_);
      job->busy = false;
    }
    cv_.notify_all();
  }
}

std::string FrameGen::TakeSummary() {
  const uint64_t presents = presents_.exchange(0, std::memory_order_relaxed);
  const std::string text = std::format(
      "framegen: {} captured, {} generated, skipped {} (frame rate out of range) {} (no history: "
      "{} none this frame, {} none the frame before, {} at another size), {} without a back "
      "buffer, {} presents ({} failed, {:.3f} ms each in the presenter, longest {:.3f} ms), "
      "guest interval {:.2f} ms",
      stats_.captured, stats_.generated, stats_.skipped_interval, stats_.skipped_history,
      stats_.no_capture, stats_.no_previous, stats_.other_size, stats_.acquire_failures, presents,
      present_failures_.exchange(0, std::memory_order_relaxed),
      presents ? double(present_us_.exchange(0, std::memory_order_relaxed)) / 1000.0 / presents : 0.0,
      double(present_max_us_.exchange(0, std::memory_order_relaxed)) / 1000.0, interval_ms_);
  stats_ = Stats{};
  return text;
}

}  // namespace mcla::gpu
