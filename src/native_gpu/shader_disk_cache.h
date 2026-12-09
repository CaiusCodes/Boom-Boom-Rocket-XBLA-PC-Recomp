// Boom Boom Rocket native renderer: keeps compiled shaders on disk.
//
// D3DCompile is slow for the translated shaders (10 ms to over 800 ms each),
// and the renderer compiles each one the first time a draw needs it, on the
// command processor thread. Measured on a Ryzen 7 7700X: about 3.8 s of
// compiling while the game starts (the frozen boot screen) and 50 to 200 ms
// hitches on the way into a song. A shader compiled once is saved here and
// loaded on the next start instead.
//
// One file per shader, named by a 128-bit hash of the HLSL and stage. The file
// also holds the HLSL itself, and a hit must match it byte for byte, so a hash
// collision or a changed translator can only cause a recompile, never a wrong
// shader. The folder is <cache>/shaders/native/<title>, inside the folder the
// startup guard (src/startup_guard.h) clears after a start that did not
// finish. Bump kVersion when the compiler or its flags change.
#pragma once

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <system_error>
#include <vector>

#include <xxhash.h>

#include "shader_compiler.h"

namespace bbr::native_gpu {

class DiskCachedShaderCompiler final : public ShaderCompiler {
 public:
  explicit DiskCachedShaderCompiler(std::unique_ptr<ShaderCompiler> inner)
      : inner_(std::move(inner)) {}

  // Empty: no disk cache (compile every time). May be called from any thread.
  void SetDirectory(const std::filesystem::path& directory) {
    std::lock_guard<std::mutex> lock(mutex_);
    directory_ = directory;
  }

  std::vector<uint8_t> Compile(const std::string& hlsl, ShaderStage stage,
                               std::string* errors) override {
    std::filesystem::path file;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (!directory_.empty()) file = directory_ / FileName(hlsl, stage);
    }
    if (!file.empty()) {
      std::vector<uint8_t> code = Load(file, hlsl);
      if (!code.empty()) {
        ++hits_;
        return code;
      }
    }
    std::vector<uint8_t> code = inner_->Compile(hlsl, stage, errors);
    if (!code.empty() && !file.empty()) Save(file, hlsl, code);
    return code;
  }

  bool is_spirv() const override { return inner_->is_spirv(); }
  uint64_t hits() const { return hits_; }

 private:
  static constexpr uint32_t kMagic = 0x4353'4E42;  // "BNSC"
  static constexpr uint32_t kVersion = 1;
  struct Header {
    uint32_t magic;
    uint32_t version;
    uint64_t hlsl_size;
    uint64_t code_size;
  };

  std::string FileName(const std::string& hlsl, ShaderStage stage) const {
    const uint64_t seed = (uint64_t(kVersion) << 8) | (uint64_t(stage) << 1) | (is_spirv() ? 1 : 0);
    const XXH128_hash_t hash = XXH3_128bits_withSeed(hlsl.data(), hlsl.size(), seed);
    char name[48];
    std::snprintf(name, sizeof(name), "%016llx%016llx.bin", (unsigned long long)hash.high64,
                  (unsigned long long)hash.low64);
    return name;
  }

  static std::vector<uint8_t> Load(const std::filesystem::path& file, const std::string& hlsl) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return {};
    Header header{};
    if (!in.read(reinterpret_cast<char*>(&header), sizeof(header)) || header.magic != kMagic ||
        header.version != kVersion || header.hlsl_size != hlsl.size() || header.code_size == 0 ||
        header.code_size > (64u << 20)) {
      return {};
    }
    std::string saved_hlsl(hlsl.size(), '\0');
    if (!in.read(saved_hlsl.data(), std::streamsize(saved_hlsl.size())) || saved_hlsl != hlsl) {
      return {};
    }
    std::vector<uint8_t> code(header.code_size);
    if (!in.read(reinterpret_cast<char*>(code.data()), std::streamsize(code.size()))) return {};
    return code;
  }

  static void Save(const std::filesystem::path& file, const std::string& hlsl,
                   const std::vector<uint8_t>& code) {
    // Written beside it and renamed, so a crash can't leave half a file.
    std::filesystem::path temp = file;
    temp += ".tmp";
    {
      std::ofstream out(temp, std::ios::binary | std::ios::trunc);
      if (!out) return;
      const Header header{kMagic, kVersion, hlsl.size(), code.size()};
      out.write(reinterpret_cast<const char*>(&header), sizeof(header));
      out.write(hlsl.data(), std::streamsize(hlsl.size()));
      out.write(reinterpret_cast<const char*>(code.data()), std::streamsize(code.size()));
      if (!out) {
        out.close();
        std::error_code error;
        std::filesystem::remove(temp, error);
        return;
      }
    }
    std::error_code error;
    std::filesystem::rename(temp, file, error);
    if (error) std::filesystem::remove(temp, error);
  }

  std::unique_ptr<ShaderCompiler> inner_;
  std::mutex mutex_;
  std::filesystem::path directory_;
  uint64_t hits_ = 0;
};

}  // namespace bbr::native_gpu
