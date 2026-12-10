#include "graphics/shader/recompiler/backend/spirv/SpirvEmitter.h"

#include "common/assert.h"
#include "graphics/shader/recompiler/backend/spirv/spirvEmitterInternal.h"
#include "graphics/shader/recompiler/ir/ShaderIR.h"

#include <cstdio>
#include <cstdlib>

namespace Libs::Graphics::ShaderRecompiler::Spirv {

namespace {

[[noreturn]] void Fail(const IR::Program& program, const char* reason) {
	EXIT("SPIR-V validation failed: hash=0x%016" PRIx64 " stage=%u reason=%s\n",
	     program.shader_hash, static_cast<unsigned>(program.stage), reason);
	std::abort();
}

} // namespace

std::vector<uint32_t> EmitProgram(IR::Program& program, ShaderStageInputInfo input_info,
                                  IR::PushData::Window push_data, const Profile& profile,
                                  bool emit_debug_info) {
	using namespace Emitter;

	if (!program.srt_plan_complete || !program.resource_tracking_complete ||
	    !program.shader_info_complete) {
		Fail(program, "SPIR-V emitter requires a fully planned native shader program");
	}
	IR::ValidateProgram(program);
	program.bindings = {};
	EmitterState state(program, input_info, profile);
	state.push_data = push_data;
	if (emit_debug_info) {
		char name[64];
		std::snprintf(name, sizeof(name), "rdna2-%016" PRIx64 "-block-byte-pc-plus-one",
		              program.shader_hash);
		state.debug_source = state.builder.AddString(name);
		state.builder.EnableNames();
	}
	const auto* workgroup = ShaderWorkgroupInput(program.stage, input_info);
	state.lane_count =
	    workgroup != nullptr && program.wave_size == 64u && workgroup->host_subgroup_size == 32u
	        ? 2u
	        : 1u;
	DefineModule(state);
	EmitProgram(state);
	state.builder.AddEntryPoint(ExecutionModelForStage(state.program.stage), state.main_func,
	                            "main", state.interface_variables);
	if (state.mesh_task_func != 0) {
		// ArnaSX: the split geometry shader's guest code. It shares the module's execution modes
		// except the mesh outputs, and none of the mesh outputs is in its interface.
		constexpr spv::ExecutionMode mesh_only[] = {
		    spv::ExecutionModeOutputVertices, spv::ExecutionModeOutputPrimitivesEXT,
		    spv::ExecutionModeOutputPoints, spv::ExecutionModeOutputLinesEXT,
		    spv::ExecutionModeOutputTrianglesEXT};
		state.builder.CopyExecutionModes(state.main_func, state.mesh_task_func, mesh_only);
		state.builder.AddEntryPoint(spv::ExecutionModelTaskEXT, state.mesh_task_func, "main_task",
		                            state.interface_variables, spv::StorageClassOutput);
		state.builder.AddName(state.mesh_task_func, "main_task");
	}

	return state.builder.Build();
}

namespace {

// A copy of the module without the entry point of `model`, its function, its execution modes and
// names, and, with drop_outputs, every Output variable with its names and decorations. Empty if
// the module has no such entry point.
std::vector<uint32_t> WithoutEntryPoint(std::span<const uint32_t> spirv, uint32_t model,
                                        bool drop_outputs) {
	constexpr uint32_t OpName            = 5;
	constexpr uint32_t OpEntryPoint      = 15;
	constexpr uint32_t OpExecutionMode   = 16;
	constexpr uint32_t OpFunction        = 54;
	constexpr uint32_t OpFunctionEnd     = 56;
	constexpr uint32_t OpVariable        = 59;
	constexpr uint32_t OpDecorate        = 71;
	constexpr uint32_t OpExecutionModeId = 331;
	constexpr uint32_t OpDecorateId      = 332;
	constexpr uint32_t OpDecorateString  = 5632;
	constexpr uint32_t StorageOutput     = 3;
	if (spirv.size() < 5 || spirv[0] != 0x07230203u) {
		return {};
	}
	const auto        words = [&](size_t offset) { return spirv[offset] >> 16u; };
	const auto        op    = [&](size_t offset) { return spirv[offset] & 0xffffu; };
	std::vector<bool> dropped(spirv[3], false);
	uint32_t          function = 0;
	for (size_t offset = 5; offset < spirv.size(); offset += words(offset)) {
		if (words(offset) == 0 || offset + words(offset) > spirv.size()) {
			return {};
		}
		if (op(offset) == OpEntryPoint && spirv[offset + 1] == model) {
			function = spirv[offset + 2];
		} else if (drop_outputs && op(offset) == OpVariable && spirv[offset + 3] == StorageOutput &&
		           spirv[offset + 2] < dropped.size()) {
			dropped[spirv[offset + 2]] = true;
		}
	}
	if (function == 0 || function >= dropped.size()) {
		return {};
	}
	dropped[function] = true;
	std::vector<uint32_t> result(spirv.begin(), spirv.begin() + 5);
	result.reserve(spirv.size());
	bool in_function = false;
	for (size_t offset = 5; offset < spirv.size(); offset += words(offset)) {
		const auto code   = op(offset);
		const auto target = words(offset) > 1u ? spirv[offset + 1] : 0u;
		bool       keep   = !in_function;
		switch (code) {
			case OpEntryPoint: keep = target != model; break;
			case OpExecutionMode:
			case OpExecutionModeId:
			case OpName:
			case OpDecorate:
			case OpDecorateId:
			case OpDecorateString: keep = target >= dropped.size() || !dropped[target]; break;
			case OpVariable: keep = !dropped[spirv[offset + 2]]; break;
			case OpFunction:
				in_function = spirv[offset + 2] == function;
				keep        = !in_function;
				break;
			default: break;
		}
		if (keep) {
			result.insert(result.end(), spirv.begin() + static_cast<ptrdiff_t>(offset),
			              spirv.begin() + static_cast<ptrdiff_t>(offset + words(offset)));
		}
		if (code == OpFunctionEnd) {
			in_function = false;
		}
	}
	return result;
}

} // namespace

std::vector<uint32_t> TaskStageModule(std::span<const uint32_t> spirv) {
	return WithoutEntryPoint(spirv, spv::ExecutionModelMeshEXT, true);
}

std::vector<uint32_t> MeshStageModule(std::span<const uint32_t> spirv) {
	return WithoutEntryPoint(spirv, spv::ExecutionModelTaskEXT, false);
}

} // namespace Libs::Graphics::ShaderRecompiler::Spirv
