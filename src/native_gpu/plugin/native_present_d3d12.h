// Boom Boom Rocket native renderer: copies the frontbuffer texture into the
// SDK presenter's guest output (R10G10B10A2) with a full-screen pass on the
// provider's direct queue. A pixel shader does it with less GPU time than a
// compute shader; the output allows both (patches/sdk.json).
#pragma once

#include <cstdint>

#ifdef _WIN32
#include <d3d12.h>
#include <wrl/client.h>
#endif

namespace bbr::native_gpu {

#ifdef _WIN32
class NativePresentD3D12 {
 public:
  NativePresentD3D12() = default;
  ~NativePresentD3D12();

  bool Initialize(ID3D12Device* device, ID3D12CommandQueue* queue);
  // source_state is the state the source is in now; it is left in it.
  // The destination enters and leaves in PIXEL_SHADER_RESOURCE (the
  // presenter's internal state). gamma_ramp, if not null, is the guest's
  // 256-entry DC_LUT_30_COLOR table, applied to the output.
  bool CopyToGuestOutput(ID3D12Resource* source, D3D12_RESOURCE_STATES source_state,
                         ID3D12Resource* dest, uint32_t width, uint32_t height,
                         uint32_t swizzle, const uint32_t* gamma_ramp);

 private:
  static constexpr uint32_t kFrames = 3;
  // Source and gamma ramp.
  static constexpr uint32_t kDescriptorsPerFrame = 2;
  static constexpr uint32_t kRampBytes = 256 * 4;
  void WaitForFence(uint64_t value);

  ID3D12Device* device_ = nullptr;
  ID3D12CommandQueue* queue_ = nullptr;
  Microsoft::WRL::ComPtr<ID3D12RootSignature> root_signature_;
  Microsoft::WRL::ComPtr<ID3D12PipelineState> pipeline_;
  Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> heap_;
  Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> target_heap_;
  uint32_t descriptor_size_ = 0;
  Microsoft::WRL::ComPtr<ID3D12CommandAllocator> allocators_[kFrames];
  Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> list_;
  Microsoft::WRL::ComPtr<ID3D12Fence> fence_;
  void* fence_event_ = nullptr;
  uint64_t frame_fence_[kFrames] = {};
  uint64_t next_fence_ = 1;
  uint32_t frame_ = 0;
  Microsoft::WRL::ComPtr<ID3D12Resource> ramp_buffer_;
  uint8_t* ramp_mapping_ = nullptr;
};
#else
class NativePresentD3D12 {};
#endif

}  // namespace bbr::native_gpu
