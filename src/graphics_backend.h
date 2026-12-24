#pragma once
// Host graphics API choice. The xenos GPU plugin contains both D3D12 and
// Vulkan. D3D12 is the tested default; Vulkan is used automatically when no
// hardware D3D12 (feature level 11_0) adapter exists, e.g. older GPUs or
// drivers without D3D12, and can be forced with bbr_gpu_backend.

#include <cstring>
#include <string>
#include <string_view>

#ifdef _WIN32
#include <windows.h>
#include <dxgi1_2.h>
#include <d3d12.h>
#endif

// Plume is the default where it runs: Windows with Direct3D 12. Elsewhere (the
// Vulkan API, Proton/Wine, Linux) the game uses classic whatever this says.
#ifdef _WIN32
#define BBR_DEFAULT_RENDERER "native"
#else
#define BBR_DEFAULT_RENDERER "classic"
#endif

namespace bbr {

// preference: "auto" (default), "d3d12" or "vulkan"; anything else is auto.
inline std::string_view ChooseGpuBackend(std::string_view preference, bool d3d12_usable) {
  if (preference == "d3d12" || preference == "vulkan") return preference;
  return d3d12_usable ? "d3d12" : "vulkan";
}

// Renderer choice. "native" is the Plume renderer (rexgpu-native), the default
// on Windows, used only on Direct3D 12, when its plugin was built and shipped,
// and when it has not failed to start several times in a row (see
// src/startup_guard.h; the saved choice stays "native"). "classic" is the Xenos emulation (rexgpu-xenos), used with
// Vulkan and on Linux.
struct RendererChoice {
  std::string_view plugin;  // "xenos" or "native"
  std::string_view reason;  // why native was not used; empty otherwise
};
// native_problem: empty when the native renderer can run on this PC, otherwise
// why not (see NativeRendererProblem).
inline RendererChoice ChooseRenderer(std::string_view preference, std::string_view backend,
                                     std::string_view native_problem, bool native_keeps_failing) {
  if (preference != "native") return {"xenos", {}};
  if (backend != "d3d12") return {"xenos", "the native renderer needs Direct3D 12"};
  if (!native_problem.empty()) return {"xenos", native_problem};
  if (native_keeps_failing) {
    return {"xenos", "this version could not start with the native renderer"};
  }
  return {"native", {}};
}

#ifdef _WIN32
// Wine's own DLLs carry this text right after the DOS header.
inline bool IsWineBuiltinDll(HMODULE module) {
  return std::memcmp(reinterpret_cast<const char*>(module) + 0x40, "Wine builtin DLL", 16) == 0;
}

// Plume works on an ID3D12Device8, which Windows has from Windows 10 version
// 2004 (build 19041). Older Windows (1809, 1909 and the like) can still run
// classic, whose D3D12 path needs only an ordinary ID3D12Device.
constexpr unsigned long kNativeRendererMinWindowsBuild = 19041;

// The real Windows build. GetVersionEx answers by the program's manifest, so
// this asks ntdll's RtlGetVersion. 0 if it cannot be read.
inline unsigned long WindowsBuildNumber() {
  using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
  HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
  const auto rtl_get_version =
      ntdll ? reinterpret_cast<RtlGetVersionFn>(GetProcAddress(ntdll, "RtlGetVersion")) : nullptr;
  OSVERSIONINFOW info{};
  info.dwOSVersionInfoSize = sizeof(info);
  if (!rtl_get_version || rtl_get_version(&info) != 0) return 0;
  return info.dwBuildNumber;
}

// Empty when the native renderer can run here: Windows is new enough for
// Plume's device, its plugin is beside the game and the HLSL compiler it uses
// is Microsoft's. Wine and Proton bring their own d3dcompiler_47.dll, which
// cannot compile the renderer's shaders (Proton 10 on a Steam Deck: the start
// aborts); Microsoft's DLL, installed into the Wine prefix, works.
// test_old_windows: bbr_test_old_windows; 1 acts as if this were Windows 10
// 1809 (build 17763).
inline std::string_view NativeRendererProblem(int test_old_windows = 0) {
  // Wine reports the Windows version its prefix is set to; the compiler check
  // below decides there, as before.
  static const bool under_wine =
      GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version") != nullptr;
  const unsigned long build = test_old_windows == 1 ? 17763 : WindowsBuildNumber();
  if (!under_wine && build != 0 && build < kNativeRendererMinWindowsBuild) {
    return "it needs Windows 10 version 2004 (build 19041) or later";
  }
  wchar_t exe_path[MAX_PATH] = {};
  GetModuleFileNameW(nullptr, exe_path, MAX_PATH);
  std::wstring plugin(exe_path);
  plugin = plugin.substr(0, plugin.find_last_of(L"\\/") + 1) + L"rexgpu-native.dll";
  if (GetFileAttributesW(plugin.c_str()) == INVALID_FILE_ATTRIBUTES) {
    return "rexgpu-native.dll is missing";
  }
  HMODULE compiler = LoadLibraryW(L"d3dcompiler_47.dll");
  if (!compiler) return "d3dcompiler_47.dll is missing";
  const bool wine = IsWineBuiltinDll(compiler);
  FreeLibrary(compiler);
  if (wine) return "Wine's d3dcompiler_47.dll (Proton) cannot compile its shaders";
  return {};
}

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
#else
// Linux: the xenos plugin is built with Vulkan only, and the native renderer
// is Direct3D 12 only.
inline std::string_view NativeRendererProblem(int = 0) { return "the native renderer is Windows only"; }
inline bool D3D12Usable() { return false; }
#endif

}  // namespace bbr
