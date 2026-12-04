#ifdef _WIN32
#include "native_present_d3d12.h"

#include <d3dcompiler.h>
#include <windows.h>

#include <rex/logging.h>

namespace bbr::native_gpu {

namespace {

// The resolved frontbuffer already holds gamma-encoded colour.
constexpr char kCopyShader[] = R"(
Texture2D<float4> source : register(t0);
RWTexture2D<float4> dest : register(u0);
cbuffer Size : register(b0) { uint2 size; };
[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
  if (any(id.xy >= size)) return;
  dest[id.xy] = float4(source.Load(int3(id.xy, 0)).rgb, 1.0);
}
)";

typedef HRESULT(WINAPI* D3DCompileFn)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*,
                                      ID3DInclude*, LPCSTR, LPCSTR, UINT, UINT, ID3DBlob**,
                                      ID3DBlob**);

D3D12_RESOURCE_BARRIER Transition(ID3D12Resource* resource, D3D12_RESOURCE_STATES before,
                                  D3D12_RESOURCE_STATES after) {
  D3D12_RESOURCE_BARRIER barrier = {};
  barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
  barrier.Transition.pResource = resource;
  barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
  barrier.Transition.StateBefore = before;
  barrier.Transition.StateAfter = after;
  return barrier;
}

}  // namespace

NativePresentD3D12::~NativePresentD3D12() {
  if (fence_) {
    WaitForFence(next_fence_ - 1);
  }
  if (fence_event_) {
    CloseHandle(fence_event_);
  }
}

bool NativePresentD3D12::Initialize(ID3D12Device* device, ID3D12CommandQueue* queue) {
  device_ = device;
  queue_ = queue;

  HMODULE compiler = LoadLibraryW(L"d3dcompiler_47.dll");
  if (!compiler) {
    return false;
  }
  auto compile = reinterpret_cast<D3DCompileFn>(GetProcAddress(compiler, "D3DCompile"));
  Microsoft::WRL::ComPtr<ID3DBlob> code, errors;
  if (!compile || FAILED(compile(kCopyShader, sizeof(kCopyShader) - 1, "native_present", nullptr,
                                 nullptr, "main", "cs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0,
                                 &code, &errors))) {
    if (errors) {
      REXLOG_ERROR("Native renderer output shader: {}",
                   static_cast<const char*>(errors->GetBufferPointer()));
    }
    return false;
  }

  D3D12_DESCRIPTOR_RANGE ranges[2] = {};
  ranges[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
  ranges[0].NumDescriptors = 1;
  ranges[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
  ranges[1].NumDescriptors = 1;
  D3D12_ROOT_PARAMETER params[3] = {};
  for (int i = 0; i < 2; ++i) {
    params[i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[i].DescriptorTable.NumDescriptorRanges = 1;
    params[i].DescriptorTable.pDescriptorRanges = &ranges[i];
    params[i].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
  }
  params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
  params[2].Constants.Num32BitValues = 2;
  params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
  D3D12_ROOT_SIGNATURE_DESC root_desc = {};
  root_desc.NumParameters = 3;
  root_desc.pParameters = params;
  Microsoft::WRL::ComPtr<ID3DBlob> root_blob;
  if (FAILED(D3D12SerializeRootSignature(&root_desc, D3D_ROOT_SIGNATURE_VERSION_1, &root_blob,
                                         nullptr)) ||
      FAILED(device->CreateRootSignature(0, root_blob->GetBufferPointer(),
                                         root_blob->GetBufferSize(),
                                         IID_PPV_ARGS(&root_signature_)))) {
    return false;
  }
  D3D12_COMPUTE_PIPELINE_STATE_DESC pipeline_desc = {};
  pipeline_desc.pRootSignature = root_signature_.Get();
  pipeline_desc.CS.pShaderBytecode = code->GetBufferPointer();
  pipeline_desc.CS.BytecodeLength = code->GetBufferSize();
  if (FAILED(device->CreateComputePipelineState(&pipeline_desc, IID_PPV_ARGS(&pipeline_)))) {
    return false;
  }

  D3D12_DESCRIPTOR_HEAP_DESC heap_desc = {};
  heap_desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
  heap_desc.NumDescriptors = 2 * kFrames;
  heap_desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
  if (FAILED(device->CreateDescriptorHeap(&heap_desc, IID_PPV_ARGS(&heap_)))) {
    return false;
  }
  descriptor_size_ = device->GetDescriptorHandleIncrementSize(heap_desc.Type);

  for (uint32_t i = 0; i < kFrames; ++i) {
    if (FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                                              IID_PPV_ARGS(&allocators_[i])))) {
      return false;
    }
  }
  if (FAILED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocators_[0].Get(),
                                       nullptr, IID_PPV_ARGS(&list_)))) {
    return false;
  }
  list_->Close();
  if (FAILED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence_)))) {
    return false;
  }
  fence_event_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  return fence_event_ != nullptr;
}

void NativePresentD3D12::WaitForFence(uint64_t value) {
  if (fence_->GetCompletedValue() < value) {
    fence_->SetEventOnCompletion(value, fence_event_);
    WaitForSingleObject(fence_event_, INFINITE);
  }
}

bool NativePresentD3D12::CopyToGuestOutput(ID3D12Resource* source,
                                           D3D12_RESOURCE_STATES source_state,
                                           ID3D12Resource* dest, uint32_t width,
                                           uint32_t height) {
  frame_ = (frame_ + 1) % kFrames;
  WaitForFence(frame_fence_[frame_]);
  ID3D12CommandAllocator* allocator = allocators_[frame_].Get();
  allocator->Reset();
  list_->Reset(allocator, pipeline_.Get());

  D3D12_CPU_DESCRIPTOR_HANDLE cpu = heap_->GetCPUDescriptorHandleForHeapStart();
  D3D12_GPU_DESCRIPTOR_HANDLE gpu = heap_->GetGPUDescriptorHandleForHeapStart();
  cpu.ptr += SIZE_T(frame_) * 2 * descriptor_size_;
  gpu.ptr += UINT64(frame_) * 2 * descriptor_size_;
  D3D12_CPU_DESCRIPTOR_HANDLE cpu_uav = cpu;
  cpu_uav.ptr += descriptor_size_;
  D3D12_GPU_DESCRIPTOR_HANDLE gpu_uav = gpu;
  gpu_uav.ptr += descriptor_size_;

  D3D12_RESOURCE_DESC source_desc = source->GetDesc();
  D3D12_SHADER_RESOURCE_VIEW_DESC srv = {};
  srv.Format = source_desc.Format;
  srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
  srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
  srv.Texture2D.MipLevels = 1;
  device_->CreateShaderResourceView(source, &srv, cpu);
  D3D12_UNORDERED_ACCESS_VIEW_DESC uav = {};
  uav.Format = dest->GetDesc().Format;
  uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
  device_->CreateUnorderedAccessView(dest, nullptr, &uav, cpu_uav);

  constexpr D3D12_RESOURCE_STATES kSourceRead = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
  constexpr D3D12_RESOURCE_STATES kDestIdle = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
  D3D12_RESOURCE_BARRIER barriers[2];
  UINT barrier_count = 0;
  if (!(source_state & kSourceRead)) {
    barriers[barrier_count++] = Transition(source, source_state, kSourceRead);
  }
  barriers[barrier_count++] = Transition(dest, kDestIdle, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
  list_->ResourceBarrier(barrier_count, barriers);

  ID3D12DescriptorHeap* heaps[] = {heap_.Get()};
  list_->SetDescriptorHeaps(1, heaps);
  list_->SetComputeRootSignature(root_signature_.Get());
  list_->SetComputeRootDescriptorTable(0, gpu);
  list_->SetComputeRootDescriptorTable(1, gpu_uav);
  UINT size[2] = {width, height};
  list_->SetComputeRoot32BitConstants(2, 2, size, 0);
  list_->Dispatch((width + 7) / 8, (height + 7) / 8, 1);

  barrier_count = 0;
  if (!(source_state & kSourceRead)) {
    barriers[barrier_count++] = Transition(source, kSourceRead, source_state);
  }
  barriers[barrier_count++] = Transition(dest, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, kDestIdle);
  list_->ResourceBarrier(barrier_count, barriers);
  if (FAILED(list_->Close())) {
    return false;
  }
  ID3D12CommandList* lists[] = {list_.Get()};
  queue_->ExecuteCommandLists(1, lists);
  frame_fence_[frame_] = next_fence_++;
  queue_->Signal(fence_.Get(), frame_fence_[frame_]);
  return true;
}

}  // namespace bbr::native_gpu
#endif  // _WIN32
