#pragma once
// ===========================================================================
// MCLA GPU renderer -- frame generation (android)
// ===========================================================================
// mcla_gpu_framegen (live): one generated frame between every two guest frames,
// presented half a guest frame before the real one.
//
// The scene: at the composite record (Scene::OnComposite, after the
// anti-aliasing) the scene is copied with its luma in alpha (post_luma_ps) into
// one of two history images -- the image before the guest draws its HUD. A frame
// whose two last guest frames were both captured, at the front buffer's size,
// gets a generated one:
//   pyramid  four levels of (previous luma, current luma), each half the last
//            (fg_pyramid_ps): 1/2 .. 1/16 of the front buffer.
//   motion   block motion per level, coarse to fine (fg_motion_ps): an
//            exhaustive search at 1/16, then candidates from the coarser field
//            and zero, refined to half a texel; the field at 1/4 is used.
//   order    whether the front buffer's view swaps red and blue against the
//            EDRAM target (fg_order_ps, one texel).
//   interp   the frame halfway (fg_interp_ps): a motion per pixel among the
//            nearby field texels and zero, the one along which the two scenes
//            agree best; the two scenes moved half of it each and blended where
//            they agree; where the front buffer
//            differs from the current scene (the HUD) the front buffer's pixel.
// The generated image then goes through the present like a front buffer (the
// gamma table, FSR1/SGSR1, the overlay).
//
// Presentation: the render thread acquires the back buffers (the real frame's,
// and the generated one's when there is one), renders both in the frame's
// submission, which signals both images' render semaphores, and queues a job.
// The presenter thread presents the generated image, waiting on its semaphore,
// then the real one with a desired present time (VK_GOOGLE_display_timing; a
// sleep without it) half the measured guest frame interval later, in FIFO so
// neither replaces the other. Two measured traps decide this shape:
//   - An Adreno present blocks the calling thread until its semaphore is
//     signalled -- the frame done (15 ms a frame on the render thread when it
//     presented, 31 ms frames instead of 17). Hence the presenter thread.
//   - A present is ready only once everything before it on its queue is: on
//     the render queue, behind the next frame's work, so both images of a
//     GPU-bound frame were ready together and Android showed one (120
//     presents/s, 60 on screen while driving). Hence Device::present_queue(),
//     a second hardware queue for the swap chain.
// Generation is skipped (the real frame alone) when the guest runs faster than
// kMinIntervalMs a frame or slower than kMaxIntervalMs.
//
// Threading: everything on the render thread but the presenter, which presents
// and nothing else.
// ===========================================================================

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include <plume_render_interface.h>

#include "edram.h"
#include "host_passes.h"

namespace mcla::gpu {

class Device;
class FrameRing;
class PassTiming;
class SwapChain;

class FrameGen {
 public:
  static constexpr uint32_t kLevels = 4;
  static constexpr uint32_t kJobs = 3;
  static constexpr double kMinIntervalMs = 10.0;  // faster than 100 fps: nothing to fill
  static constexpr double kMaxIntervalMs = 50.0;  // slower than 20 fps: too far apart

  struct Job {
    bool has_generated = false;
    uint32_t generated_image = 0;
    uint32_t real_image = 0;
    double half_interval_ms = 0.0;
    std::unique_ptr<plume::RenderCommandSemaphore> acquire;  // the generated image's
    bool busy = false;  // queued or presenting
  };

  FrameGen() = default;
  ~FrameGen();
  FrameGen(const FrameGen&) = delete;
  FrameGen& operator=(const FrameGen&) = delete;

  bool Initialize(Device& device, HostPasses& passes, EdramTargets& edram,
                  PassTiming& pass_timing, SwapChain& swap_chain);
  // Stops the presenter (after the jobs queued). GPU idle afterwards is the caller's.
  void Shutdown();

  // mcla_gpu_framegen, read once per present.
  bool Wanted() const;
  // mcla_gpu_framegen_only_generated: the diagnostic.
  bool OnlyGenerated() const;

  // At the composite record, outside a render pass: the scene in `target`
  // (`width` x `height` guest pixels) into the history. Leaves the target in
  // COLOR_WRITE and no framebuffer bound.
  void Capture(plume::RenderCommandList* list, EdramTargets::Target& target, uint32_t width,
               uint32_t height);

  // Once per guest present, before Generate: the interval measured, the frame
  // counted.
  void OnGuestPresent();
  // Outside a render pass: the generated frame from the history and the front
  // buffer the present bound (`front_slot`, `width` x `height`). False when
  // there is none this frame; otherwise its image's slot.
  bool Generate(plume::RenderCommandList* list, uint32_t front_slot, uint32_t width,
                uint32_t height, uint32_t* slot);

  // A free job (waits for the presenter when all are queued); its acquire
  // semaphore is the generated image's.
  Job* BeginJob();
  // mcla_gpu_framegen_fifo: the diagnostic.
  bool WantsFifo() const;
  // After the frame's submission (both images' render semaphores signalled by
  // it): the job to the presenter.
  void SubmitJob(Job* job);
  // A job taken by BeginJob and not submitted.
  void CancelJob(Job* job);
  // A generated frame that got no back buffer.
  void NoteAcquireFailure() { ++stats_.acquire_failures; }
  // Until every queued job is presented.
  void WaitIdle();
  // A present the presenter could not make (the chain is out of date): true once.
  bool TakeRebuildRequest() { return rebuild_.exchange(false, std::memory_order_acq_rel); }

  double half_interval_ms() const { return interval_ms_ * 0.5; }

  std::string TakeSummary();

 private:
  struct PyramidPush {
    uint32_t prev;
    uint32_t cur;
  };
  struct MotionPush {
    uint32_t pyramid;
    uint32_t coarse;
    float scale;
    int32_t radius;
  };
  struct OrderPush {
    uint32_t front;
    uint32_t scene;
  };
  struct InterpPush {
    uint32_t prev;
    uint32_t cur;
    uint32_t front;
    uint32_t motion;
    uint32_t order;
    float hud_threshold;
    uint32_t pyramid;
  };
  static_assert(sizeof(InterpPush) <= HostPasses::kPushConstantBytes);

  void PresenterMain();
  bool Present(uint32_t image, uint64_t desired_ns);

  Device* device_ = nullptr;
  HostPasses* passes_ = nullptr;
  EdramTargets* edram_ = nullptr;
  PassTiming* pass_timing_ = nullptr;
  SwapChain* swap_chain_ = nullptr;

  std::unique_ptr<plume::RenderShader> capture_shader_;
  std::unique_ptr<plume::RenderShader> pyramid_first_shader_;
  std::unique_ptr<plume::RenderShader> pyramid_shader_;
  std::unique_ptr<plume::RenderShader> motion_shader_;
  std::unique_ptr<plume::RenderShader> order_shader_;
  std::unique_ptr<plume::RenderShader> interp_shader_;
  std::unique_ptr<plume::RenderPipeline> capture_pipeline_;
  std::unique_ptr<plume::RenderPipeline> pyramid_first_pipeline_;
  std::unique_ptr<plume::RenderPipeline> pyramid_pipeline_;
  std::unique_ptr<plume::RenderPipeline> motion_pipeline_;
  std::unique_ptr<plume::RenderPipeline> order_pipeline_;
  std::unique_ptr<plume::RenderPipeline> interp_pipeline_;

  std::array<HostImage, 2> history_;
  std::array<uint64_t, 2> history_frame_{};  // the guest frame each holds (0: none)
  uint32_t history_cur_ = 0;
  std::array<HostImage, kLevels> pyramid_;
  std::array<HostImage, kLevels> motion_;
  HostImage order_;
  HostImage generated_;
  uint64_t frame_ = 1;  // the guest frame being recorded
  std::chrono::steady_clock::time_point last_present_{};
  double interval_ms_ = 16.7;

  std::array<Job, kJobs> jobs_;
  uint32_t next_job_ = 0;
  std::mutex mutex_;
  std::condition_variable cv_;
  std::deque<Job*> queue_;
  bool stop_ = false;
  std::thread presenter_;
  std::atomic<bool> rebuild_{false};
  bool display_timing_ = false;

  struct Stats {
    uint64_t captured = 0;
    uint64_t generated = 0;
    uint64_t skipped_interval = 0;  // the guest too fast or too slow
    uint64_t skipped_history = 0;   // no two consecutive captures at the front buffer's size
    uint64_t no_capture = 0;        // of those: nothing captured this frame
    uint64_t no_previous = 0;       //   the frame before had none
    uint64_t other_size = 0;        //   a capture not at the front buffer's size
    uint64_t acquire_failures = 0;  // no back buffer for a generated frame
  };
  Stats stats_;
  std::atomic<uint64_t> presents_{0};
  std::atomic<uint64_t> present_failures_{0};
  std::atomic<uint64_t> present_us_{0};  // time inside the present calls
  std::atomic<uint64_t> present_max_us_{0};
};

}  // namespace mcla::gpu
