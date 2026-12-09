// Boom Boom Rocket native renderer: copies the frontbuffer texture into the
// SDK presenter's guest output (R10G10B10A2, UAV) with a small compute pass on
// the provider's direct queue.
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
  // Source SRV, gamma ramp SRV, destination UAV.
  static constexpr uint32_t kDescriptorsPerFrame = 3;
  static constexpr uint32_t kRampBytes = 256 * 4;
  void WaitForFence(uint64_t value);

  ID3D12Device* device_ = nullptr;
  ID3D12CommandQueue* queue_ = nullptr;
  Microsoft::WRL::ComPtr<ID3D12RootSignature> root_signature_;
  Microsoft::WRL::ComPtr<ID3D12PipelineState> pipeline_;
  Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> heap_;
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
