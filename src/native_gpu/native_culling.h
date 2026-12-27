// Boom Boom Rocket native renderer: where a draw ends up on the screen, worked
// out on the CPU.
//
// The game sends its whole city every frame, and most of it is behind the
// camera or beside the view. Nearly all of its vertex shaders compute the
// position as a linear function of one vertex attribute (a matrix times the
// position). For those, the box around the vertices of a draw, or of a piece of
// it, is enough to tell that none of its triangles can be visible.
#pragma once

#include <cstdint>
#include <vector>

#include <rex/graphics/pipeline/shader/shader.h>
#include <rex/graphics/register_file.h>

namespace bbr::native_gpu {

// The vertex attribute a position is computed from: 1 to 4 floats, or half
// floats.
struct PositionAttribute {
  uint32_t fetch_constant = 0;
  uint32_t stride = 0;  // dwords
  int32_t offset = 0;   // dwords
  uint32_t components = 0;
  bool half_floats = false;

  uint32_t size() const { return half_floats ? (components + 1) / 2 : components; }  // dwords
};

// A position as the guest vertex shader exports it, for the constants of one
// draw: position[i] = rows[i][0..3] * attribute + rows[i][4].
struct LinearPosition {
  PositionAttribute attribute;
  float rows[4][5] = {};

  void Transform(const float attribute_value[4], float position_out[4]) const;
};

// The part of a vertex shader that its position depends on.
class PositionProgram {
 public:
  // The shader must have been analyzed.
  explicit PositionProgram(rex::graphics::Shader& vertex_shader);

  // False if the position isn't a linear function of one attribute (loops,
  // skinning, predicates and so on).
  bool Evaluate(const rex::graphics::RegisterFile& regs, LinearPosition* out) const;

 private:
  friend class PositionProgramBuilder;
  struct Op {
    enum class Type : uint8_t {
      kAlu,
      kFetch,
      kUnknown,  // writes things that can't be known (predicated, a texture fetch)
    };
    Type type = Type::kUnknown;
    // Runs only if a boolean constant has this value.
    bool conditional = false;
    bool condition = false;
    uint32_t bool_constant = 0;
    rex::graphics::ParsedAluInstruction alu;
    rex::graphics::ParsedVertexFetchInstruction fetch;
    rex::graphics::InstructionResult results[2];
  };
  // Drops what the position doesn't depend on.
  void RemoveUnused();

  std::vector<Op> ops_;
  bool supported_ = true;
};

// A box around attribute values.
struct AttributeBounds {
  float min[4] = {};
  float max[4] = {};
};

// The sides of the host's view volume as functions of the attribute, for one
// draw. The guest position must be in clip space (not divided by W). ndc_scale
// and ndc_offset are what the vertex shader applies to it.
class ViewVolume {
 public:
  ViewVolume(const LinearPosition& position, const float ndc_scale[3], const float ndc_offset[3],
             bool depth_clip);

  // Whether everything in the box is outside one of the sides.
  bool IsOutside(const AttributeBounds& bounds) const;

 private:
  uint32_t side_count_ = 0;
  float sides_[6][5];  // negative is outside
};

}  // namespace bbr::native_gpu
