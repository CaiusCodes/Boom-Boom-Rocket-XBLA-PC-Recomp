#pragma once
// Host graphics API choice. The xenos GPU plugin contains both D3D12 and
// Vulkan. D3D12 is the tested default; Vulkan is used automatically when no
// hardware D3D12 (feature level 11_0) adapter exists, e.g. older GPUs or
// drivers without D3D12, and can be forced with bbr_gpu_backend.

#include <string_view>

#ifdef _WIN32
#include <windows.h>
#include <dxgi1_2.h>
#include <d3d12.h>
#endif

namespace bbr {

// preference: "auto" (default), "d3d12" or "vulkan"; anything else is auto.
inline std::string_view ChooseGpuBackend(std::string_view preference, bool d3d12_usable) {
  if (preference == "d3d12" || preference == "vulkan") return preference;
  return d3d12_usable ? "d3d12" : "vulkan";
}

#ifdef _WIN32
// Same test the SDK's D3D12 provider uses to pick an adapter (any hardware
// adapter that can create a feature level 11_0 device), without creating one.
// The DLLs are loaded dynamically so a system without D3D12 still starts.
inline bool D3D12Usable() {
  HMODULE dxgi = LoadLibraryW(L"dxgi.dll");
  HMODULE d3d12 = LoadLibraryW(L"d3d12.dll");
  bool usable = false;
  if (dxgi && d3d12) {
    using CreateFactoryFn = HRESULT(WINAPI*)(REFIID, void**);
    const auto create_factory =
        reinterpret_cast<CreateFactoryFn>(GetProcAddress(dxgi, "CreateDXGIFactory1"));
    const auto create_device =
        reinterpret_cast<PFN_D3D12_CREATE_DEVICE>(GetProcAddress(d3d12, "D3D12CreateDevice"));
    IDXGIFactory1* factory = nullptr;
    if (create_factory && create_device &&
        SUCCEEDED(create_factory(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory)))) {
      IDXGIAdapter1* adapter = nullptr;
      for (UINT i = 0; !usable && factory->EnumAdapters1(i, &adapter) == S_OK; ++i) {
        DXGI_ADAPTER_DESC1 desc{};
        usable = SUCCEEDED(adapter->GetDesc1(&desc)) && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) &&
                 SUCCEEDED(create_device(adapter, D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device),
                                         nullptr));
        adapter->Release();
      }
      factory->Release();
    }
  }
  if (d3d12) FreeLibrary(d3d12);
  if (dxgi) FreeLibrary(dxgi);
  return usable;
}
#endif

}  // namespace bbr
