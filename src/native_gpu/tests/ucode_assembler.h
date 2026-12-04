// Tiny Xenos microcode assembler for the native renderer's tests. Encodes the
// same bit layouts as the SDK's ucode.h (whose fields are private).

#pragma once

#include <cstdint>
#include <cstring>
#include <vector>

namespace bbr::native_gpu::test {

enum : uint32_t {
  kCfNop = 0,
  kCfExec = 1,
  kCfExecEnd = 2,
  kCfCondExec = 3,
  kCfLoopStart = 7,
  kCfLoopEnd = 8,
  kCfCondJmp = 11,
  kCfAlloc = 12,
};

// Swizzle helpers: ALU source swizzles are stored relative to the identity.
inline uint32_t AluSwizzle(uint32_t x, uint32_t y, uint32_t z, uint32_t w) {
  uint32_t c[4] = {x, y, z, w};
  uint32_t s = 0;
  for (uint32_t i = 0; i < 4; ++i) {
    s |= ((c[i] - i) & 3) << (i * 2);
  }
  return s;
}
constexpr uint32_t kSwzIdentity = 0;

struct Cf {
  uint32_t dword_0 = 0;
  uint32_t dword_1 = 0;  // 16 bits
};

inline Cf CfExec(uint32_t address, uint32_t count, uint32_t sequence, bool end) {
  Cf cf;
  cf.dword_0 = (address & 0xFFF) | ((count & 7) << 12) | ((sequence & 0xFFF) << 16);
  // is_predicate_clean = 1 (bit 9 of word 1), opcode bits 12-15.
  cf.dword_1 = (1u << 9) | ((end ? kCfExecEnd : kCfExec) << 12);
  return cf;
}

inline Cf CfCondExec(uint32_t address, uint32_t count, uint32_t sequence, uint32_t bool_index,
                     bool condition) {
  Cf cf;
  cf.dword_0 = (address & 0xFFF) | ((count & 7) << 12) | ((sequence & 0xFFF) << 16);
  // bool_address (8 bits) at word 1 bits 2-9, condition bit 10.
  cf.dword_1 = ((bool_index & 0xFF) << 2) | (uint32_t(condition) << 10) | (kCfCondExec << 12);
  return cf;
}

// alloc_type: 1 position, 2 interpolators / colors.
inline Cf CfAlloc(uint32_t size, uint32_t alloc_type) {
  Cf cf;
  cf.dword_0 = size & 7;
  cf.dword_1 = ((alloc_type & 3) << 9) | (kCfAlloc << 12);
  return cf;
}

inline Cf CfNop() { return Cf{}; }

struct Instr {
  uint32_t dwords[3] = {};
};

// Vertex fetch: dst = format(fetch_constant)[src.component * stride + offset].
inline Instr VFetch(uint32_t dst_reg, uint32_t src_reg, uint32_t src_component,
                    uint32_t fetch_constant, uint32_t format, uint32_t stride_dwords,
                    int32_t offset_dwords, bool normalized, uint32_t dst_swizzle = 0x688,
                    bool is_signed = false) {
  // Default dst swizzle 0x688: x y z w as 3-bit selectors 0 1 2 3.
  Instr i;
  uint32_t const_index = fetch_constant / 3;
  uint32_t const_sel = fetch_constant % 3;
  i.dwords[0] = 0 /*kVertexFetch*/ | ((src_reg & 63) << 5) | ((dst_reg & 63) << 12) |
                (1u << 19) /*must_be_one*/ | ((const_index & 31) << 20) |
                ((const_sel & 3) << 25) | ((src_component & 3) << 30);
  i.dwords[1] = (dst_swizzle & 0xFFF) | (uint32_t(is_signed) << 12) |
                (uint32_t(!normalized) << 13) | ((format & 63) << 16);
  i.dwords[2] = (stride_dwords & 0xFF) | ((uint32_t(offset_dwords) & 0x7FFFFF) << 8);
  return i;
}
constexpr uint32_t kDstSwzXYZW = (0u) | (1u << 3) | (2u << 6) | (3u << 9);

// Texture fetch 2D: dst = tex(fetch_constant, src.xy).
inline Instr TFetch2D(uint32_t dst_reg, uint32_t src_reg, uint32_t fetch_constant) {
  Instr i;
  uint32_t src_swizzle = 0 | (1u << 2) | (2u << 4);  // x y z
  i.dwords[0] = 1 /*kTextureFetch*/ | ((src_reg & 63) << 5) | ((dst_reg & 63) << 12) |
                (1u << 19) /*fetch_valid_only*/ | ((fetch_constant & 31) << 20) |
                ((src_swizzle & 63) << 26);
  // dst swizzle xyzw; filters 3 = use fetch constant (kUseFetchConst), aniso 7 = use fetch const.
  i.dwords[1] = kDstSwzXYZW | (3u << 12) | (3u << 14) | (3u << 16) | (7u << 18) |
                (3u << 24) | (3u << 26) | (1u << 28) /*use_comp_lod*/;
  i.dwords[2] = (1u << 14);  // dimension 2D (bits 14-15)
  return i;
}

struct AluSrc {
  bool is_temp = true;
  uint32_t reg = 0;
  uint32_t swizzle = kSwzIdentity;
  bool negate = false;
};

inline AluSrc R(uint32_t reg, uint32_t swizzle = kSwzIdentity, bool negate = false) {
  return AluSrc{true, reg, swizzle, negate};
}
inline AluSrc C(uint32_t reg, uint32_t swizzle = kSwzIdentity, bool negate = false) {
  return AluSrc{false, reg, swizzle, negate};
}

// Vector op with the scalar unit idle (retain_prev, no writes).
inline Instr Alu(uint32_t vector_opcode, uint32_t dest, uint32_t write_mask, bool export_data,
                 AluSrc s1, AluSrc s2, AluSrc s3 = AluSrc{}, uint32_t scalar_opcode = 50,
                 uint32_t scalar_dest = 0, uint32_t scalar_write_mask = 0) {
  Instr i;
  i.dwords[0] = (dest & 63) | ((scalar_dest & 63) << 8) | (uint32_t(export_data) << 15) |
                ((write_mask & 15) << 16) | ((scalar_write_mask & 15) << 20) |
                ((scalar_opcode & 63) << 26);
  i.dwords[1] = (s3.swizzle & 0xFF) | ((s2.swizzle & 0xFF) << 8) | ((s1.swizzle & 0xFF) << 16) |
                (uint32_t(s3.negate) << 24) | (uint32_t(s2.negate) << 25) |
                (uint32_t(s1.negate) << 26);
  i.dwords[2] = (s3.reg & 0xFF) | ((s2.reg & 0xFF) << 8) | ((s1.reg & 0xFF) << 16) |
                ((vector_opcode & 31) << 24) | (uint32_t(s3.is_temp) << 29) |
                (uint32_t(s2.is_temp) << 30) | (uint32_t(s1.is_temp) << 31);
  return i;
}

// Builds a shader: control flow (padded to pairs) followed by instructions.
// Instruction addresses in CF are slot indices from the start of the shader.
class ShaderBuilder {
 public:
  void AddCf(const Cf& cf) { cfs_.push_back(cf); }
  uint32_t AddInstr(const Instr& i) {
    instrs_.push_back(i);
    return uint32_t(instrs_.size() - 1);
  }
  // Slot index of the first instruction given the CF count.
  uint32_t FirstInstrSlot() const { return uint32_t((cfs_.size() + 1) / 2); }
  std::vector<uint32_t> Build() const {
    std::vector<Cf> cfs = cfs_;
    if (cfs.size() & 1) {
      cfs.push_back(CfNop());
    }
    std::vector<uint32_t> out;
    for (size_t i = 0; i < cfs.size(); i += 2) {
      const Cf& a = cfs[i];
      const Cf& b = cfs[i + 1];
      out.push_back(a.dword_0);
      out.push_back((a.dword_1 & 0xFFFF) | (b.dword_0 << 16));
      out.push_back((b.dword_0 >> 16) | (b.dword_1 << 16));
    }
    for (const Instr& i : instrs_) {
      out.insert(out.end(), i.dwords, i.dwords + 3);
    }
    return out;
  }

 private:
  std::vector<Cf> cfs_;
  std::vector<Instr> instrs_;
};

}  // namespace bbr::native_gpu::test
