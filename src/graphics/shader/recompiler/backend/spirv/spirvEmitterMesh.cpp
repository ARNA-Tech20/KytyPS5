#include "graphics/shader/recompiler/backend/spirv/spirvEmitterInstructions.h"

#include <algorithm>
#include <tuple>
#include <utility>

namespace Libs::Graphics::ShaderRecompiler::Spirv::Emitter {
namespace {

uint32_t MeshArray(EmitterState& state, spv::StorageClass storage, uint32_t type, uint32_t count) {
	const auto array = state.builder.Type(spv::OpTypeArray, type, ConstantU32(state, count));
	return state.builder.DefineGlobalVariable(TypePointer(state, storage, array), storage);
}

uint32_t MeshElement(EmitterState& state, uint32_t variable, spv::StorageClass storage,
                     uint32_t type, uint32_t index) {
	const auto pointer = state.builder.AllocateId();
	state.builder.AddFunction(spv::OpAccessChain, TypePointer(state, storage, type), pointer,
	                          variable, index);
	return pointer;
}

uint32_t MeshLoad(EmitterState& state, uint32_t variable, spv::StorageClass storage, uint32_t type,
                  uint32_t index) {
	const auto pointer = MeshElement(state, variable, storage, type, index);
	const auto value   = state.builder.AllocateId();
	state.builder.AddFunction(spv::OpLoad, type, value, pointer);
	return value;
}

uint32_t MeshOutputType(EmitterState& state, IR::StageOutputKind kind) {
	switch (kind) {
		case IR::StageOutputKind::Layer: return TypeU32(state);
		case IR::StageOutputKind::ClipDistance:
		case IR::StageOutputKind::CullDistance: return TypeF32(state);
		case IR::StageOutputKind::Position:
		case IR::StageOutputKind::Parameter: return TypeF32Vector(state, 4);
		default: EXIT("unsupported mesh output kind=%u\n", static_cast<uint32_t>(kind));
	}
}

uint32_t MeshPrimitiveType(EmitterState& state) {
	const auto size = state.input_info.vertex->mesh.output_primitive_size;
	return size == 1u ? TypeU32(state) : TypeU32Vector(state, size);
}

// ArnaSX: lays out the payload that carries a split geometry shader's exports from the task
// stage to the mesh stage, if the host has room for it: the request, each vertex export per
// lane, each primitive export per lane, then Layer per vertex.
void DefineMeshSplit(EmitterState& state) {
	const auto& mesh    = state.input_info.vertex->mesh;
	const auto& profile = state.profile;
	const auto  threads =
	    mesh.threads_num[0] * std::max(mesh.threads_num[1], 1u) * std::max(mesh.threads_num[2], 1u);
	// The logical lanes EmitLocalInvocationIndex numbers, and the host invocations holding them.
	const auto            lanes = state.lane_count == 2 ? (threads + 63u) / 64u * 64u : threads;
	const auto            invocations     = lanes / state.lane_count;
	const auto            vertex_lanes    = std::min(lanes, mesh.max_vertices);
	const auto            primitive_lanes = std::min(lanes, mesh.max_primitives);
	std::vector<uint32_t> bases(state.outputs.size(), UINT32_MAX);
	uint32_t              dwords            = 2;
	uint32_t              vertex_components = 0;
	bool                  layer             = false;
	for (size_t i = 0; i < state.outputs.size(); i++) {
		const auto kind = state.outputs[i].kind;
		if (kind == IR::StageOutputKind::Layer) {
			// ArnaSX: the AMD driver crashes (null read) compiling a geometry shader that writes
			// Layer, in both stages, whatever the declaration order. Such a shader stays whole,
			// and --geometry-task skips its draws (PrepareDrawRenderState).
			return;
		}
		const auto components =
		    kind == IR::StageOutputKind::Position || kind == IR::StageOutputKind::Parameter ? 4u
		                                                                                    : 1u;
		bases[i] = dwords;
		dwords += components * vertex_lanes;
		vertex_components += components;
	}
	std::array<uint32_t, 2> primitive_base {dwords, 0};
	dwords += primitive_lanes;
	if (mesh.output_primitive_id) {
		primitive_base[1] = dwords;
		dwords += primitive_lanes;
	}
	const auto layer_base = dwords;
	if (layer) {
		dwords += vertex_lanes;
	}
	const uint64_t payload = uint64_t {dwords} * 4u;
	const uint64_t shared  = uint64_t {mesh.lds_size_dwords} * 4u + 8u +
	                        (layer ? uint64_t {mesh.max_vertices} * 4u : 0u);
	const uint64_t output =
	    uint64_t {vertex_components} * 4u * mesh.max_vertices +
	    uint64_t {mesh.max_primitives} * (4u * mesh.output_primitive_size + 4u +
	                                      (mesh.output_primitive_id ? 4u : 0u) + (layer ? 4u : 0u));
	if (profile.task_payload_bytes == 0 || payload > profile.task_payload_bytes ||
	    shared > profile.task_shared_bytes ||
	    payload + shared > profile.task_payload_and_shared_bytes ||
	    invocations > profile.task_invocations ||
	    payload + shared > profile.mesh_payload_and_shared_bytes ||
	    payload + output > profile.mesh_payload_and_output_bytes) {
		return;
	}
	state.mesh_split_dwords          = dwords;
	state.mesh_split_vertex_lanes    = vertex_lanes;
	state.mesh_split_primitive_lanes = primitive_lanes;
	state.mesh_split_layer_base      = layer_base;
	state.mesh_split_primitive_base  = primitive_base;
	state.mesh_split_output_base     = std::move(bases);
	const auto array =
	    state.builder.Type(spv::OpTypeArray, TypeU32(state), ConstantU32(state, dwords));
	state.mesh_split_payload = state.builder.DefineGlobalVariable(
	    TypePointer(state, spv::StorageClassTaskPayloadWorkgroupEXT, array),
	    spv::StorageClassTaskPayloadWorkgroupEXT);
	state.builder.AddName(state.mesh_split_payload, "split_payload");
}

} // namespace

void DefineMeshOutputs(EmitterState& state, uint32_t clip_distance_count,
                       uint32_t cull_distance_count) {
	const auto& mesh = state.input_info.vertex->mesh;
	// ArnaSX: the primitive indices come first among the outputs, as GLSL compilers emit them.
	state.mesh_primitives =
	    MeshArray(state, spv::StorageClassOutput, MeshPrimitiveType(state), mesh.max_primitives);
	state.interface_variables.push_back(state.mesh_primitives);
	constexpr spv::BuiltIn indices[] = {spv::BuiltInPrimitivePointIndicesEXT,
	                                    spv::BuiltInPrimitiveLineIndicesEXT,
	                                    spv::BuiltInPrimitiveTriangleIndicesEXT};
	state.builder.AddAnnotation(spv::OpDecorate, state.mesh_primitives, spv::DecorationBuiltIn,
	                            indices[mesh.output_primitive_size - 1u]);
	for (auto& output: state.outputs) {
		const auto type = MeshOutputType(state, output.kind);
		const bool clip = output.kind == IR::StageOutputKind::ClipDistance;
		const bool cull = output.kind == IR::StageOutputKind::CullDistance;
		auto& variable = clip ? state.clip_distance_variable
		                 : cull ? state.cull_distance_variable : output.variable_id;
		if (variable == 0) {
			const auto element_type = clip || cull
			                              ? state.builder.Type(spv::OpTypeArray, type,
			                                                   ConstantU32(state, clip ? clip_distance_count
			                                                                           : cull_distance_count))
			                              : type;
			variable = MeshArray(state, spv::StorageClassOutput, element_type,
			                     output.kind == IR::StageOutputKind::Layer ? mesh.max_primitives
			                                                             : mesh.max_vertices);
			state.interface_variables.push_back(variable);
			state.builder.AddName(variable, output.debug_name.c_str());
			if (output.kind == IR::StageOutputKind::Parameter) {
				state.builder.AddAnnotation(spv::OpDecorate, variable,
				                            spv::DecorationLocation, output.location);
			} else {
				const auto builtin = clip ? spv::BuiltInClipDistance
				                     : cull ? spv::BuiltInCullDistance
				                     : output.kind == IR::StageOutputKind::Layer ? spv::BuiltInLayer
				                                                                 : spv::BuiltInPosition;
				state.builder.AddAnnotation(spv::OpDecorate, variable, spv::DecorationBuiltIn, builtin);
			}
			if (output.kind == IR::StageOutputKind::Layer) {
				state.builder.AddAnnotation(spv::OpDecorate, variable, spv::DecorationPerPrimitiveEXT);
			}
		}
		output.variable_id = variable;
		// Only Layer is read by another invocation, through the primitive's provoking vertex.
		const bool shared = output.kind == IR::StageOutputKind::Layer;
		output.mesh_data_variable =
		    MeshArray(state, shared ? spv::StorageClassWorkgroup : spv::StorageClassPrivate, type,
		              shared ? mesh.max_vertices : state.lane_count);
	}
	state.mesh_allocation = MeshArray(state, spv::StorageClassWorkgroup, TypeU32(state), 2);
	state.mesh_primitive_data[0] =
	    MeshArray(state, spv::StorageClassPrivate, TypeU32(state), state.lane_count);
	const auto per_primitive = [&](uint32_t type, spv::BuiltIn builtin) {
		const auto variable = MeshArray(state, spv::StorageClassOutput, type, mesh.max_primitives);
		state.interface_variables.push_back(variable);
		state.builder.AddAnnotation(spv::OpDecorate, variable, spv::DecorationBuiltIn, builtin);
		state.builder.AddAnnotation(spv::OpDecorate, variable, spv::DecorationPerPrimitiveEXT);
		return variable;
	};
	state.mesh_cull = per_primitive(TypeBool(state), spv::BuiltInCullPrimitiveEXT);
	if (mesh.output_primitive_id) {
		state.mesh_primitive_data[1] =
		    MeshArray(state, spv::StorageClassPrivate, TypeU32(state), state.lane_count);
		state.mesh_primitive_id = per_primitive(TypeI32(state), spv::BuiltInPrimitiveId);
	}
	// ArnaSX: an indirect draw's task shader already owns the payload.
	if (mesh.task_split && !state.input_info.vertex->indirect_draw) {
		DefineMeshSplit(state);
	}
}

uint32_t MeshOutputPointer(EmitterState& state, IR::StageOutputKind kind, uint32_t index) {
	const auto output = std::ranges::find_if(state.outputs, [=](const OutputBinding& binding) {
		return binding.kind == kind && binding.index == index;
	});
	if (output == state.outputs.end()) {
		EXIT("mesh export has no output binding: kind=%u index=%u\n", static_cast<uint32_t>(kind),
		     index);
	}
	const bool shared = kind == IR::StageOutputKind::Layer;
	return MeshElement(
	    state, output->mesh_data_variable,
	    shared ? spv::StorageClassWorkgroup : spv::StorageClassPrivate, MeshOutputType(state, kind),
	    shared ? EmitLocalInvocationIndex(state) : ConstantU32(state, state.lane_half));
}

uint32_t MeshPrimitivePointer(EmitterState& state, uint32_t component) {
	return MeshElement(state, state.mesh_primitive_data[component], spv::StorageClassPrivate, TypeU32(state),
	                   ConstantU32(state, state.lane_half));
}

void EmitMeshAllocate(ValueEmitContext& ctx, const IR::Inst& inst) {
	auto&      state = ctx.state;
	const auto first = state.builder.AllocateId();
	state.builder.AddFunction(spv::OpIEqual, TypeBool(state), first,
	                          EmitLocalInvocationIndex(state), ConstantU32(state, 0));
	EmitIfCondition(state, first, [&] {
		const auto allocation = ctx.Arg(inst, 0);
		for (uint32_t field = 0; field < 2; field++) {
			const auto value = state.builder.AllocateId();
			state.builder.AddFunction(spv::OpBitFieldUExtract, TypeU32(state), value, allocation,
			                          ConstantU32(state, field * 12u),
			                          ConstantU32(state, field == 0 ? 10u : 11u));
			const auto pointer =
			    MeshElement(state, state.mesh_allocation, spv::StorageClassWorkgroup,
			                TypeU32(state), ConstantU32(state, field));
			state.builder.AddFunction(spv::OpStore, pointer, value);
		}
	});
}

namespace {

// ArnaSX2: shared memory starts undefined. The guest's allocation request is stored by
// invocation 0 only, so that invocation clears the pair first: a group whose guest code sends
// no request then emits nothing instead of whatever the memory held.
void EmitMeshAllocationReset(EmitterState& state) {
	{
		// Guest thread 0 is the first lane of host invocation 0, as in EmitMeshAllocate.
		state.lane_half  = 0;
		const auto first = state.builder.AllocateId();
		state.builder.AddFunction(spv::OpIEqual, TypeBool(state), first,
		                          EmitLocalInvocationIndex(state), ConstantU32(state, 0));
		EmitIfCondition(state, first, [&] {
			for (uint32_t field = 0; field < 2; field++) {
				state.builder.AddFunction(
				    spv::OpStore,
				    MeshElement(state, state.mesh_allocation, spv::StorageClassWorkgroup,
				                TypeU32(state), ConstantU32(state, field)),
				    ConstantU32(state, 0));
			}
		});
	}
}

// The guest's request, held to the declared maxima: {vertices, primitives}.
std::pair<uint32_t, uint32_t> EmitMeshCounts(EmitterState& state) {
	// ArnaSX2: a count above the declared maximum is undefined behaviour for the host (the
	// output arrays have exactly that many elements), and some drivers answer it by losing the
	// device. The request has room for more than the maxima, so hold it to them.
	const auto& limits     = state.input_info.vertex->mesh;
	const auto  vertices   = EmitUMin32(
	     state,
	     MeshLoad(state, state.mesh_allocation, spv::StorageClassWorkgroup, TypeU32(state),
	              ConstantU32(state, 0)),
	     ConstantU32(state, limits.max_vertices));
	const auto requested_primitives = EmitUMin32(
	    state,
	    MeshLoad(state, state.mesh_allocation, spv::StorageClassWorkgroup, TypeU32(state),
	             ConstantU32(state, 1)),
	    ConstantU32(state, limits.max_primitives));
	// A primitive needs vertices to point at: with none emitted, none are drawn.
	const auto no_vertices = state.builder.AllocateId();
	state.builder.AddFunction(spv::OpIEqual, TypeBool(state), no_vertices, vertices,
	                          ConstantU32(state, 0));
	const auto primitives = state.builder.AllocateId();
	state.builder.AddFunction(spv::OpSelect, TypeU32(state), primitives, no_vertices,
	                          ConstantU32(state, 0), requested_primitives);
	return {vertices, primitives};
}

// Vulkan allocation and output stores from the per-lane exports, then the function's end.
void EmitMeshOutputs(EmitterState& state, uint32_t vertices, uint32_t primitives) {
	// The last vertex a primitive may name. Only read where primitives is not 0, so it cannot wrap.
	const auto last_vertex =
	    EmitBinaryU32(state, spv::OpISub, vertices, ConstantU32(state, 1));
	state.builder.AddFunction(spv::OpSetMeshOutputsEXT, vertices,
	                          primitives); // OpSetMeshOutputsEXT
	for (uint32_t half = 0; half < state.lane_count; half++) {
		state.lane_half      = half;
		const auto index     = EmitLocalInvocationIndex(state);
		const auto is_vertex = state.builder.AllocateId();
		state.builder.AddFunction(spv::OpULessThan, TypeBool(state), is_vertex, index, vertices);
		EmitIfCondition(state, is_vertex, [&] {
			for (const auto& output: state.outputs) {
				if (output.kind == IR::StageOutputKind::Layer) {
					continue;
				}
				const auto type  = MeshOutputType(state, output.kind);
				const auto value =
				    MeshLoad(state, output.mesh_data_variable, spv::StorageClassPrivate, type,
				             ConstantU32(state, half));
				uint32_t pointer;
				if (output.kind == IR::StageOutputKind::ClipDistance ||
				    output.kind == IR::StageOutputKind::CullDistance) {
					pointer = state.builder.AllocateId();
					state.builder.AddFunction(
					    spv::OpAccessChain, TypePointer(state, spv::StorageClassOutput, type), pointer,
					    output.variable_id, index, ConstantU32(state, output.index));
				} else {
					pointer = MeshElement(state, output.variable_id, spv::StorageClassOutput, type, index);
				}
				state.builder.AddFunction(spv::OpStore, pointer, value);
			}
		});
		const auto is_primitive = state.builder.AllocateId();
		state.builder.AddFunction(spv::OpULessThan, TypeBool(state), is_primitive, index,
		                          primitives);
		EmitIfCondition(state, is_primitive, [&] {
			const auto packed = MeshLoad(state, state.mesh_primitive_data[0], spv::StorageClassPrivate,
			                             TypeU32(state), ConstantU32(state, half));
			const auto size = state.input_info.vertex->mesh.output_primitive_size;
			const auto type = MeshPrimitiveType(state);
			uint32_t   vertex[3] {};
			for (uint32_t component = 0; component < size; component++) {
				const auto raw = state.builder.AllocateId();
				state.builder.AddFunction(
				    spv::OpBitFieldUExtract, TypeU32(state), raw, packed,
				    ConstantU32(state, component * 10u), ConstantU32(state, 9));
				// ArnaSX2: the field can name up to 511; keep it on a vertex that was emitted.
				vertex[component] = EmitUMin32(state, raw, last_vertex);
			}
			auto primitive = vertex[0];
			if (size > 1u) {
				primitive = state.builder.AllocateId();
				state.builder.AddFunction(spv::OpCompositeConstruct, type, primitive,
				                          std::span<const uint32_t>(vertex, size));
			}
			state.builder.AddFunction(
			    spv::OpStore,
			    MeshElement(state, state.mesh_primitives, spv::StorageClassOutput, type, index),
			    primitive);
			if (state.mesh_primitive_id) {
				const auto payload = MeshLoad(state, state.mesh_primitive_data[1], spv::StorageClassPrivate,
				                              TypeU32(state), ConstantU32(state, half));
				const auto id = state.builder.AllocateId();
				state.builder.AddFunction(spv::OpBitcast, TypeI32(state), id, payload);
				state.builder.AddFunction(spv::OpStore,
				                          MeshElement(state, state.mesh_primitive_id, spv::StorageClassOutput,
				                                      TypeI32(state), index), id);
			}
			const auto null_bit =
			    EmitBinaryU32(state, spv::OpBitwiseAnd, packed, ConstantU32(state, 0x80000000u));
			const auto culled = state.builder.AllocateId();
			state.builder.AddFunction(spv::OpINotEqual, TypeBool(state), culled, null_bit,
			                          ConstantU32(state, 0));
			state.builder.AddFunction(spv::OpStore,
			                          MeshElement(state, state.mesh_cull, spv::StorageClassOutput,
			                                      TypeBool(state), index),
			                          culled);
			for (const auto& output: state.outputs) {
				if (output.kind != IR::StageOutputKind::Layer) {
					continue;
				}
				const auto layer = MeshLoad(state, output.mesh_data_variable,
				                            spv::StorageClassWorkgroup, TypeU32(state),
				                            vertex[state.input_info.vertex->mesh.provoking_vertex]);
				const auto pointer = MeshElement(state, output.variable_id, spv::StorageClassOutput,
				                                 TypeU32(state), index);
				state.builder.AddFunction(spv::OpStore, pointer, layer);
			}
		});
	}
	state.lane_half = 0;
	state.builder.AddFunction(spv::OpReturn);
	state.builder.AddFunction(spv::OpFunctionEnd);
}

void EmitGuestCall(EmitterState& state) {
	state.builder.AddFunction(spv::OpFunctionCall, TypeVoid(state), state.builder.AllocateId(),
	                          state.mesh_guest_func);
}

uint32_t MeshOutputComponents(IR::StageOutputKind kind) {
	return kind == IR::StageOutputKind::Position || kind == IR::StageOutputKind::Parameter ? 4u
	                                                                                       : 1u;
}

uint32_t PayloadPointer(EmitterState& state, uint32_t index) {
	return MeshElement(state, state.mesh_split_payload, spv::StorageClassTaskPayloadWorkgroupEXT,
	                   TypeU32(state), index);
}

// Dword base + lane * stride + component of the split payload.
uint32_t PayloadIndex(EmitterState& state, uint32_t base, uint32_t lane, uint32_t stride,
                      uint32_t component) {
	const auto scaled =
	    stride == 1u ? lane : EmitBinaryU32(state, spv::OpIMul, lane, ConstantU32(state, stride));
	return EmitBinaryU32(state, spv::OpIAdd, scaled, ConstantU32(state, base + component));
}

uint32_t BitcastU32(EmitterState& state, uint32_t value) {
	const auto result = state.builder.AllocateId();
	state.builder.AddFunction(spv::OpBitcast, TypeU32(state), result, value);
	return result;
}

uint32_t BitcastF32(EmitterState& state, uint32_t value) {
	const auto result = state.builder.AllocateId();
	state.builder.AddFunction(spv::OpBitcast, TypeF32(state), result, value);
	return result;
}

// Task stage: each lane's exports and the request go to the payload for the mesh stage.
void EmitPayloadStores(EmitterState& state, uint32_t vertices, uint32_t primitives) {
	state.lane_half  = 0;
	const auto first = state.builder.AllocateId();
	state.builder.AddFunction(spv::OpIEqual, TypeBool(state), first,
	                          EmitLocalInvocationIndex(state), ConstantU32(state, 0));
	EmitIfCondition(state, first, [&] {
		state.builder.AddFunction(spv::OpStore, PayloadPointer(state, ConstantU32(state, 0)),
		                          vertices);
		state.builder.AddFunction(spv::OpStore, PayloadPointer(state, ConstantU32(state, 1)),
		                          primitives);
	});
	for (uint32_t half = 0; half < state.lane_count; half++) {
		state.lane_half      = half;
		const auto index     = EmitLocalInvocationIndex(state);
		const auto is_vertex = state.builder.AllocateId();
		state.builder.AddFunction(spv::OpULessThan, TypeBool(state), is_vertex, index,
		                          ConstantU32(state, state.mesh_split_vertex_lanes));
		EmitIfCondition(state, is_vertex, [&] {
			for (size_t i = 0; i < state.outputs.size(); i++) {
				const auto& output = state.outputs[i];
				if (output.kind == IR::StageOutputKind::Layer) {
					const auto layer = MeshLoad(state, output.mesh_data_variable,
					                            spv::StorageClassWorkgroup, TypeU32(state), index);
					state.builder.AddFunction(
					    spv::OpStore,
					    PayloadPointer(
					        state, PayloadIndex(state, state.mesh_split_layer_base, index, 1u, 0u)),
					    layer);
					continue;
				}
				const auto components = MeshOutputComponents(output.kind);
				const auto value =
				    MeshLoad(state, output.mesh_data_variable, spv::StorageClassPrivate,
				             MeshOutputType(state, output.kind), ConstantU32(state, half));
				for (uint32_t component = 0; component < components; component++) {
					auto scalar = value;
					if (components > 1u) {
						scalar = state.builder.AllocateId();
						state.builder.AddFunction(spv::OpCompositeExtract, TypeF32(state), scalar,
						                          value, component);
					}
					state.builder.AddFunction(
					    spv::OpStore,
					    PayloadPointer(state, PayloadIndex(state, state.mesh_split_output_base[i],
					                                       index, components, component)),
					    BitcastU32(state, scalar));
				}
			}
		});
		const auto is_primitive = state.builder.AllocateId();
		state.builder.AddFunction(spv::OpULessThan, TypeBool(state), is_primitive, index,
		                          ConstantU32(state, state.mesh_split_primitive_lanes));
		EmitIfCondition(state, is_primitive, [&] {
			for (uint32_t part = 0; part < 2u; part++) {
				if (state.mesh_primitive_data[part] == 0) {
					continue;
				}
				const auto data =
				    MeshLoad(state, state.mesh_primitive_data[part], spv::StorageClassPrivate,
				             TypeU32(state), ConstantU32(state, half));
				state.builder.AddFunction(
				    spv::OpStore,
				    PayloadPointer(state, PayloadIndex(state, state.mesh_split_primitive_base[part],
				                                       index, 1u, 0u)),
				    data);
			}
		});
	}
	state.lane_half = 0;
}

// Mesh stage of a split shader: the task stage's exports back into the per-lane storage the
// output stores read. Returns the request.
std::pair<uint32_t, uint32_t> EmitPayloadLoads(EmitterState& state) {
	bool layer = false;
	for (uint32_t half = 0; half < state.lane_count; half++) {
		state.lane_half      = half;
		const auto index     = EmitLocalInvocationIndex(state);
		const auto is_vertex = state.builder.AllocateId();
		state.builder.AddFunction(spv::OpULessThan, TypeBool(state), is_vertex, index,
		                          ConstantU32(state, state.mesh_split_vertex_lanes));
		EmitIfCondition(state, is_vertex, [&] {
			for (size_t i = 0; i < state.outputs.size(); i++) {
				const auto& output = state.outputs[i];
				if (output.kind == IR::StageOutputKind::Layer) {
					layer            = true;
					const auto value = state.builder.AllocateId();
					state.builder.AddFunction(
					    spv::OpLoad, TypeU32(state), value,
					    PayloadPointer(state, PayloadIndex(state, state.mesh_split_layer_base,
					                                       index, 1u, 0u)));
					state.builder.AddFunction(spv::OpStore,
					                          MeshElement(state, output.mesh_data_variable,
					                                      spv::StorageClassWorkgroup,
					                                      TypeU32(state), index),
					                          value);
					continue;
				}
				const auto components = MeshOutputComponents(output.kind);
				uint32_t   scalars[4] {};
				for (uint32_t component = 0; component < components; component++) {
					const auto raw = state.builder.AllocateId();
					state.builder.AddFunction(
					    spv::OpLoad, TypeU32(state), raw,
					    PayloadPointer(state, PayloadIndex(state, state.mesh_split_output_base[i],
					                                       index, components, component)));
					scalars[component] = BitcastF32(state, raw);
				}
				auto value = scalars[0];
				if (components > 1u) {
					value = state.builder.AllocateId();
					state.builder.AddFunction(spv::OpCompositeConstruct,
					                          MeshOutputType(state, output.kind), value,
					                          std::span<const uint32_t>(scalars, components));
				}
				state.builder.AddFunction(
				    spv::OpStore,
				    MeshElement(state, output.mesh_data_variable, spv::StorageClassPrivate,
				                MeshOutputType(state, output.kind), ConstantU32(state, half)),
				    value);
			}
		});
		const auto is_primitive = state.builder.AllocateId();
		state.builder.AddFunction(spv::OpULessThan, TypeBool(state), is_primitive, index,
		                          ConstantU32(state, state.mesh_split_primitive_lanes));
		EmitIfCondition(state, is_primitive, [&] {
			for (uint32_t part = 0; part < 2u; part++) {
				if (state.mesh_primitive_data[part] == 0) {
					continue;
				}
				const auto data = state.builder.AllocateId();
				state.builder.AddFunction(
				    spv::OpLoad, TypeU32(state), data,
				    PayloadPointer(state, PayloadIndex(state, state.mesh_split_primitive_base[part],
				                                       index, 1u, 0u)));
				state.builder.AddFunction(spv::OpStore,
				                          MeshElement(state, state.mesh_primitive_data[part],
				                                      spv::StorageClassPrivate, TypeU32(state),
				                                      ConstantU32(state, half)),
				                          data);
			}
		});
	}
	state.lane_half = 0;
	if (layer) {
		// A primitive's Layer comes from its provoking vertex, which another invocation loaded.
		EmitBarrier(state);
	}
	const auto vertices   = state.builder.AllocateId();
	const auto primitives = state.builder.AllocateId();
	state.builder.AddFunction(spv::OpLoad, TypeU32(state), vertices,
	                          PayloadPointer(state, ConstantU32(state, 0)));
	state.builder.AddFunction(spv::OpLoad, TypeU32(state), primitives,
	                          PayloadPointer(state, ConstantU32(state, 1)));
	return {vertices, primitives};
}

} // namespace

void EmitMeshEntryPoint(EmitterState& state) {
	state.builder.AddFunction(spv::OpFunction, TypeVoid(state), state.main_func,
	                          spv::FunctionControlMaskNone, TypeFunction(state));
	EmitLabel(state, state.builder.AllocateId());
	uint32_t vertices   = 0;
	uint32_t primitives = 0;
	if (state.mesh_split_payload != 0) {
		// ArnaSX: the guest code ran in the task stage (EmitMeshTaskEntryPoint).
		std::tie(vertices, primitives) = EmitPayloadLoads(state);
	} else {
		EmitMeshAllocationReset(state);
		EmitGuestCall(state);
		// All guest waves finish before the uniform Vulkan allocation and output stores.
		EmitBarrier(state);
		std::tie(vertices, primitives) = EmitMeshCounts(state);
	}
	EmitMeshOutputs(state, vertices, primitives);
}

// ArnaSX: the guest code of a split geometry shader. Some drivers lose the device running the
// guest code and large outputs in one mesh workgroup; the task stage runs it as compute work and
// hands the exports to a mesh workgroup that only stores them.
void EmitMeshTaskEntryPoint(EmitterState& state) {
	state.builder.AddFunction(spv::OpFunction, TypeVoid(state), state.mesh_task_func,
	                          spv::FunctionControlMaskNone, TypeFunction(state));
	EmitLabel(state, state.builder.AllocateId());
	EmitMeshAllocationReset(state);
	EmitGuestCall(state);
	EmitBarrier(state);
	const auto [vertices, primitives] = EmitMeshCounts(state);
	EmitPayloadStores(state, vertices, primitives);
	// A group with no vertices launches no mesh workgroup. The count is uniform: every
	// invocation read it after the barrier.
	const auto none = state.builder.AllocateId();
	state.builder.AddFunction(spv::OpIEqual, TypeBool(state), none, vertices,
	                          ConstantU32(state, 0));
	const auto groups = state.builder.AllocateId();
	state.builder.AddFunction(spv::OpSelect, TypeU32(state), groups, none, ConstantU32(state, 0),
	                          ConstantU32(state, 1));
	state.builder.AddFunction(spv::OpEmitMeshTasksEXT, groups, ConstantU32(state, 1),
	                          ConstantU32(state, 1), state.mesh_split_payload);
	state.builder.AddFunction(spv::OpFunctionEnd);
}

} // namespace Libs::Graphics::ShaderRecompiler::Spirv::Emitter
