#ifdef _WIN32
#include "native_present_d3d12.h"

#include <cstring>

#include <d3dcompiler.h>
#include <windows.h>

#include <rex/logging.h>
#include <rex/system/interfaces/graphics.h>
#include <rex/ui/d3d12/d3d12_presenter.h>

namespace bbr::native_gpu {

namespace {

// The resolved frontbuffer already holds gamma-encoded colour. Its channels
// are in guest memory order (a resolve with copy_dest_swap stores red and blue
// swapped); swizzle is the frontbuffer fetch constant's swizzle, which puts
// them back, like the texture fetch of the Classic renderer's swap.
// With use_ramp set, the guest's 256-entry gamma table is applied like the
// SDK's apply_gamma_table_cs: the table is DC_LUT_30_COLOR (blue in the low
// bits) read as R10G10B10A2_UNORM, so red comes from .z and blue from .x.
constexpr char kCopyShader[] = R"(
Texture2D<float4> source : register(t0);
Buffer<float4> ramp : register(t1);
cbuffer Settings : register(b0) { uint swizzle; uint use_ramp; };
float Pick(float4 c, uint s) {
  if (s == 0u) return c.x;
  if (s == 1u) return c.y;
  if (s == 2u) return c.z;
  if (s == 3u) return c.w;
  return s == 5u ? 1.0 : 0.0;
}
float4 VertexMain(uint id : SV_VertexID) : SV_Position {
  // A triangle over the whole output.
  return float4(id == 1u ? 3.0 : -1.0, id == 2u ? -3.0 : 1.0, 0.0, 1.0);
}
float4 PixelMain(float4 position : SV_Position) : SV_Target {
  float4 c = source.Load(int3(position.xy, 0));
  float3 rgb = float3(Pick(c, swizzle & 7u), Pick(c, (swizzle >> 3) & 7u),
                      Pick(c, (swizzle >> 6) & 7u));
  if (use_ramp != 0u) {
    uint3 index = uint3(saturate(rgb) * 255.0 + 0.5);
    rgb = float3(ramp[index.r].z, ramp[index.g].y, ramp[index.b].x);
  }
  return float4(rgb, 1.0);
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
  auto compile_stage = [&](const char* entry, const char* target,
                           Microsoft::WRL::ComPtr<ID3DBlob>& code) {
    Microsoft::WRL::ComPtr<ID3DBlob> errors;
    if (compile && SUCCEEDED(compile(kCopyShader, sizeof(kCopyShader) - 1, "native_present",
                                     nullptr, nullptr, entry, target,
                                     D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errors))) {
      return true;
    }
    if (errors) {
      REXLOG_ERROR("Native renderer output shader: {}",
                   static_cast<const char*>(errors->GetBufferPointer()));
    }
    return false;
  };
  Microsoft::WRL::ComPtr<ID3DBlob> vertex_code, pixel_code;
  if (!compile_stage("VertexMain", "vs_5_0", vertex_code) ||
      !compile_stage("PixelMain", "ps_5_0", pixel_code)) {
    return false;
  }

  D3D12_DESCRIPTOR_RANGE range = {};
  range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
  range.NumDescriptors = kDescriptorsPerFrame;
  D3D12_ROOT_PARAMETER params[2] = {};
  params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
  params[0].DescriptorTable.NumDescriptorRanges = 1;
  params[0].DescriptorTable.pDescriptorRanges = &range;
  params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
  params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
  params[1].Constants.Num32BitValues = 2;
  params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
  D3D12_ROOT_SIGNATURE_DESC root_desc = {};
  root_desc.NumParameters = 2;
  root_desc.pParameters = params;
  Microsoft::WRL::ComPtr<ID3DBlob> root_blob;
  if (FAILED(D3D12SerializeRootSignature(&root_desc, D3D_ROOT_SIGNATURE_VERSION_1, &root_blob,
                                         nullptr)) ||
      FAILED(device->CreateRootSignature(0, root_blob->GetBufferPointer(),
                                         root_blob->GetBufferSize(),
                                         IID_PPV_ARGS(&root_signature_)))) {
    return false;
  }
  D3D12_GRAPHICS_PIPELINE_STATE_DESC pipeline_desc = {};
  pipeline_desc.pRootSignature = root_signature_.Get();
  pipeline_desc.VS.pShaderBytecode = vertex_code->GetBufferPointer();
  pipeline_desc.VS.BytecodeLength = vertex_code->GetBufferSize();
  pipeline_desc.PS.pShaderBytecode = pixel_code->GetBufferPointer();
  pipeline_desc.PS.BytecodeLength = pixel_code->GetBufferSize();
  pipeline_desc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
  pipeline_desc.SampleMask = UINT_MAX;
  pipeline_desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
  pipeline_desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
  pipeline_desc.RasterizerState.DepthClipEnable = TRUE;
  pipeline_desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
  pipeline_desc.NumRenderTargets = 1;
  pipeline_desc.RTVFormats[0] = rex::ui::d3d12::D3D12Presenter::kGuestOutputFormat;
  pipeline_desc.SampleDesc.Count = 1;
  if (FAILED(device->CreateGraphicsPipelineState(&pipeline_desc, IID_PPV_ARGS(&pipeline_)))) {
    return false;
  }

  D3D12_DESCRIPTOR_HEAP_DESC heap_desc = {};
  heap_desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
  heap_desc.NumDescriptors = kDescriptorsPerFrame * kFrames;
  heap_desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
  if (FAILED(device->CreateDescriptorHeap(&heap_desc, IID_PPV_ARGS(&heap_)))) {
    return false;
  }
  descriptor_size_ = device->GetDescriptorHandleIncrementSize(heap_desc.Type);
  // Read when a command is recorded, so one is enough for every frame.
  heap_desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
  heap_desc.NumDescriptors = 1;
  heap_desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
  if (FAILED(device->CreateDescriptorHeap(&heap_desc, IID_PPV_ARGS(&target_heap_)))) {
    return false;
  }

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
  if (!fence_event_) {
    return false;
  }

  // Gamma ramp: one 256-entry table per frame in flight, read straight from
  // the upload heap.
  D3D12_HEAP_PROPERTIES upload_heap = {};
  upload_heap.Type = D3D12_HEAP_TYPE_UPLOAD;
  D3D12_RESOURCE_DESC ramp_desc = {};
  ramp_desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
  ramp_desc.Width = kRampBytes * kFrames;
  ramp_desc.Height = 1;
  ramp_desc.DepthOrArraySize = 1;
  ramp_desc.MipLevels = 1;
  ramp_desc.SampleDesc.Count = 1;
  ramp_desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  if (FAILED(device->CreateCommittedResource(&upload_heap, D3D12_HEAP_FLAG_NONE, &ramp_desc,
                                             D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                             IID_PPV_ARGS(&ramp_buffer_))) ||
      FAILED(ramp_buffer_->Map(0, nullptr, reinterpret_cast<void**>(&ramp_mapping_)))) {
    return false;
  }
  return true;
}

void NativePresentD3D12::WaitForFence(uint64_t value) {
  if (fence_->GetCompletedValue() < value) {
    const int64_t wait_start = rex::frame_trace::Enabled() ? rex::frame_trace::Now() : 0;
    fence_->SetEventOnCompletion(value, fence_event_);
    WaitForSingleObject(fence_event_, INFINITE);
    if (wait_start) {
      const int64_t waited = rex::frame_trace::Now() - wait_start;
      rex::frame_trace::Record(rex::frame_trace::Event::kWait, 2,
                               uint64_t(waited * 1000000 / rex::frame_trace::TicksPerSecond()));
    }
  }
}

bool NativePresentD3D12::CopyToGuestOutput(ID3D12Resource* source,
                                           D3D12_RESOURCE_STATES source_state,
                                           ID3D12Resource* dest, uint32_t width,
                                           uint32_t height, uint32_t swizzle,
                                           const uint32_t* gamma_ramp) {
  frame_ = (frame_ + 1) % kFrames;
  WaitForFence(frame_fence_[frame_]);
  ID3D12CommandAllocator* allocator = allocators_[frame_].Get();
  allocator->Reset();
  list_->Reset(allocator, pipeline_.Get());

  D3D12_CPU_DESCRIPTOR_HANDLE cpu = heap_->GetCPUDescriptorHandleForHeapStart();
  D3D12_GPU_DESCRIPTOR_HANDLE gpu = heap_->GetGPUDescriptorHandleForHeapStart();
  cpu.ptr += SIZE_T(frame_) * kDescriptorsPerFrame * descriptor_size_;
  gpu.ptr += UINT64(frame_) * kDescriptorsPerFrame * descriptor_size_;
  D3D12_CPU_DESCRIPTOR_HANDLE cpu_ramp = cpu;
  cpu_ramp.ptr += descriptor_size_;

  D3D12_RESOURCE_DESC source_desc = source->GetDesc();
  D3D12_SHADER_RESOURCE_VIEW_DESC srv = {};
  srv.Format = source_desc.Format;
  srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
  srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
  srv.Texture2D.MipLevels = 1;
  device_->CreateShaderResourceView(source, &srv, cpu);
  if (gamma_ramp) {
    std::memcpy(ramp_mapping_ + kRampBytes * frame_, gamma_ramp, kRampBytes);
  }
  D3D12_SHADER_RESOURCE_VIEW_DESC ramp_srv = {};
  ramp_srv.Format = DXGI_FORMAT_R10G10B10A2_UNORM;
  ramp_srv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
  ramp_srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
  ramp_srv.Buffer.FirstElement = 256 * frame_;
  ramp_srv.Buffer.NumElements = 256;
  device_->CreateShaderResourceView(ramp_buffer_.Get(), &ramp_srv, cpu_ramp);
  const D3D12_CPU_DESCRIPTOR_HANDLE target = target_heap_->GetCPUDescriptorHandleForHeapStart();
  device_->CreateRenderTargetView(dest, nullptr, target);

  constexpr D3D12_RESOURCE_STATES kSourceRead = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
  constexpr D3D12_RESOURCE_STATES kDestIdle = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
  D3D12_RESOURCE_BARRIER barriers[2];
  UINT barrier_count = 0;
  if (!(source_state & kSourceRead)) {
    barriers[barrier_count++] = Transition(source, source_state, kSourceRead);
  }
  barriers[barrier_count++] = Transition(dest, kDestIdle, D3D12_RESOURCE_STATE_RENDER_TARGET);
  list_->ResourceBarrier(barrier_count, barriers);
  // All of it is drawn (the presenter makes it this size). A new render target
  // must be initialized first.
  list_->DiscardResource(dest, nullptr);

  ID3D12DescriptorHeap* heaps[] = {heap_.Get()};
  list_->SetDescriptorHeaps(1, heaps);
  list_->SetGraphicsRootSignature(root_signature_.Get());
  list_->SetGraphicsRootDescriptorTable(0, gpu);
  const UINT settings[2] = {swizzle, gamma_ramp ? 1u : 0u};
  list_->SetGraphicsRoot32BitConstants(1, 2, settings, 0);
  const D3D12_VIEWPORT viewport = {0.0f, 0.0f, float(width), float(height), 0.0f, 1.0f};
  const D3D12_RECT scissor = {0, 0, LONG(width), LONG(height)};
  list_->RSSetViewports(1, &viewport);
  list_->RSSetScissorRects(1, &scissor);
  list_->OMSetRenderTargets(1, &target, FALSE, nullptr);
  list_->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  list_->DrawInstanced(3, 1, 0, 0);

  barrier_count = 0;
  if (!(source_state & kSourceRead)) {
    barriers[barrier_count++] = Transition(source, kSourceRead, source_state);
  }
  barriers[barrier_count++] = Transition(dest, D3D12_RESOURCE_STATE_RENDER_TARGET, kDestIdle);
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
