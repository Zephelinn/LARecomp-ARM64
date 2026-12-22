// MCLA GPU renderer -- the device. See device.h.

#include "device.h"

#include <rex/logging.h>

#if defined(LARECOMP_GPU_HAS_METAL)
#include <rex/hash.h>

#include "backend_metal.h"
#endif

namespace mcla::gpu {

Device::~Device() {
  Shutdown();
}

bool Device::Initialize(const Options& options) {
  if (device_) {
    return true;
  }
  requested_backend_ = options.backend;
  // The backend asked for, then the other one the build has. Running another
  // than the one asked for is never quiet: logged here, and the caller tells
  // the user (fell_back()).
  const Backend order[2] = {options.backend, OtherBackend(options.backend)};
  for (const Backend backend : order) {
    if (!BackendCompiled(backend)) {
      continue;
    }
    if (backend != options.backend) {
      REXLOG_ERROR("[gpu] {} could not be started (graphics_backend asks for it; the reason is "
                   "above); trying {}",
                   BackendName(options.backend), BackendName(backend));
    }
    SelectBackend(backend);
    if (Open(options)) {
      return true;
    }
  }
  REXLOG_ERROR("[gpu] no graphics backend could be started");
  return false;
}

bool Device::Open(const Options& options) {
  // After nothing, before the interface: the debug layer has to be enabled
  // before the first D3D12 device of the process exists.
  const bool debug_layer = options.debug_layer && backend::EnableDebugLayer();
  if (debug_layer) {
    REXLOG_INFO("[gpu] {} debug layer enabled (mcla_gpu_debug_layer)", BackendName());
  }

  interface_ = backend::CreateInterface();
  if (!interface_) {
    REXLOG_ERROR("[gpu] Plume could not create the {} interface", BackendName());
    return false;
  }

  device_ = interface_->createDevice(options.preferred_adapter);
  if (!device_) {
    REXLOG_ERROR("[gpu] Plume could not create a {} device{}", BackendName(),
                 options.preferred_adapter.empty()
                     ? std::string()
                     : " on adapter '" + options.preferred_adapter + "'");
    interface_.reset();
    return false;
  }
  backend_info_ = backend::DescribeDevice(device_.get());
  debug_layer_ = debug_layer;
  if (debug_layer_) {
    backend::InstallDebugMessageSink(device_.get());
  }

  // The XenosRecomp shaders read their constant buffers through buffer device
  // addresses on Vulkan (shader_common.h: vk::RawBufferLoad off push-constant
  // addresses), and every shader of this renderer samples through the bindless
  // sets (descriptors.h), which need descriptor indexing. A device without
  // either cannot run a single draw, so it is refused here rather than at the
  // first one. D3D12 has both by definition at the feature level Plume asks for.
  // macos: the same on Metal (Plume's Metal backend reports both from the OS
  // version and GPU family).
  if (ActiveBackend() == Backend::kVulkan || ActiveBackend() == Backend::kMetal) {
    const auto& caps = device_->getCapabilities();
    const char* missing = !caps.bufferDeviceAddress ? "buffer device address"
                          : !caps.descriptorIndexing ? "descriptor indexing"
                                                     : nullptr;
    if (missing) {
      REXLOG_ERROR("[gpu] {} on {} has no {}; this renderer needs it", backend_info_,
                   device_->getDescription().name, missing);
      device_.reset();
      interface_.reset();
      return false;
    }
  }
#if defined(LARECOMP_GPU_HAS_METAL)
  // macos: what the Metal path needs beyond Plume's capabilities, and every
  // shader translated and compiled before the first frame (backend_metal.h).
  // Either failing leaves Metal for Vulkan (MoltenVK) here, before a swap chain
  // exists on the window's layer.
  if (ActiveBackend() == Backend::kMetal) {
    std::string why;
    if (!backend::metal::CheckDevice(device_.get(), why)) {
      REXLOG_ERROR("[gpu] Metal: {}; falling back to Vulkan (MoltenVK)", why);
      device_.reset();
      interface_.reset();
      return false;
    }
    if (!backend::metal::PrepareShaders(device_.get())) {
      REXLOG_ERROR("[gpu] Metal: shaders failed to translate or compile (listed above); falling "
                   "back to Vulkan (MoltenVK). mcla_gpu_backend = \"vulkan\" skips the attempt");
      device_.reset();
      interface_.reset();
      return false;
    }
  }
#endif

  queue_ = device_->createCommandQueue(plume::RenderCommandListType::DIRECT);
  if (backend::IsNullBacked(queue_.get())) {
    REXLOG_ERROR("[gpu] Plume could not create the direct queue on {}", backend_info_);
    queue_.reset();
    device_.reset();
    interface_.reset();
    return false;
  }
#if defined(__ANDROID__)
  present_queue_ = device_->createCommandQueue(plume::RenderCommandListType::DIRECT);
  if (backend::IsNullBacked(present_queue_.get())) {
    present_queue_.reset();
  }
#endif

  const auto& caps = device_->getCapabilities();
  const auto vram = QueryVideoMemory();
  REXLOG_INFO(
      "[gpu] {} on {} | dedicated VRAM {} MiB, budget {} | bindless={} bda={} "
      "present_wait={} gpu_upload_heap={} uma={}",
      backend_info_, device_->getDescription().name,
      device_->getDescription().dedicatedVideoMemory >> 20,
      vram.budget ? std::to_string(vram.budget >> 20) + " MiB" : std::string("not reported"),
      caps.descriptorIndexing, caps.bufferDeviceAddress, caps.presentWait, caps.gpuUploadHeap,
      caps.uma);
  return true;
}

void Device::Shutdown() {
  // With the debug layer on, what is still alive once every wrapper is gone is
  // a leak; the report lists it by name.
  backend::LiveObjectReport report;
  if (debug_layer_) {
    report.Capture(device_.get());
  }
#if defined(LARECOMP_GPU_HAS_METAL)
  {
    std::lock_guard<std::mutex> lock(metal_mutex_);
    metal_variants_.clear();
    metal_shaders_.clear();
  }
#endif
  present_queue_.reset();
  queue_.reset();
  device_.reset();
  interface_.reset();
  report.ReportAndRelease();
  debug_layer_ = false;
}

std::unique_ptr<plume::RenderTexture> Device::CreateTexture(const plume::RenderTextureDesc& desc,
                                                            const char* name) {
  if (!device_ || IsLost()) {
    return nullptr;
  }
  auto texture = device_->createTexture(desc);
  if (backend::IsNullBacked(texture.get())) {
    REXLOG_ERROR("[gpu] texture '{}' failed: {}x{}x{} mips={} fmt={} flags={:#x} samples={}",
                 name ? name : "?", desc.width, desc.height, desc.depth, desc.mipLevels,
                 static_cast<uint32_t>(desc.format), static_cast<uint32_t>(desc.flags),
                 static_cast<uint32_t>(desc.multisampling.sampleCount));
    ReportCreationFailure("texture", name);
    return nullptr;
  }
  if (name) {
    texture->setName(name);
  }
  return texture;
}

std::unique_ptr<plume::RenderTextureView> Device::CreateTextureView(
    const plume::RenderTexture& texture, const plume::RenderTextureViewDesc& desc,
    const char* name) {
  if (!device_ || IsLost()) {
    return nullptr;
  }
  auto view = texture.createTextureView(desc);
  if (backend::IsNullBacked(view.get())) {
    REXLOG_ERROR("[gpu] texture view of '{}' failed: fmt={} dim={} mips={}", name ? name : "?",
                 static_cast<uint32_t>(desc.format), static_cast<uint32_t>(desc.dimension),
                 desc.mipLevels);
    ReportCreationFailure("texture view", name);
    return nullptr;
  }
  return view;
}

std::unique_ptr<plume::RenderSampler> Device::CreateSampler(const plume::RenderSamplerDesc& desc,
                                                            const char* name) {
  if (!device_ || IsLost()) {
    return nullptr;
  }
  auto sampler = device_->createSampler(desc);
  if (backend::IsNullBacked(sampler.get())) {
    REXLOG_ERROR("[gpu] sampler '{}' failed", name ? name : "?");
    ReportCreationFailure("sampler", name);
    return nullptr;
  }
  return sampler;
}

std::unique_ptr<plume::RenderDescriptorSet> Device::CreateDescriptorSet(
    const plume::RenderDescriptorSetBuilder& builder, uint32_t view_count, uint32_t sampler_count,
    const char* name) {
  if (!device_ || IsLost()) {
    return nullptr;
  }
  auto set = builder.create(device_.get());
  if (!backend::DescriptorSetAllocated(set.get(), view_count, sampler_count)) {
    REXLOG_ERROR(
        "[gpu] descriptor set '{}' failed: {} views + {} samplers (the shader-visible heaps are "
        "shared by every set; a full heap is the usual cause)",
        name ? name : "?", view_count, sampler_count);
    ReportCreationFailure("descriptor set", name);
    return nullptr;
  }
  return set;
}

std::unique_ptr<plume::RenderPipelineLayout> Device::CreatePipelineLayout(
    const plume::RenderPipelineLayoutBuilder& builder, const char* name) {
  if (!device_ || IsLost()) {
    return nullptr;
  }
  auto layout = builder.create(device_.get());
  if (backend::IsNullBacked(layout.get())) {
    REXLOG_ERROR("[gpu] pipeline layout '{}' failed", name ? name : "?");
    ReportCreationFailure("pipeline layout", name);
    return nullptr;
  }
  return layout;
}

std::unique_ptr<plume::RenderShader> Device::CreateShader(const void* data, uint64_t size,
                                                          const char* entry_point,
                                                          const char* name) {
  if (!device_ || IsLost()) {
    return nullptr;
  }
  if (!data || size == 0) {
    REXLOG_ERROR("[gpu] shader '{}' has no bytecode", name ? name : "?");
    return nullptr;
  }
#if defined(LARECOMP_GPU_HAS_METAL)
  // macos: the SPIR-V becomes MSL first (backend_metal.h); the pixel shaders'
  // outputs are remembered for the pipelines that need a variant.
  if (ActiveBackend() == Backend::kMetal) {
    msl::Interface interface;
    std::string error;
    auto shader = backend::metal::CreateShader(device_.get(), data, size, msl::Options{},
                                               &interface, error);
    if (!shader) {
      REXLOG_ERROR("[gpu] Metal: shader '{}' failed: {}", name ? name : "?", error);
      ReportCreationFailure("shader", name);
      return nullptr;
    }
    if (name) {
      shader->setName(name);
    }
    std::lock_guard<std::mutex> lock(metal_mutex_);
    metal_shaders_[shader.get()] =
        MetalShaderSource{data, size, XXH3_64bits(data, size_t(size)), interface};
    return shader;
  }
#endif
  const plume::RenderShaderFormat format = HostShaderFormat();
  auto shader = device_->createShader(data, size, entry_point, format);
  if (backend::IsNullBacked(shader.get())) {
    REXLOG_ERROR("[gpu] shader '{}' failed: {} bytes of {}", name ? name : "?", size,
                 format == plume::RenderShaderFormat::DXIL ? "DXIL" : "SPIR-V");
    ReportCreationFailure("shader", name);
    return nullptr;
  }
  if (name) {
    shader->setName(name);
  }
  return shader;
}

std::unique_ptr<plume::RenderQueryPool> Device::CreateQueryPool(uint32_t query_count,
                                                                const char* name,
                                                                plume::RenderQueryType type) {
  if (!device_ || IsLost()) {
    return nullptr;
  }
  auto pool = device_->createQueryPool(query_count, type);
  if (!pool || backend::IsNullBacked(pool.get())) {
    REXLOG_ERROR("[gpu] query pool '{}' of {} {} queries failed", name ? name : "?", query_count,
                 type == plume::RenderQueryType::OCCLUSION ? "occlusion" : "timestamp");
    ReportCreationFailure("query pool", name);
    return nullptr;
  }
  return pool;
}

std::unique_ptr<plume::RenderFramebuffer> Device::CreateFramebuffer(
    const plume::RenderFramebufferDesc& desc, const char* name) {
  if (!device_ || IsLost()) {
    return nullptr;
  }
  auto framebuffer = device_->createFramebuffer(desc);
  if (backend::IsNullBacked(framebuffer.get())) {
    REXLOG_ERROR("[gpu] framebuffer '{}' of {} colour targets{} failed", name ? name : "?",
                 desc.colorAttachmentsCount, desc.depthAttachment ? " and depth" : "");
    ReportCreationFailure("framebuffer", name);
    return nullptr;
  }
  return framebuffer;
}

std::unique_ptr<plume::RenderBuffer> Device::CreateBuffer(const plume::RenderBufferDesc& desc,
                                                          const char* name) {
  if (!device_ || IsLost()) {
    return nullptr;
  }
  auto buffer = device_->createBuffer(desc);
  if (backend::IsNullBacked(buffer.get())) {
    REXLOG_ERROR("[gpu] buffer '{}' failed: {} bytes heap={} flags={:#x}", name ? name : "?",
                 desc.size, static_cast<uint32_t>(desc.heapType),
                 static_cast<uint32_t>(desc.flags));
    ReportCreationFailure("buffer", name);
    return nullptr;
  }
  if (name) {
    buffer->setName(name);
  }
  return buffer;
}

std::unique_ptr<plume::RenderPipeline> Device::CreateGraphicsPipeline(
    const plume::RenderGraphicsPipelineDesc& desc, const char* name) {
  if (!device_ || IsLost()) {
    return nullptr;
  }
#if defined(LARECOMP_GPU_HAS_METAL)
  // macos: Metal refuses a fragment function that writes an output the
  // pipeline has no attachment for; such a pipeline gets a variant of its
  // pixel shader with those outputs compiled out (as MoltenVK does).
  plume::RenderGraphicsPipelineDesc metal_desc;
  if (ActiveBackend() == Backend::kMetal && desc.pixelShader) {
    const plume::RenderShader* pixel = MetalPixelShaderFor(desc, name);
    if (!pixel) {
      REXLOG_ERROR("[gpu] graphics pipeline '{}' failed: no Metal variant of its pixel shader",
                   name ? name : "?");
      return nullptr;
    }
    if (pixel != desc.pixelShader) {
      metal_desc = desc;
      metal_desc.pixelShader = pixel;
    }
  }
  auto pipeline = device_->createGraphicsPipeline(metal_desc.pixelShader ? metal_desc : desc);
#else
  auto pipeline = device_->createGraphicsPipeline(desc);
#endif
  if (backend::IsNullBacked(pipeline.get())) {
    REXLOG_ERROR("[gpu] graphics pipeline '{}' failed", name ? name : "?");
    ReportCreationFailure("graphics pipeline", name);
    return nullptr;
  }
  if (name) {
    pipeline->setName(name);
  }
  return pipeline;
}

std::unique_ptr<plume::RenderPipeline> Device::CreateComputePipeline(
    const plume::RenderComputePipelineDesc& desc, const char* name) {
  if (!device_ || IsLost()) {
    return nullptr;
  }
  auto pipeline = device_->createComputePipeline(desc);
  if (backend::IsNullBackedCompute(pipeline.get())) {
    REXLOG_ERROR("[gpu] compute pipeline '{}' failed", name ? name : "?");
    ReportCreationFailure("compute pipeline", name);
    return nullptr;
  }
  if (name) {
    pipeline->setName(name);
  }
  return pipeline;
}

bool Device::CheckLost(const char* context) {
  if (IsLost()) {
    return true;
  }
  if (!device_) {
    return false;
  }
  const int64_t reason = backend::DeviceRemovedReason(device_.get());
  if (reason == 0) {
    return false;
  }
  if (!lost_.exchange(true, std::memory_order_acq_rel)) {
    // 0x887A0005 removed/reset, 0x887A0006 hung (TDR), 0x887A0007 internal
    // error, 0x887A0020 driver internal error.
    REXLOG_ERROR("[gpu] device lost, noticed at {}: reason {:#010x}", context ? context : "?",
                 static_cast<uint32_t>(reason));
  }
  return true;
}

void Device::ReportCreationFailure(const char* what, const char* name) {
  if (CheckLost(what)) {
    return;
  }
  // Device alive and the allocation still failed: memory, or an invalid
  // description the backend refused. The two need opposite fixes, so the
  // budget is printed to tell them apart.
  const auto vram = QueryVideoMemory();
  REXLOG_ERROR("[gpu] {} '{}' failed with the device alive: VRAM {} of {} MiB in use",
               what, name ? name : "?", vram.used >> 20, vram.budget >> 20);
}

#if defined(LARECOMP_GPU_HAS_METAL)
const plume::RenderShader* Device::MetalPixelShaderFor(const plume::RenderGraphicsPipelineDesc& desc,
                                                       const char* name) {
  std::lock_guard<std::mutex> lock(metal_mutex_);
  const auto it = metal_shaders_.find(desc.pixelShader);
  if (it == metal_shaders_.end()) {
    return desc.pixelShader;  // not made by CreateShader: nothing known, used as it is
  }
  const MetalShaderSource& source = it->second;
  // The outputs the pipeline can take: its colour attachments (and colour 0
  // with alpha to coverage, whose coverage comes from it), depth, stencil.
  uint32_t targets = 0;
  for (uint32_t i = 0; i < desc.renderTargetCount && i < 32; ++i) {
    if (desc.renderTargetFormat[i] != plume::RenderFormat::UNKNOWN) {
      targets |= 1u << i;
    }
  }
  if (desc.alphaToCoverageEnabled) {
    targets |= 1u;
  }
  const bool depth = plume::RenderFormatIsDepth(desc.depthTargetFormat);
  const bool stencil = plume::RenderFormatIsStencil(desc.depthTargetFormat);
  const msl::Interface& in = source.interface;
  if ((in.color_outputs & ~targets) == 0 && (!in.writes_depth || depth) &&
      (!in.writes_stencil || stencil)) {
    return desc.pixelShader;
  }
  msl::Options options;
  options.color_output_mask = targets;
  options.frag_depth = depth;
  options.frag_stencil = stencil;
  auto& variant = metal_variants_[{source.hash, options.Key()}];
  if (!variant) {
    std::string error;
    variant = backend::metal::CreateShader(device_.get(), source.spirv, source.size, options,
                                           nullptr, error);
    if (!variant) {
      REXLOG_ERROR("[gpu] Metal: variant of the pixel shader of pipeline '{}' (outputs {:#x}, "
                   "depth {}, stencil {}) failed: {}",
                   name ? name : "?", targets, depth, stencil, error);
      metal_variants_.erase({source.hash, options.Key()});
      return nullptr;
    }
  }
  return variant.get();
}
#endif

backend::VideoMemory Device::QueryVideoMemory() const {
  return device_ ? backend::QueryVideoMemory(device_.get()) : backend::VideoMemory{};
}

}  // namespace mcla::gpu
