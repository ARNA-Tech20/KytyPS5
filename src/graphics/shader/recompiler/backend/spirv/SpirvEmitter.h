#ifndef EMULATOR_INCLUDE_EMULATOR_GRAPHICS_SHADER_RECOMPILER_SPIRVEMITTER_H_
#define EMULATOR_INCLUDE_EMULATOR_GRAPHICS_SHADER_RECOMPILER_SPIRVEMITTER_H_

#include "common/common.h"
#include "common/stringUtils.h"
#include "graphics/shader/recompiler/ir/ShaderIR.h"

#include <span>
#include <vector>

namespace Libs::Graphics::ShaderRecompiler::Spirv {

// Host device capabilities and user options that change the emitted SPIR-V. Built once per device.
struct Profile {
	bool maintenance8         = false; // Dynamic texel offsets on image samples.
	bool native_float_min_max = false; // NMin/NMax give the guest's NaN and signed-zero results.
	// OpReadClockKHR Device tick in picoseconds; 0 without shaderDeviceClock.
	uint32_t device_clock_period_ps = 0;
	// Storage buffer elements past the descriptor range, to the byte, read zero and drop writes.
	bool robust_buffer_access = false;
	// 8 and 8_8 sRGB textures sample through sRGB views; without one the shader decodes them.
	bool r8_srgb_views   = false;
	bool r8g8_srgb_views = false;
	// Native float ops: NaN, signed-zero and denormal results may differ from the guest.
	bool relaxed_float = false;
	// Ray queries: recognized traversal loops trace the dispatch's host TLAS.
	bool ray_query = false;
	// ArnaSX: host limits for a geometry shader whose guest code runs in the task stage
	// (ShaderMeshInputInfo::task_split). With task_payload_bytes 0 it stays in the mesh stage.
	uint32_t task_payload_bytes            = 0;
	uint32_t task_shared_bytes             = 0;
	uint32_t task_payload_and_shared_bytes = 0;
	uint32_t task_invocations              = 0;
	uint32_t mesh_payload_and_shared_bytes = 0;
	uint32_t mesh_payload_and_output_bytes = 0;
};

inline constexpr Profile DefaultProfile {};

// Resets and writes backend IDs and descriptor indices; do not emit the same program concurrently.
std::vector<uint32_t> EmitProgram(IR::Program& program, ShaderStageInputInfo input_info,
                                  IR::PushData::Window push_data       = {},
                                  const Profile&       profile         = DefaultProfile,
                                  bool                 emit_debug_info = false);

// ArnaSX: a split geometry shader's stages as modules of their own. Built-in decorations apply
// across a module, so a driver compiling one stage must not see the other's: the task stage has
// no mesh entry point and no Output variable, the mesh stage no task entry point. Empty if the
// module has no such entry point.
std::vector<uint32_t> TaskStageModule(std::span<const uint32_t> spirv);
// The mesh stage of a split geometry shader: the module without main_task.
std::vector<uint32_t> MeshStageModule(std::span<const uint32_t> spirv);

} // namespace Libs::Graphics::ShaderRecompiler::Spirv

#endif /* EMULATOR_INCLUDE_EMULATOR_GRAPHICS_SHADER_RECOMPILER_SPIRVEMITTER_H_ */
