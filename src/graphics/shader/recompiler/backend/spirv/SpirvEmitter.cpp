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

} // namespace Libs::Graphics::ShaderRecompiler::Spirv
