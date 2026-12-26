// Draws hand-made Xenos frames with the native renderer on whatever Plume
// device is available (lavapipe in the cloud) and writes the results as PPM
// images, checking a few pixels.
//   renderer_test <output directory>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <vector>

#include <rex/graphics/pipeline/shader/shader.h>
#include <rex/graphics/register_file.h>
#include <rex/graphics/pipeline/texture/util.h>
#include <rex/graphics/registers.h>
#include <rex/graphics/xenos.h>

#include "../native_renderer.h"
#include "../shader_compiler.h"
#include "plume_vulkan.h"
#include "ucode_assembler.h"

namespace plume {
std::unique_ptr<RenderInterface> CreateVulkanInterface();
}

using namespace bbr::native_gpu;
using namespace bbr::native_gpu::test;
using namespace rex::graphics;

namespace {

class TestMemory final : public MemoryHost {
 public:
  TestMemory() : memory_(512u << 20, 0) {}
  const uint8_t* physical_memory() const override { return memory_.data(); }
  void RequestRange(uint32_t start, uint32_t length) override {
    renderer->UploadGuestMemory(start, length);
  }
  void* WatchRange(uint32_t, uint32_t, WatchCallback, void*, uint64_t) override { return nullptr; }
  void UnwatchRange(void*) override {}

  uint8_t* data() { return memory_.data(); }
  void WriteBE32(uint32_t address, uint32_t value) {
    memory_[address] = uint8_t(value >> 24);
    memory_[address + 1] = uint8_t(value >> 16);
    memory_[address + 2] = uint8_t(value >> 8);
    memory_[address + 3] = uint8_t(value);
  }
  void WriteBEFloat(uint32_t address, float value) {
    uint32_t bits;
    std::memcpy(&bits, &value, 4);
    WriteBE32(address, bits);
  }

  NativeRenderer* renderer = nullptr;

 private:
  std::vector<uint8_t> memory_;
};

void SetFloat(RegisterFile& regs, uint32_t reg, float value) { std::memcpy(&regs[reg], &value, 4); }

void WritePpm(const std::filesystem::path& path, const std::vector<uint8_t>& rgba, uint32_t w,
              uint32_t h) {
  std::ofstream f(path, std::ios::binary);
  f << "P6\n" << w << " " << h << "\n255\n";
  for (size_t i = 0; i < size_t(w) * h; ++i) {
    f.write(reinterpret_cast<const char*>(&rgba[i * 4]), 3);
  }
}

std::unique_ptr<Shader> MakeShader(xenos::ShaderType type, const std::vector<uint32_t>& ucode,
                                   uint64_t hash) {
  return std::make_unique<Shader>(type, hash, ucode.data(), ucode.size(), std::endian::native);
}

// Common state for a 1280x720 8888 render target at EDRAM 0.
void SetupBaseState(RegisterFile& regs) {
  std::memset(regs.values, 0, sizeof(regs.values));
  regs[XE_GPU_REG_RB_MODECONTROL] = uint32_t(xenos::EdramMode::kColorDepth);
  regs[XE_GPU_REG_RB_SURFACE_INFO] = 1280;
  regs[XE_GPU_REG_RB_COLOR_INFO] = 0;  // base 0, k_8_8_8_8
  regs[XE_GPU_REG_RB_COLOR_MASK] = 0xF;
  regs[XE_GPU_REG_RB_BLENDCONTROL0] = 0x00010001;  // one, zero
  regs[XE_GPU_REG_RB_DEPTHCONTROL] = 0;
  regs[XE_GPU_REG_PA_SC_WINDOW_SCISSOR_TL] = 0x80000000;  // window_offset_disable
  regs[XE_GPU_REG_PA_SC_WINDOW_SCISSOR_BR] = 1280 | (720 << 16);
  regs[XE_GPU_REG_PA_SC_SCREEN_SCISSOR_TL] = 0;
  regs[XE_GPU_REG_PA_SC_SCREEN_SCISSOR_BR] = 8192 | (8192 << 16);
  SetFloat(regs, XE_GPU_REG_PA_CL_VPORT_XSCALE, 640.0f);
  SetFloat(regs, XE_GPU_REG_PA_CL_VPORT_XOFFSET, 640.0f);
  SetFloat(regs, XE_GPU_REG_PA_CL_VPORT_YSCALE, -360.0f);
  SetFloat(regs, XE_GPU_REG_PA_CL_VPORT_YOFFSET, 360.0f);
  SetFloat(regs, XE_GPU_REG_PA_CL_VPORT_ZSCALE, 1.0f);
  SetFloat(regs, XE_GPU_REG_PA_CL_VPORT_ZOFFSET, 0.0f);
  // Scale/offset enables, W is not reciprocal.
  regs[XE_GPU_REG_PA_CL_VTE_CNTL] = 0x3F | (1u << 10);
  regs[XE_GPU_REG_PA_SU_SC_MODE_CNTL] = 0;
  regs[XE_GPU_REG_VGT_MAX_VTX_INDX] = 0xFFFFFF;
  // GPR counts and one interpolator.
  regs[XE_GPU_REG_SQ_PROGRAM_CNTL] = 7 | (7u << 8) | (1u << 20);
}

void SetVertexFetch(RegisterFile& regs, uint32_t index, uint32_t address, uint32_t size_dwords) {
  regs[XE_GPU_REG_SHADER_CONSTANT_FETCH_00_0 + index * 2] = 3u | ((address >> 2) << 2);
  regs[XE_GPU_REG_SHADER_CONSTANT_FETCH_00_0 + index * 2 + 1] =
      uint32_t(xenos::Endian::k8in32) | (size_dwords << 2);
}

void SetupResolve(RegisterFile& regs, TestMemory& memory, uint32_t rect_address,
                  uint32_t dest_address, bool clear, uint32_t clear_color) {
  regs[XE_GPU_REG_RB_MODECONTROL] = uint32_t(xenos::EdramMode::kCopy);
  memory.WriteBEFloat(rect_address + 0, 0.0f);
  memory.WriteBEFloat(rect_address + 4, 0.0f);
  memory.WriteBEFloat(rect_address + 8, 1280.0f);
  memory.WriteBEFloat(rect_address + 12, 0.0f);
  memory.WriteBEFloat(rect_address + 16, 1280.0f);
  memory.WriteBEFloat(rect_address + 20, 720.0f);
  SetVertexFetch(regs, 0, rect_address, 6);
  // copy_src_select 0, sample 0, clears, copy command raw (0).
  regs[XE_GPU_REG_RB_COPY_CONTROL] = (clear ? (1u << 8) : 0);
  regs[XE_GPU_REG_RB_COPY_DEST_BASE] = dest_address;
  regs[XE_GPU_REG_RB_COPY_DEST_PITCH] = 1280 | (720u << 16);
  regs[XE_GPU_REG_RB_COPY_DEST_INFO] =
      uint32_t(xenos::Endian128::k8in32) | (uint32_t(xenos::ColorFormat::k_8_8_8_8) << 7);
  regs[XE_GPU_REG_RB_COLOR_CLEAR] = clear_color;
}

bool CheckPixel(const std::vector<uint8_t>& rgba, uint32_t w, uint32_t x, uint32_t y,
                const uint8_t expected[4], int tolerance, const char* what) {
  const uint8_t* p = &rgba[(size_t(y) * w + x) * 4];
  bool ok = true;
  for (int c = 0; c < 4; ++c) {
    if (std::abs(int(p[c]) - int(expected[c])) > tolerance) ok = false;
  }
  std::printf("  %-28s (%4u,%4u) = %3u %3u %3u %3u, want %3u %3u %3u %3u: %s\n", what, x, y, p[0],
              p[1], p[2], p[3], expected[0], expected[1], expected[2], expected[3],
              ok ? "ok" : "WRONG");
  return ok;
}

}  // namespace

int main(int argc, char** argv) {
  std::filesystem::path out_dir = argc > 1 ? argv[1] : ".";
  std::filesystem::create_directories(out_dir);
  uint32_t scale = argc > 2 ? uint32_t(std::atoi(argv[2])) : 1;

  auto render_interface = plume::CreateVulkanInterface();
  if (!render_interface) {
    std::printf("no Vulkan\n");
    return 1;
  }
  auto device = render_interface->createDevice();
  auto queue = device->createCommandQueue(plume::RenderCommandListType::DIRECT);
  auto compiler = CreateShaderCompiler();
  TestMemory memory;
  NativeRenderer renderer(device.get(), queue.get(), compiler.get(), &memory, scale);
  memory.renderer = &renderer;
  if (!renderer.Initialize()) {
    std::printf("renderer initialization failed\n");
    return 1;
  }
  bool ok = true;

  // Shaders: position (float4) + color (8888) + uv (float2), stride 7.
  std::unique_ptr<Shader> vs;
  {
    ShaderBuilder b;
    b.AddCf(CfExec(1, 6, 0b010101, true));
    b.AddInstr(VFetch(1, 0, 0, 0, /*k_32_32_32_32_FLOAT*/ 38, 7, 0, true));
    b.AddInstr(VFetch(2, 0, 0, 0, /*k_8_8_8_8*/ 6, 7, 4, true));
    b.AddInstr(VFetch(3, 0, 0, 0, /*k_32_32_FLOAT*/ 37, 7, 5, true));
    b.AddInstr(Alu(/*kMax*/ 2, 62, 0xF, true, R(1), R(1)));
    b.AddInstr(Alu(/*kMax*/ 2, 0, 0xF, true, R(2), R(2)));
    b.AddInstr(Alu(/*kMax*/ 2, 1, 0xF, true, R(3), R(3)));
    vs = MakeShader(xenos::ShaderType::kVertex, b.Build(), 0x1111);
  }
  std::unique_ptr<Shader> ps_color;
  {
    ShaderBuilder b;
    b.AddCf(CfExec(1, 1, 0, true));
    b.AddInstr(Alu(/*kMul*/ 1, 0, 0xF, true, R(0), C(0)));
    ps_color = MakeShader(xenos::ShaderType::kPixel, b.Build(), 0x2222);
  }
  std::unique_ptr<Shader> ps_texture;
  {
    ShaderBuilder b;
    b.AddCf(CfExec(1, 2, 0b01, true));
    b.AddInstr(TFetch2D(2, 1, 0));
    b.AddInstr(Alu(/*kMul*/ 1, 0, 0xF, true, R(2), R(0)));
    ps_texture = MakeShader(xenos::ShaderType::kPixel, b.Build(), 0x3333);
  }

  auto regs = std::make_unique<RegisterFile>();
  const uint32_t kVertices = 0x00100000;
  const uint32_t kRect = 0x00200000;
  const uint32_t kFrontbuffer = 0x01000000;
  const uint32_t kTexture = 0x00400000;

  // Frame 1: clear to dark blue via a resolve-clear, draw a triangle (red,
  // green, blue corners) tinted by c0 = 1, resolve to the frontbuffer.
  auto write_vertex = [&](uint32_t i, float x, float y, uint32_t rgba, float u, float v) {
    uint32_t a = kVertices + i * 28;
    memory.WriteBEFloat(a, x);
    memory.WriteBEFloat(a + 4, y);
    memory.WriteBEFloat(a + 8, 0.5f);
    memory.WriteBEFloat(a + 12, 1.0f);
    memory.WriteBE32(a + 16, rgba);
    memory.WriteBEFloat(a + 20, u);
    memory.WriteBEFloat(a + 24, v);
  };
  // k_8_8_8_8 vertex color: X in the low byte after the swap.
  write_vertex(0, -0.5f, -0.5f, 0xFF0000FF, 0.0f, 1.0f);  // red, bottom left
  write_vertex(1, 0.5f, -0.5f, 0xFF00FF00, 1.0f, 1.0f);   // green, bottom right
  write_vertex(2, 0.0f, 0.5f, 0xFFFF0000, 0.5f, 0.0f);    // blue, top

  SetupBaseState(*regs);
  SetupResolve(*regs, memory, kRect, kFrontbuffer, true, 0xFF400000);  // clear: A=FF B=40 G=0 R=0
  ok &= renderer.Resolve(*regs);  // clear only matters; copies the (empty) target too

  SetupBaseState(*regs);
  SetVertexFetch(*regs, 0, kVertices, 3 * 7);
  for (int i = 0; i < 4; ++i) SetFloat(*regs, XE_GPU_REG_SHADER_CONSTANT_256_X + i, 1.0f);
  ok &= renderer.Draw(*regs, vs.get(), ps_color.get(), xenos::PrimitiveType::kTriangleList, 3,
                      nullptr);

  SetupBaseState(*regs);
  SetupResolve(*regs, memory, kRect, kFrontbuffer, false, 0);
  ok &= renderer.Resolve(*regs);

  uint32_t fb_width = 0, fb_height = 0;
  plume::RenderTexture* fb = renderer.GetFrontbuffer(kFrontbuffer, &fb_width, &fb_height);
  std::vector<uint8_t> rgba;
  if (!fb || !renderer.ReadbackTexture(fb, fb_width, fb_height, plume::RenderFormat::R8G8B8A8_UNORM,
                                       rgba)) {
    std::printf("frame 1: no frontbuffer\n");
    return 1;
  }
  WritePpm(out_dir / "frame1_triangle.ppm", rgba, fb_width, fb_height);
  std::printf("frame 1 (triangle, %ux%u):\n", fb_width, fb_height);
  {
    const uint8_t bg[4] = {0, 0, 0x40, 0xFF};
    ok &= CheckPixel(rgba, fb_width, 10 * scale, 10 * scale, bg, 1, "background");
    // Centroid of the triangle: roughly equal mix.
    const uint8_t mid[4] = {85, 85, 85, 255};
    ok &= CheckPixel(rgba, fb_width, 640 * scale, 420 * scale, mid, 12, "triangle centre");
    const uint8_t red[4] = {255, 0, 0, 255};
    ok &= CheckPixel(rgba, fb_width, 345 * scale, 532 * scale, red, 40, "near red corner");
  }

  // Frame 2: textured quad (triangle strip) with a 64x64 tiled checkerboard
  // texture, point-sampled.
  {
    // 64x64 k_8_8_8_8 tiled, white/orange 8x8 checks.
    for (uint32_t y = 0; y < 64; ++y) {
      for (uint32_t x = 0; x < 64; ++x) {
        bool white = ((x / 8) + (y / 8)) & 1;
        uint32_t texel = white ? 0xFFFFFFFF : 0xFF0080FF;  // A B G R (R=FF G=80 B=0)
        uint32_t offset = uint32_t(rex::graphics::texture_util::GetTiledOffset2D(
            int32_t(x), int32_t(y), 64, 2));
        memory.WriteBE32(kTexture + offset, texel);
      }
    }
    write_vertex(0, -1.0f, 1.0f, 0xFFFFFFFF, 0.0f, 0.0f);
    write_vertex(1, 1.0f, 1.0f, 0xFFFFFFFF, 1.0f, 0.0f);
    write_vertex(2, -1.0f, -1.0f, 0xFFFFFFFF, 0.0f, 1.0f);
    write_vertex(3, 1.0f, -1.0f, 0xFFFFFFFF, 1.0f, 1.0f);
    SetupBaseState(*regs);
    SetVertexFetch(*regs, 0, kVertices, 4 * 7);
    // Texture fetch constant 0: 2D, k_8_8_8_8, tiled, pitch 64/32 = 2,
    // swizzle xyzw, point filtering, repeat.
    xenos::xe_gpu_texture_fetch_t tf = {};
    tf.type = xenos::FetchConstantType::kTexture;
    tf.pitch = 2;
    tf.tiled = 1;
    tf.format = xenos::TextureFormat::k_8_8_8_8;
    tf.endianness = xenos::Endian::k8in32;
    tf.base_address = kTexture >> 12;
    tf.size_2d.width = 63;
    tf.size_2d.height = 63;
    tf.swizzle = 0 | (1 << 3) | (2 << 6) | (3 << 9);
    tf.mag_filter = xenos::TextureFilter::kPoint;
    tf.min_filter = xenos::TextureFilter::kPoint;
    tf.mip_filter = xenos::TextureFilter::kBaseMap;
    tf.dimension = xenos::DataDimension::k2DOrStacked;
    std::memcpy(&(*regs)[XE_GPU_REG_SHADER_CONSTANT_FETCH_00_0 + 6 * 1], &tf, sizeof(tf));
    // Vertex fetch 0 and texture fetch 0 overlap in the register file
    // (texture fetch n = dwords 6n..6n+5); use texture fetch constant 1.
    ok &= true;
    ShaderBuilder b;
    b.AddCf(CfExec(1, 2, 0b01, true));
    b.AddInstr(TFetch2D(2, 1, 1));
    b.AddInstr(Alu(/*kMul*/ 1, 0, 0xF, true, R(2), R(0)));
    ps_texture = MakeShader(xenos::ShaderType::kPixel, b.Build(), 0x4444);
    ok &= renderer.Draw(*regs, vs.get(), ps_texture.get(), xenos::PrimitiveType::kTriangleStrip, 4,
                        nullptr);
    SetupBaseState(*regs);
    SetupResolve(*regs, memory, kRect, kFrontbuffer, false, 0);
    ok &= renderer.Resolve(*regs);
    fb = renderer.GetFrontbuffer(kFrontbuffer, &fb_width, &fb_height);
    renderer.ReadbackTexture(fb, fb_width, fb_height, plume::RenderFormat::R8G8B8A8_UNORM, rgba);
    WritePpm(out_dir / "frame2_texture.ppm", rgba, fb_width, fb_height);
    std::printf("frame 2 (textured quad):\n");
    const uint8_t orange[4] = {255, 128, 0, 255};
    const uint8_t white[4] = {255, 255, 255, 255};
    // Texel (0,0) is orange; texel (8,0) is white. 1280/64 = 20 px per texel.
    ok &= CheckPixel(rgba, fb_width, 5 * scale, 5 * scale, orange, 2, "texel (0,0)");
    ok &= CheckPixel(rgba, fb_width, (8 * 20 + 5) * scale, 5 * scale, white, 2, "texel (8,0)");
    ok &= CheckPixel(rgba, fb_width, (8 * 20 + 5) * scale, (720 - 5) * scale, orange, 2,
                     "texel (8,63)");
  }

  // Frame 3: point sprites, 3 points of size 64 px, additive blend.
  {
    write_vertex(0, -0.5f, 0.0f, 0xFF0000FF, 0.0f, 0.0f);
    write_vertex(1, 0.0f, 0.0f, 0xFF00FF00, 0.0f, 0.0f);
    write_vertex(2, 0.5f, 0.0f, 0xFFFF0000, 0.0f, 0.0f);
    SetupBaseState(*regs);
    SetupResolve(*regs, memory, kRect, kFrontbuffer, true, 0xFF000000);
    renderer.Resolve(*regs);
    SetupBaseState(*regs);
    SetVertexFetch(*regs, 0, kVertices, 3 * 7);
    for (int i = 0; i < 4; ++i) SetFloat(*regs, XE_GPU_REG_SHADER_CONSTANT_256_X + i, 1.0f);
    // Half size 32 px in 12.4 fixed point; min 0, max 256 px radius.
    (*regs)[XE_GPU_REG_PA_SU_POINT_SIZE] = (32u * 16) | ((32u * 16) << 16);
    (*regs)[XE_GPU_REG_PA_SU_POINT_MINMAX] = 0 | ((256u * 16) << 16);
    (*regs)[XE_GPU_REG_RB_BLENDCONTROL0] = 0x00010001 | (1u << 8) | (1u << 24);  // one, one
    ok &= renderer.Draw(*regs, vs.get(), ps_color.get(), xenos::PrimitiveType::kPointList, 3,
                        nullptr);
    SetupBaseState(*regs);
    SetupResolve(*regs, memory, kRect, kFrontbuffer, false, 0);
    ok &= renderer.Resolve(*regs);
    fb = renderer.GetFrontbuffer(kFrontbuffer, &fb_width, &fb_height);
    renderer.ReadbackTexture(fb, fb_width, fb_height, plume::RenderFormat::R8G8B8A8_UNORM, rgba);
    WritePpm(out_dir / "frame3_points.ppm", rgba, fb_width, fb_height);
    std::printf("frame 3 (point sprites):\n");
    const uint8_t red[4] = {255, 0, 0, 255};
    const uint8_t green[4] = {0, 255, 0, 255};
    const uint8_t black[4] = {0, 0, 0, 255};
    ok &= CheckPixel(rgba, fb_width, 320 * scale, 360 * scale, red, 2, "red point centre");
    ok &= CheckPixel(rgba, fb_width, 640 * scale, 380 * scale, green, 2, "green point, 20px down");
    ok &= CheckPixel(rgba, fb_width, 640 * scale, 400 * scale, black, 2, "outside green point");
  }

  // Frame 4: indexed draw (16-bit big-endian indices) of a quad list.
  {
    write_vertex(0, -0.25f, 0.25f, 0xFF00FFFF, 0.0f, 0.0f);   // yellow
    write_vertex(1, 0.25f, 0.25f, 0xFF00FFFF, 0.0f, 0.0f);
    write_vertex(2, 0.25f, -0.25f, 0xFF00FFFF, 0.0f, 0.0f);
    write_vertex(3, -0.25f, -0.25f, 0xFF00FFFF, 0.0f, 0.0f);
    const uint32_t kIndices = 0x00300000;
    const uint16_t indices[4] = {3, 2, 1, 0};
    for (int i = 0; i < 4; ++i) {
      memory.data()[kIndices + i * 2] = uint8_t(indices[i] >> 8);
      memory.data()[kIndices + i * 2 + 1] = uint8_t(indices[i]);
    }
    SetupBaseState(*regs);
    SetupResolve(*regs, memory, kRect, kFrontbuffer, true, 0xFF000000);
    renderer.Resolve(*regs);
    SetupBaseState(*regs);
    SetVertexFetch(*regs, 0, kVertices, 4 * 7);
    for (int i = 0; i < 4; ++i) SetFloat(*regs, XE_GPU_REG_SHADER_CONSTANT_256_X + i, 1.0f);
    NativeRenderer::IndexInfo index_info{xenos::IndexFormat::kInt16, xenos::Endian::k8in16,
                                         kIndices};
    ok &= renderer.Draw(*regs, vs.get(), ps_color.get(), xenos::PrimitiveType::kQuadList, 4,
                        &index_info);
    SetupBaseState(*regs);
    SetupResolve(*regs, memory, kRect, kFrontbuffer, false, 0);
    ok &= renderer.Resolve(*regs);
    fb = renderer.GetFrontbuffer(kFrontbuffer, &fb_width, &fb_height);
    renderer.ReadbackTexture(fb, fb_width, fb_height, plume::RenderFormat::R8G8B8A8_UNORM, rgba);
    WritePpm(out_dir / "frame4_indexed_quad.ppm", rgba, fb_width, fb_height);
    std::printf("frame 4 (indexed quad list):\n");
    const uint8_t yellow[4] = {255, 255, 0, 255};
    const uint8_t black[4] = {0, 0, 0, 255};
    ok &= CheckPixel(rgba, fb_width, 640 * scale, 360 * scale, yellow, 2, "quad centre");
    ok &= CheckPixel(rgba, fb_width, 470 * scale, 360 * scale, black, 2, "left of quad");
  }

  // Frame 5: the draw state that is compiled into pixel shaders. A 4x3 grid of
  // quads, each with its own state, on dark blue.
  {
    SetupBaseState(*regs);
    SetupResolve(*regs, memory, kRect, kFrontbuffer, true, 0xFF400000);
    renderer.Resolve(*regs);
    std::unique_ptr<Shader> ps_rcp;
    {
      // (1 / 0) * 0 + c0 is c0 on the Xenos.
      ShaderBuilder b;
      b.AddCf(CfExec(1, 2, 0, true));
      b.AddInstr(Alu(/*kMax*/ 2, 5, 0, false, C(1), C(1), C(1), /*kRcp*/ 19, 4, 0xF));
      b.AddInstr(Alu(/*kMad*/ 11, 0, 0xF, true, R(4), C(1), C(0)));
      ps_rcp = MakeShader(xenos::ShaderType::kPixel, b.Build(), 0x5555);
    }
    std::unique_ptr<Shader> ps_param_gen;
    {
      ShaderBuilder b;
      b.AddCf(CfExec(1, 1, 0, true));
      b.AddInstr(Alu(/*kMul*/ 1, 0, 0xF, true, R(1), C(0)));
      ps_param_gen = MakeShader(xenos::ShaderType::kPixel, b.Build(), 0x6666);
    }
    struct Case {
      const char* what;
      uint32_t swizzle;
      int exp_adjust;
      uint32_t alpha_control;  // RB_COLORCONTROL
      uint32_t vertex_color;
      Shader* pixel_shader;
      uint8_t expected[4];
    };
    auto swizzle = [](uint32_t x, uint32_t y, uint32_t z, uint32_t w) {
      return x | (y << 3) | (z << 6) | (w << 9);
    };
    const uint32_t kXyzw = swizzle(0, 1, 2, 3);
    Shader* texture = ps_texture.get();
    // The texel is (255, 128, 0, 255); an alpha test compares with 0.5.
    const Case cases[] = {
        {"swizzle zyxw", swizzle(2, 1, 0, 3), 0, 0, 0xFFFFFFFF, texture, {0, 128, 255, 255}},
        {"swizzle xyz1", swizzle(0, 1, 2, 5), 0, 0, 0xFFFFFFFF, texture, {255, 128, 0, 255}},
        {"swizzle zyx1", swizzle(2, 1, 0, 5), 0, 0, 0xFFFFFFFF, texture, {0, 128, 255, 255}},
        {"swizzle xxx1", swizzle(0, 0, 0, 5), 0, 0, 0xFFFFFFFF, texture, {255, 255, 255, 255}},
        {"swizzle xxxx", swizzle(0, 0, 0, 0), 0, 0, 0xFFFFFFFF, texture, {255, 255, 255, 255}},
        {"swizzle 000x", swizzle(4, 4, 4, 0), 0, 0, 0xFFFFFFFF, texture, {0, 0, 0, 255}},
        {"swizzle yxzw (general)", swizzle(1, 0, 2, 3), 0, 0, 0xFFFFFFFF, texture,
         {128, 255, 0, 255}},
        {"exponent -1 (general)", kXyzw, -1, 0, 0xFFFFFFFF, texture, {128, 64, 0, 128}},
        {"alpha > 0.5, fails", kXyzw, 0, 4 | 8, 0x40FFFFFF, texture, {0, 0, 64, 255}},
        {"alpha > 0.5, passes", kXyzw, 0, 4 | 8, 0xFFFFFFFF, texture, {255, 128, 0, 255}},
        {"1 / 0 * 0 + c0", kXyzw, 0, 0, 0xFFFFFFFF, ps_rcp.get(), {51, 102, 153, 255}},
        {"pixel position", kXyzw, 0, 0, 0xFFFFFFFF, ps_param_gen.get(), {223, 212, 0, 0}},
    };
    for (uint32_t i = 0; i < 12; ++i) {
      const Case& c = cases[i];
      float x0 = -1.0f + float(i % 4) * 0.5f, y0 = 1.0f - float(i / 4) * (2.0f / 3.0f);
      float x1 = x0 + 0.5f, y1 = y0 - 2.0f / 3.0f;
      // The first (orange) texel only. Its own vertices: they are read when the
      // frame is submitted.
      uint32_t first = 16 + i * 4;
      write_vertex(first + 0, x0, y0, c.vertex_color, 0.0f, 0.0f);
      write_vertex(first + 1, x1, y0, c.vertex_color, 0.01f, 0.0f);
      write_vertex(first + 2, x0, y1, c.vertex_color, 0.0f, 0.01f);
      write_vertex(first + 3, x1, y1, c.vertex_color, 0.01f, 0.01f);
      SetupBaseState(*regs);
      SetVertexFetch(*regs, 0, kVertices + first * 28, 4 * 7);
      xenos::xe_gpu_texture_fetch_t tf = {};
      tf.type = xenos::FetchConstantType::kTexture;
      tf.pitch = 2;
      tf.tiled = 1;
      tf.format = xenos::TextureFormat::k_8_8_8_8;
      tf.endianness = xenos::Endian::k8in32;
      tf.base_address = kTexture >> 12;
      tf.size_2d.width = 63;
      tf.size_2d.height = 63;
      tf.swizzle = c.swizzle;
      tf.exp_adjust = c.exp_adjust;
      tf.mag_filter = xenos::TextureFilter::kPoint;
      tf.min_filter = xenos::TextureFilter::kPoint;
      tf.mip_filter = xenos::TextureFilter::kBaseMap;
      tf.dimension = xenos::DataDimension::k2DOrStacked;
      std::memcpy(&(*regs)[XE_GPU_REG_SHADER_CONSTANT_FETCH_00_0 + 6 * 1], &tf, sizeof(tf));
      (*regs)[XE_GPU_REG_RB_COLORCONTROL] = c.alpha_control;
      SetFloat(*regs, XE_GPU_REG_RB_ALPHA_REF, 0.5f);
      if (c.pixel_shader == ps_param_gen.get()) {
        (*regs)[XE_GPU_REG_VGT_DRAW_INITIATOR] = uint32_t(xenos::PrimitiveType::kTriangleStrip);
        (*regs)[XE_GPU_REG_PA_SU_SC_MODE_CNTL] = 1u << 2;  // clockwise is the front
        // In register 1, over the vertex color. Red x / 1280, green y / 720.
        (*regs)[XE_GPU_REG_SQ_PROGRAM_CNTL] |= 1u << 18;
        (*regs)[XE_GPU_REG_SQ_CONTEXT_MISC] = 1u << 8;
        SetFloat(*regs, XE_GPU_REG_SHADER_CONSTANT_256_X, 1.0f / 1280.0f);
        SetFloat(*regs, XE_GPU_REG_SHADER_CONSTANT_256_X + 1, 1.0f / 720.0f);
      } else {
        const float c0[4] = {0.2f, 0.4f, 0.6f, 1.0f};
        for (int j = 0; j < 4; ++j) {
          SetFloat(*regs, XE_GPU_REG_SHADER_CONSTANT_256_X + j, c0[j]);
        }
      }
      ok &= renderer.Draw(*regs, vs.get(), c.pixel_shader, xenos::PrimitiveType::kTriangleStrip, 4,
                          nullptr);
    }
    SetupBaseState(*regs);
    SetupResolve(*regs, memory, kRect, kFrontbuffer, false, 0);
    ok &= renderer.Resolve(*regs);
    fb = renderer.GetFrontbuffer(kFrontbuffer, &fb_width, &fb_height);
    renderer.ReadbackTexture(fb, fb_width, fb_height, plume::RenderFormat::R8G8B8A8_UNORM, rgba);
    WritePpm(out_dir / "frame5_state.ppm", rgba, fb_width, fb_height);
    std::printf("frame 5 (state in pixel shaders):\n");
    for (uint32_t i = 0; i < 12; ++i) {
      ok &= CheckPixel(rgba, fb_width, (i % 4 * 320 + 160) * scale, (i / 4 * 240 + 120) * scale,
                       cases[i].expected, 2, cases[i].what);
    }
  }

  const auto& s = renderer.stats();
  std::printf("stats: %u draws, %u skipped, %u resolves, %u pipelines, %u shaders, %u textures, %llu bytes uploaded\n",
              s.draws, s.draws_skipped, s.resolves, s.pipelines_created, s.shaders_compiled,
              s.textures_uploaded, (unsigned long long)s.bytes_uploaded);
  renderer.Shutdown();
  std::printf("%s\n", ok ? "ALL OK" : "SOME CHECKS FAILED");
  return ok ? 0 : 1;
}
