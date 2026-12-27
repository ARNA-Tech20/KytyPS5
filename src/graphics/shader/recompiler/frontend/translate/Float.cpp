#include "graphics/shader/recompiler/frontend/translate/Translator.h"

#include <array>
#include <bit>
#include <limits>
#include <utility>

namespace Libs::Graphics::ShaderRecompiler::Frontend {

void Translator::PackedFloat16(const Decoder::Instruction& inst, IR::ValueOpcode opcode,
                               bool accumulator, bool quiet_snan) {
	const auto translate_lane = [&](bool high) {
		const auto lhs = ReadF16LaneAsF32(inst.src0, high);
		const auto rhs = ReadF16LaneAsF32(inst.src1, high);
		IR::F32    result;
		if (accumulator) {
			result = IR::F32(ir.Emit(opcode, {lhs, rhs, ReadF16LaneAsF32(inst.dst, high)}));
		} else if (inst.src_count == 3u) {
			result = IR::F32(ir.Emit(opcode, {lhs, rhs, ReadF16LaneAsF32(inst.src2, high)}));
		} else {
			result = IR::F32(ir.Emit(opcode, {lhs, rhs}));
		}
		return ApplyF32ResultModifiers(inst.dst, result);
	};
	auto raw    = DestinationOperand(inst);
	raw.omod    = 0u;
	raw.clamp   = false;
	auto result = PackHalf2x16(translate_lane(false), translate_lane(true));
	if (quiet_snan) {
		const auto quiet_snan_lane = [&](const Decoder::Operand& operand, bool high) {
			const auto bits     = ReadU16LaneAsU32(operand, high, false);
			const auto exponent = ir.BitwiseAnd(bits, IR::U32(IR::Value(0x7e00u)));
			const auto payload  = ir.BitwiseAnd(bits, IR::U32(IR::Value(0x01ffu)));
			const auto snan     = ir.LogicalAnd(ir.IEqual(exponent, IR::U32(IR::Value(0x7c00u))),
			                                    ir.INotEqual(payload, IR::U32(IR::Value(0u))));
			return std::pair {snan, ir.BitwiseOr(bits, IR::U32(IR::Value(0x0200u)))};
		};
		const auto override_lane = [&](bool high) {
			const auto [lhs_snan, lhs_quiet] = quiet_snan_lane(inst.src0, high);
			const auto [rhs_snan, rhs_quiet] = quiet_snan_lane(inst.src1, high);
			const auto normal = high ? ir.ShiftRightLogical(result, IR::U32(IR::Value(16u)))
			                         : ir.BitwiseAnd(result, IR::U32(IR::Value(0xffffu)));
			return ir.Select(lhs_snan, lhs_quiet, ir.Select(rhs_snan, rhs_quiet, normal));
		};
		result = PackU16Lanes(override_lane(false), override_lane(true));
	}
	WriteOperand(raw, result);
}

void Translator::Float16Unary(const Decoder::Instruction& inst, IR::ValueOpcode opcode,
                              bool invalid_negative) {
	const auto argument = ReadF16AsF32(inst.src0);
	auto       result   = IR::F32(ir.Emit(opcode, {argument}));
	if (!invalid_negative) {
		WriteF16(DestinationOperand(inst), result);
		return;
	}
	const auto negative =
	    IR::U1(ir.Emit(IR::ValueOpcode::FPOrdLessThan32, {argument, IR::Value::F32(0.0f)}));
	result             = ApplyF32ResultModifiers(inst.dst, result);
	const auto bits    = PackHalf2x16(result, IR::F32(IR::Value::F32(0.0f)));
	const auto invalid = IR::U32(IR::Value(inst.dst.clamp ? 0u : 0xfe00u));
	Write16Bits(DestinationOperand(inst), ir.Select(negative, invalid, bits));
}

void Translator::Float16Trig(const Decoder::Instruction& inst, IR::ValueOpcode opcode) {
	const auto argument = ReadF16AsF32(inst.src0);
	const auto magnitude =
	    ir.BitwiseAnd(ir.BitCastU32(argument), IR::U32(IR::Value(0x7fffffffu)));
	auto result = IR::F32(ir.Emit(opcode, {argument}));
	if (opcode == IR::ValueOpcode::FPSin) {
		const auto fraction = IR::F32(ir.Emit(IR::ValueOpcode::FPFract32, {argument}));
		const auto whole = IR::U1(
		    ir.Emit(IR::ValueOpcode::FPOrdEqual32, {fraction, IR::Value::F32(0.0f)}));
		const auto half = IR::U1(
		    ir.Emit(IR::ValueOpcode::FPOrdEqual32, {fraction, IR::Value::F32(0.5f)}));
		const auto nonzero = ir.INotEqual(magnitude, IR::U32(IR::Value(0u)));
		const auto cardinal = ir.LogicalOr(ir.LogicalAnd(whole, nonzero), half);
		result = IR::F32(ir.Emit(
		    IR::ValueOpcode::SelectF32, {cardinal, IR::Value::F32(0.0f), result}));
	} else {
		// The architectural quarter-cycle result is exactly zero. Evaluating cos(pi/2) with a
		// rounded F32 PI can otherwise produce a half-precision subnormal instead.
		const auto fraction = IR::F32(ir.Emit(IR::ValueOpcode::FPFract32, {argument}));
		const auto quarter = IR::U1(
		    ir.Emit(IR::ValueOpcode::FPOrdEqual32, {fraction, IR::Value::F32(0.25f)}));
		const auto three_quarters = IR::U1(
		    ir.Emit(IR::ValueOpcode::FPOrdEqual32, {fraction, IR::Value::F32(0.75f)}));
		result = IR::F32(
		    ir.Emit(IR::ValueOpcode::SelectF32,
		            {ir.LogicalOr(quarter, three_quarters), IR::Value::F32(0.0f), result}));
	}

	const auto infinite = ir.IEqual(magnitude, IR::U32(IR::Value(0x7f800000u)));
	result              = ApplyF32ResultModifiers(inst.dst, result);
	const auto bits    = PackHalf2x16(result, IR::F32(IR::Value::F32(0.0f)));
	const auto invalid = IR::U32(IR::Value(inst.dst.clamp ? 0u : 0xfe00u));
	Write16Bits(DestinationOperand(inst), ir.Select(infinite, invalid, bits));
}

void Translator::Float16Binary(const Decoder::Instruction& inst, IR::ValueOpcode opcode,
                               bool reverse) {
	const auto lhs = ReadF16AsF32(reverse ? inst.src1 : inst.src0);
	const auto rhs = ReadF16AsF32(reverse ? inst.src0 : inst.src1);
	WriteF16(DestinationOperand(inst), IR::F32(ir.Emit(opcode, {lhs, rhs})));
}

void Translator::Float16Ternary(const Decoder::Instruction& inst, IR::ValueOpcode opcode,
                                bool accumulator, bool mix) {
	std::array<IR::Value, 3> args;
	for (uint32_t index = 0; index < args.size(); index++) {
		const auto& operand = accumulator && index == 2u ? inst.dst : SourceAt(inst, index);
		args[index] = mix ? IR::Value(ReadMixF32(operand)) : IR::Value(ReadF16AsF32(operand));
	}
	WriteF16(DestinationOperand(inst), IR::F32(ir.Emit(opcode, {args[0], args[1], args[2]})));
}

void Translator::FloatUnary(const Decoder::Instruction& inst, IR::ValueOpcode opcode) {
	const auto type = IR::ArgTypeOf(opcode, 0);
	WriteOperand(DestinationOperand(inst), ir.Emit(opcode, {ReadOperand(inst.src0, type)}));
}

void Translator::V_FRACT(const Decoder::Instruction& inst, IR::Type type) {
	// x - floor(x) rounds to 1.0 for a tiny negative x; v_fract returns the largest value below
	// one instead. The ordered compare lets NaN through.
	const auto destination = DestinationOperand(inst);
	if (type == IR::Type::F64) {
		const auto result    = ir.Emit(IR::ValueOpcode::FPFract64, {ReadOperand(inst.src0, type)});
		const auto below_one = ir.Emit(IR::ValueOpcode::BitCastF64U64,
		                               {IR::Value(uint64_t {0x3fefffffffffffff})});
		const auto above     = ir.Emit(IR::ValueOpcode::FPOrdGreaterThan64, {result, below_one});
		WriteOperand(destination, ir.Emit(IR::ValueOpcode::SelectF64, {above, below_one, result}));
		return;
	}
	const bool half   = type == IR::Type::F16;
	const auto source = half ? ReadF16AsF32(inst.src0) : IR::F32(ReadOperand(inst.src0, type));
	const auto result = IR::F32(ir.Emit(IR::ValueOpcode::FPFract32, {source}));
	// Clamp in the destination precision: 0x3f7fe000 is the half 0x3bff.
	const auto below_one =
	    IR::F32(IR::Value::F32(std::bit_cast<float>(half ? 0x3f7fe000u : 0x3f7fffffu)));
	const auto above   = IR::U1(ir.Emit(IR::ValueOpcode::FPOrdGreaterThan32, {result, below_one}));
	const auto clamped = SelectF32(above, below_one, result);
	if (half) {
		WriteF16(destination, clamped);
	} else {
		WriteOperand(destination, clamped);
	}
}

void Translator::FloatBinary(const Decoder::Instruction& inst, IR::ValueOpcode opcode,
                             bool reverse) {
	std::array<IR::Value, 2> args;
	for (uint32_t index = 0; index < args.size(); index++) {
		const auto& operand = SourceAt(inst, reverse ? 1u - index : index);
		args[index]        = ReadOperand(operand, IR::ArgTypeOf(opcode, index));
	}
	WriteOperand(DestinationOperand(inst), ir.Emit(opcode, {args[0], args[1]}));
}

void Translator::FloatTernary(const Decoder::Instruction& inst, IR::ValueOpcode opcode,
                              bool accumulator, bool mix) {
	std::array<IR::Value, 3> args;
	for (uint32_t index = 0; index < args.size(); index++) {
		const auto& operand = accumulator && index == 2u ? inst.dst : SourceAt(inst, index);
		const auto type    = IR::ArgTypeOf(opcode, index);
		args[index]        = type == IR::Type::F32 && mix ? IR::Value(ReadMixF32(operand))
		                                                  : ReadOperand(operand, type);
	}
	WriteOperand(DestinationOperand(inst), ir.Emit(opcode, {args[0], args[1], args[2]}));
}

void Translator::V_FREXP_MANT_F32(const Decoder::Instruction& inst) {
	const auto bits = ReadU32(inst.src0);
	const auto exponent =
	    IR::U32(ir.Emit(IR::ValueOpcode::BitFieldUExtract, {bits, IR::Value(23u), IR::Value(8u)}));
	const auto mantissa = ir.BitwiseAnd(bits, IR::U32(IR::Value(0x007fffffu)));
	const auto sign     = ir.BitwiseAnd(bits, IR::U32(IR::Value(0x80000000u)));
	const auto base     = ir.BitwiseOr(sign, IR::U32(IR::Value(0x3f000000u)));
	const auto normal   = ir.BitwiseOr(base, mantissa);
	const auto msb      = IR::U32(ir.Emit(IR::ValueOpcode::FindUMsb32, {mantissa}));
	const auto shift    = ir.ISub(IR::U32(IR::Value(23u)), msb);
	const auto fraction =
	    ir.BitwiseAnd(ir.ShiftLeftLogical(mantissa, shift), IR::U32(IR::Value(0x007fffffu)));
	const auto subnormal = ir.BitwiseOr(base, fraction);
	const auto zero      = ir.IEqual(mantissa, IR::U32(IR::Value(0u)));
	const auto finite    = ir.Select(ir.INotEqual(exponent, IR::U32(IR::Value(0u))), normal,
	                                 ir.Select(zero, bits, subnormal));
	const auto result    = ir.Select(ir.IEqual(exponent, IR::U32(IR::Value(0xffu))), bits, finite);
	WriteOperand(DestinationOperand(inst), ir.BitCastF32(result));
}

void Translator::V_LDEXP_F16(const Decoder::Instruction& inst) {
	// Every half scaled by 2^48 or more overflows, and by 2^-48 or less rounds to zero.
	const auto exponent = ir.Emit(
	    IR::ValueOpcode::SMin32,
	    {ir.Emit(IR::ValueOpcode::SMax32,
	             {ReadU16AsU32(inst.src1, true), IR::Value(static_cast<uint32_t>(-48))}),
	     IR::Value(48u)});
	WriteF16(DestinationOperand(inst),
	         IR::F32(ir.Emit(IR::ValueOpcode::FPLdexp, {ReadF16AsF32(inst.src0), exponent})));
}

IR::F64 Translator::Float64Constant(uint64_t bits) {
	return IR::F64(ir.Emit(IR::ValueOpcode::BitCastF64U64, {IR::Value(bits)}));
}

// value * 2^exponent.
IR::F64 Translator::ScaleF64(IR::F64 value, IR::U32 exponent) {
	// Three steps cover the whole exponent range, denormals included.
	for (uint32_t step = 0; step < 3u; step++) {
		const auto part = IR::U32(ir.Emit(
		    IR::ValueOpcode::SMin32,
		    {ir.Emit(IR::ValueOpcode::SMax32,
		             {exponent, IR::Value(static_cast<uint32_t>(-1000))}),
		     IR::Value(1000u)}));
		const auto high = ir.ShiftLeftLogical(ir.IAdd(part, IR::U32(IR::Value(1023u))),
		                                      IR::U32(IR::Value(20u)));
		const auto power = ir.Emit(IR::ValueOpcode::BitCastF64U64,
		                           {ir.ConstructU64(IR::U32(IR::Value(0u)), high)});
		value    = IR::F64(ir.Emit(IR::ValueOpcode::FPMul64, {value, power}));
		exponent = ir.ISub(exponent, part);
	}
	return value;
}

void Translator::V_LDEXP_F64(const Decoder::Instruction& inst) {
	const auto value    = IR::F64(ReadOperand(inst.src0, IR::Type::F64));
	const auto exponent = ReadU32(inst.src1);
	WriteOperand(DestinationOperand(inst), ScaleF64(value, exponent));
}

// The part of 2 / PI that matters for an angle as large as the first source, 53 bits of it for
// each segment.
void Translator::V_TRIG_PREOP_F64(const Decoder::Instruction& inst) {
	static constexpr std::array<uint32_t, 38> TwoByPi = {
	    0xa2f9836eu, 0x4e441529u, 0xfc2757d1u, 0xf534ddc0u, 0xdb629599u, 0x3c439041u, 0xfe5163abu,
	    0xdebbc561u, 0xb7246e3au, 0x424dd2e0u, 0x06492eeau, 0x09d1921cu, 0xfe1deb1cu, 0xb129a73eu,
	    0xe88235f5u, 0x2ebb4484u, 0xe99c7026u, 0xb45f7e41u, 0x3991d639u, 0x835339f4u, 0x9c845f8bu,
	    0xbdf9283bu, 0x1ff897ffu, 0xde05980fu, 0xef2f118bu, 0x5a0a6d1fu, 0x6d367ecfu, 0x27cb09b7u,
	    0x4f463f66u, 0x9e5fea2du, 0x7527bac7u, 0xebe5f17bu, 0x3d0739f7u, 0x8a5292eau, 0x6bfb5fb1u,
	    0x1f8d5d08u, 0x56033046u, 0xfc7b6babu,
	};
	const auto imm   = [](uint32_t value) { return IR::U32(IR::Value(value)); };
	const auto angle = ExtractU64(
	    IR::U64(ir.Emit(IR::ValueOpcode::BitCastU64F64, {ReadOperand(inst.src0, IR::Type::F64)})));
	const auto exponent = IR::U32(
	    ir.Emit(IR::ValueOpcode::BitFieldUExtract, {angle[1], IR::Value(20u), IR::Value(11u)}));
	const auto segment = ir.BitwiseAnd(ReadU32(inst.src1), imm(31u));
	const auto extra =
	    IR::U32(ir.Emit(IR::ValueOpcode::SMax32, {ir.ISub(exponent, imm(1077u)), IR::Value(0u)}));
	const auto shift = ir.IAdd(ir.IMul(segment, imm(53u)), extra);
	const auto index = ir.ShiftRightLogical(shift, imm(5u));
	const auto bit   = ir.BitwiseAnd(shift, imm(31u));

	// Three words from the table, zero past its end.
	std::array<IR::U32, 3> words {imm(0u), imm(0u), imm(0u)};
	for (uint32_t i = 0; i + 2u < TwoByPi.size(); i++) {
		const auto here = ir.IEqual(index, imm(i));
		for (uint32_t word = 0; word < 3u; word++) {
			words[word] = ir.Select(here, imm(TwoByPi[i + word]), words[word]);
		}
	}
	const auto shifted = [&](IR::U32 high, IR::U32 low) {
		// A shift by 32 in two parts, which shifts by nothing when the bit is zero.
		const auto rest =
		    ir.ShiftRightLogical(ir.ShiftRightLogical(low, imm(1u)), ir.ISub(imm(31u), bit));
		return ir.BitwiseOr(ir.ShiftLeftLogical(high, bit), rest);
	};
	// Their first 53 bits: 32 and 21.
	const auto upper = ir.Emit(IR::ValueOpcode::ConvertF64U32, {shifted(words[0], words[1])});
	const auto lower = ir.Emit(IR::ValueOpcode::ConvertF64U32,
	                           {ir.ShiftRightLogical(shifted(words[1], words[2]), imm(11u))});
	const auto bits  = IR::F64(
        ir.Emit(IR::ValueOpcode::FPAdd64,
	             {ir.Emit(IR::ValueOpcode::FPMul64, {upper, Float64Constant(0x4140000000000000ull)}),
	              lower}));
	const auto bias = ir.Select(ir.ULessThan(imm(1967u), exponent), imm(128u - 53u), imm(0u - 53u));
	WriteOperand(DestinationOperand(inst), ScaleF64(bits, ir.ISub(bias, shift)));
}

void Translator::V_RSQ_F64(const Decoder::Instruction& inst) {
	const auto root =
	    ir.Emit(IR::ValueOpcode::FPSqrt64, {ReadOperand(inst.src0, IR::Type::F64)});
	WriteOperand(DestinationOperand(inst), ir.Emit(IR::ValueOpcode::FPRecip64, {root}));
}

void Translator::V_FREXP_F64(const Decoder::Instruction& inst, bool mantissa) {
	const auto imm    = [](uint32_t value) { return IR::U32(IR::Value(value)); };
	const auto source = IR::F64(ReadOperand(inst.src0, IR::Type::F64));
	const auto words  = [&](IR::Value value) {
		return ExtractU64(IR::U64(ir.Emit(IR::ValueOpcode::BitCastU64F64, {value})));
	};
	const auto exponent = [&](IR::U32 high) {
		return IR::U32(ir.Emit(IR::ValueOpcode::BitFieldUExtract,
		                       {high, IR::Value(20u), IR::Value(11u)}));
	};
	const auto bits = words(source);
	// Normalize denormals with 2^54.
	const auto scaled   = words(ir.Emit(IR::ValueOpcode::FPMul64,
	                                    {source, Float64Constant(0x4350000000000000ull)}));
	const auto denormal = ir.IEqual(exponent(bits[1]), imm(0u));
	const auto low      = ir.Select(denormal, scaled[0], bits[0]);
	const auto high     = ir.Select(denormal, scaled[1], bits[1]);
	// Zero, infinity and NaN have exponent 0 and are their own mantissa.
	const auto special = ir.LogicalOr(ir.IEqual(exponent(bits[1]), imm(0x7ffu)),
	                                  ir.IEqual(exponent(high), imm(0u)));
	if (!mantissa) {
		const auto value = ir.ISub(exponent(high), ir.Select(denormal, imm(1076u), imm(1022u)));
		WriteOperand(DestinationOperand(inst), ir.Select(special, imm(0u), value));
		return;
	}
	const auto fraction =
	    ir.BitwiseOr(ir.BitwiseAnd(high, imm(0x800fffffu)), imm(0x3fe00000u));
	const auto result = ir.ConstructU64(ir.Select(special, bits[0], low),
	                                    ir.Select(special, bits[1], fraction));
	WriteOperand(DestinationOperand(inst), ir.Emit(IR::ValueOpcode::BitCastF64U64, {result}));
}

void Translator::V_FREXP_F16(const Decoder::Instruction& inst, bool mantissa) {
	// Halves are normal numbers after the conversion to F32.
	const auto imm      = [](uint32_t value) { return IR::U32(IR::Value(value)); };
	const auto bits     = ir.BitCastU32(ReadF16AsF32(inst.src0));
	const auto exponent = IR::U32(ir.Emit(IR::ValueOpcode::BitFieldUExtract,
	                                      {bits, IR::Value(23u), IR::Value(8u)}));
	const auto special =
	    ir.LogicalOr(ir.IEqual(exponent, imm(0u)), ir.IEqual(exponent, imm(0xffu)));
	if (!mantissa) {
		Write16Bits(DestinationOperand(inst),
		            ir.Select(special, imm(0u), ir.ISub(exponent, imm(126u))));
		return;
	}
	const auto fraction =
	    ir.BitwiseOr(ir.BitwiseAnd(bits, imm(0x807fffffu)), imm(0x3f000000u));
	WriteF16(DestinationOperand(inst), ir.BitCastF32(ir.Select(special, bits, fraction)));
}

IR::F32 Translator::MulLegacy(IR::F32 lhs, IR::F32 rhs) {
	// Zero times anything is +0.
	const auto zero    = IR::F32(IR::Value::F32(0.0f));
	const auto is_zero = [&](IR::F32 value) {
		return IR::U1(ir.Emit(IR::ValueOpcode::FPOrdEqual32, {value, zero}));
	};
	return SelectF32(ir.LogicalOr(is_zero(lhs), is_zero(rhs)), zero,
	                 IR::F32(ir.Emit(IR::ValueOpcode::FPMul32, {lhs, rhs})));
}

void Translator::V_MUL_LEGACY(const Decoder::Instruction& inst, bool add, bool accumulator) {
	auto result = MulLegacy(IR::F32(ReadOperand(inst.src0, IR::Type::F32)),
	                        IR::F32(ReadOperand(inst.src1, IR::Type::F32)));
	if (add) {
		const auto addend =
		    accumulator ? ir.BitCastF32(ReadRawU32(PlainOperand(inst.dst)))
		                : IR::F32(ReadOperand(inst.src2, IR::Type::F32));
		result = IR::F32(ir.Emit(IR::ValueOpcode::FPAdd32, {result, addend}));
	}
	WriteOperand(DestinationOperand(inst), result);
}

void Translator::V_MULLIT_F32(const Decoder::Instruction& inst) {
	const auto lowest = IR::F32(IR::Value::F32(-std::numeric_limits<float>::max()));
	const auto s1     = IR::F32(ReadOperand(inst.src1, IR::Type::F32));
	const auto s2     = IR::F32(ReadOperand(inst.src2, IR::Type::F32));
	// Unordered compares also catch NaN.
	const auto invalid = ir.LogicalOr(
	    IR::U1(ir.Emit(IR::ValueOpcode::FPUnordLessThanEqual32, {s1, lowest})),
	    IR::U1(ir.Emit(IR::ValueOpcode::FPUnordLessThanEqual32, {s2, IR::Value::F32(0.0f)})));
	const auto product = MulLegacy(IR::F32(ReadOperand(inst.src0, IR::Type::F32)), s1);
	WriteOperand(DestinationOperand(inst), SelectF32(invalid, lowest, product));
}

// The words of a float: its low word is zero except for F64.
struct Translator::FloatWords {
	IR::U32 low;
	IR::U32 high;
};

Translator::FloatWords Translator::ReadFloatWords(const Decoder::Operand& operand, IR::Type type) {
	if (type == IR::Type::F64) {
		const auto words = ExtractU64(
		    IR::U64(ir.Emit(IR::ValueOpcode::BitCastU64F64, {ReadOperand(operand, type)})));
		return {words[0], words[1]};
	}
	const auto value =
	    type == IR::Type::F16 ? ReadF16AsF32(operand) : IR::F32(ReadOperand(operand, type));
	return {IR::U32(IR::Value(0u)), ir.BitCastU32(value)};
}

IR::U1 Translator::FloatWordsZero(const FloatWords& value) {
	const auto magnitude = ir.BitwiseAnd(value.high, IR::U32(IR::Value(0x7fffffffu)));
	return ir.IEqual(ir.BitwiseOr(magnitude, value.low), IR::U32(IR::Value(0u)));
}

IR::U32 Translator::FloatWordsExponent(const FloatWords& value, bool wide) {
	return IR::U32(ir.Emit(IR::ValueOpcode::BitFieldUExtract,
	                       {value.high, IR::Value(wide ? 20u : 23u), IR::Value(wide ? 11u : 8u)}));
}

void Translator::V_DIV_FIXUP(const Decoder::Instruction& inst, IR::Type type) {
	const bool wide        = type == IR::Type::F64;
	const auto imm         = [](uint32_t value) { return IR::U32(IR::Value(value)); };
	const auto quotient    = ReadFloatWords(inst.src0, type);
	const auto denominator = ReadFloatWords(inst.src1, type);
	const auto numerator   = ReadFloatWords(inst.src2, type);
	const auto infinity    = imm(wide ? 0x7ff00000u : 0x7f800000u);
	const auto quiet       = imm(wide ? 0x00080000u : 0x00400000u);
	const auto zero        = imm(0u);
	const auto magnitude   = [&](const FloatWords& value) {
		return ir.BitwiseAnd(value.high, imm(0x7fffffffu));
	};
	const auto is_inf = [&](const FloatWords& value) {
		return ir.LogicalAnd(ir.IEqual(magnitude(value), infinity), ir.IEqual(value.low, zero));
	};
	const auto is_nan = [&](const FloatWords& value) {
		// A nonzero low word orders an F64 NaN after infinity as well.
		return ir.LogicalOr(
		    ir.ULessThan(infinity, magnitude(value)),
		    ir.LogicalAnd(ir.IEqual(magnitude(value), infinity), ir.INotEqual(value.low, zero)));
	};
	const auto sign =
	    ir.BitwiseAnd(ir.BitwiseXor(denominator.high, numerator.high), imm(0x80000000u));
	FloatWords result {quotient.low, ir.BitwiseOr(magnitude(quotient), sign)};
	const auto override_if = [&](IR::U1 condition, IR::U32 low, IR::U32 high) {
		result = {ir.Select(condition, low, result.low), ir.Select(condition, high, result.high)};
	};
	// Refining a quotient that overflowed gives NaN.
	override_if(is_nan(quotient), zero, ir.BitwiseOr(sign, infinity));
	if (type != IR::Type::F16) {
		// The quotient is below half of the smallest denormal.
		const auto difference = ir.ISub(FloatWordsExponent(numerator, wide),
		                                FloatWordsExponent(denominator, wide));
		override_if(IR::U1(ir.Emit(IR::ValueOpcode::SLessThan32,
		                           {difference,
		                            IR::Value(static_cast<uint32_t>(wide ? -1075 : -150))})),
		            zero, sign);
	}
	const auto zero_denominator = FloatWordsZero(denominator);
	const auto zero_numerator   = FloatWordsZero(numerator);
	const auto inf_denominator  = is_inf(denominator);
	const auto inf_numerator    = is_inf(numerator);
	override_if(ir.LogicalOr(inf_denominator, zero_numerator), zero, sign);
	override_if(ir.LogicalOr(zero_denominator, inf_numerator), zero, ir.BitwiseOr(sign, infinity));
	override_if(ir.LogicalOr(ir.LogicalAnd(zero_denominator, zero_numerator),
	                         ir.LogicalAnd(inf_denominator, inf_numerator)),
	            zero, ir.BitwiseOr(ir.BitwiseOr(infinity, quiet), imm(0x80000000u)));
	override_if(is_nan(denominator), denominator.low, ir.BitwiseOr(denominator.high, quiet));
	override_if(is_nan(numerator), numerator.low, ir.BitwiseOr(numerator.high, quiet));
	WriteFloatWords(inst, result, type);
}

void Translator::WriteFloatWords(const Decoder::Instruction& inst, const FloatWords& value,
                                 IR::Type type) {
	if (type == IR::Type::F64) {
		WriteOperand(DestinationOperand(inst),
		             ir.Emit(IR::ValueOpcode::BitCastF64U64,
		                     {ir.ConstructU64(value.low, value.high)}));
	} else if (type == IR::Type::F16) {
		WriteF16(DestinationOperand(inst), ir.BitCastF32(value.high));
	} else {
		WriteOperand(DestinationOperand(inst), ir.BitCastF32(value.high));
	}
}

IR::Value Translator::ScaleDivision(IR::Value value, IR::U1 up) {
	if (value.GetType() == IR::Type::F64) {
		const auto factor = ir.Emit(IR::ValueOpcode::SelectF64,
		                            {up, Float64Constant(0x47f0000000000000ull),
		                             Float64Constant(0x37f0000000000000ull)});
		return ir.Emit(IR::ValueOpcode::FPMul64, {value, factor});
	}
	const auto factor = SelectF32(up, IR::F32(IR::Value::F32(0x1p64f)),
	                              IR::F32(IR::Value::F32(0x1p-64f)));
	return ir.Emit(IR::ValueOpcode::FPMul32, {value, factor});
}

void Translator::V_DIV_SCALE(const Decoder::Instruction& inst, IR::Type type) {
	// Scales the numerator or the denominator (src0 names which) so that neither the reciprocal
	// nor the quotient of a division leaves the normal range. VCC tells V_DIV_FMAS to scale the
	// quotient back.
	const bool wide        = type == IR::Type::F64;
	const auto imm         = [](uint32_t value) { return IR::U32(IR::Value(value)); };
	const auto source      = ReadFloatWords(inst.src0, type);
	const auto denominator = ReadFloatWords(inst.src1, type);
	const auto numerator   = ReadFloatWords(inst.src2, type);
	const auto same        = [&](const FloatWords& other) {
		return ir.LogicalAnd(ir.IEqual(source.low, other.low), ir.IEqual(source.high, other.high));
	};
	const auto magnitude = [&](const FloatWords& value) {
		return ir.ConstructU64(value.low, ir.BitwiseAnd(value.high, imm(0x7fffffffu)));
	};
	const auto less = [&](IR::Value lhs, uint64_t high) {
		return IR::U1(ir.Emit(IR::ValueOpcode::SLessThan64, {lhs, IR::Value(uint64_t {high << 32u})}));
	};
	const uint64_t one_exponent  = wide ? 0x00100000u : 0x00800000u;
	const auto     numerator_exp = FloatWordsExponent(numerator, wide);
	const auto     difference =
	    ir.ISub(numerator_exp, FloatWordsExponent(denominator, wide));
	const auto large_quotient =
	    IR::U1(ir.Emit(IR::ValueOpcode::SGreaterThanEqual32,
	                   {difference, IR::Value(wide ? 768u : 96u)}));
	const auto denormal_denominator =
	    ir.IEqual(FloatWordsExponent(denominator, wide), imm(0u));
	// 1 / d is denormal above 2^126 (2^1022), n / d when |n| < |d| * 2^-126 (2^-1022).
	const auto denormal_reciprocal = IR::U1(
	    ir.Emit(IR::ValueOpcode::ULessThan64,
	            {IR::Value(uint64_t {wide ? 0x7fd0000000000000u : 0x7e80000000000000u}),
	             magnitude(denominator)}));
	const auto denormal_quotient =
	    less(ir.Emit(IR::ValueOpcode::ISub64, {magnitude(numerator), magnitude(denominator)}),
	         static_cast<uint32_t>(-static_cast<int32_t>((wide ? 1022u : 126u) * one_exponent)));
	const auto tiny_numerator = ir.ULessThan(numerator_exp, imm(wide ? 54u : 24u));
	const auto invalid =
	    ir.LogicalOr(FloatWordsZero(denominator), FloatWordsZero(numerator));

	const auto no   = IR::U1(IR::Value(false));
	const auto yes  = IR::U1(IR::Value(true));
	const auto pick = [&](IR::U1 condition, IR::U1 lhs, IR::U1 rhs) {
		return IR::U1(ir.Emit(IR::ValueOpcode::SelectU1, {condition, lhs, rhs}));
	};
	const auto is_denominator = same(denominator);
	const auto is_numerator   = same(numerator);
	// Later overrides win: this is the reverse of the architectural if-else chain.
	auto up   = tiny_numerator;
	auto down = no;
	auto flag = no;
	up        = pick(denormal_quotient, is_numerator, up);
	flag      = pick(denormal_quotient, yes, flag);
	up        = pick(denormal_reciprocal, no, up);
	down      = pick(denormal_reciprocal, pick(denormal_quotient, is_denominator, yes), down);
	flag      = pick(denormal_reciprocal, denormal_quotient, flag);
	up        = pick(denormal_denominator, yes, up);
	down      = pick(denormal_denominator, no, down);
	flag      = pick(denormal_denominator, no, flag);
	up        = pick(large_quotient, is_denominator, up);
	down      = pick(large_quotient, no, down);
	flag      = pick(large_quotient, yes, flag);
	flag      = ir.LogicalAnd(flag, ir.LogicalNot(invalid));

	const auto value  = ReadOperand(inst.src0, type);
	const auto scaled = ReadBits(ScaleDivision(value, up));
	const auto choose = [&](IR::U32 original, IR::U32 modified, uint32_t nan) {
		return ir.Select(invalid, imm(nan),
		                 ir.Select(ir.LogicalOr(up, down), modified, original));
	};
	const FloatWords result {choose(source.low, scaled.low, 0u),
	                         choose(source.high, scaled.high, wide ? 0xfff80000u : 0xffc00000u)};
	WriteFloatWords(inst, result, type);
	WriteVectorMask(inst.dst2, flag);
}

Translator::FloatWords Translator::ReadBits(IR::Value value) {
	if (value.GetType() == IR::Type::F64) {
		const auto words =
		    ExtractU64(IR::U64(ir.Emit(IR::ValueOpcode::BitCastU64F64, {value})));
		return {words[0], words[1]};
	}
	return {IR::U32(IR::Value(0u)), ir.BitCastU32(IR::F32(value))};
}

void Translator::V_DIV_FMAS(const Decoder::Instruction& inst, IR::Type type) {
	const bool wide     = type == IR::Type::F64;
	const auto quotient = ReadOperand(inst.src2, type);
	const auto fused =
	    ir.Emit(wide ? IR::ValueOpcode::FPFma64 : IR::ValueOpcode::FPFma32,
	            {ReadOperand(inst.src0, type), ReadOperand(inst.src1, type), quotient});
	// V_DIV_SCALE scaled a large quotient down and a denormal quotient up.
	const auto large = ir.ULessThan(IR::U32(IR::Value(wide ? 1023u : 127u)),
	                                FloatWordsExponent(ReadBits(quotient), wide));
	const auto scaled = ScaleDivision(fused, large);
	const auto vcc    = ReadMask(ConditionOperand(Decoder::OperandKind::VccLo));
	WriteOperand(DestinationOperand(inst),
	             ir.Emit(wide ? IR::ValueOpcode::SelectF64 : IR::ValueOpcode::SelectF32,
	                     {vcc, scaled, fused}));
}

void Translator::V_DOT2_F32_F16(const Decoder::Instruction& inst) {
	auto sum = IR::F32(ReadMixF32(inst.src2));
	for (const bool high: {false, true}) {
		sum = IR::F32(ir.Emit(IR::ValueOpcode::FPFma32, {ReadF16LaneAsF32(inst.src0, high),
		                                                 ReadF16LaneAsF32(inst.src1, high), sum}));
	}
	WriteOperand(DestinationOperand(inst), sum);
}

void Translator::V_DOT2C_F32_F16(const Decoder::Instruction& inst) {
	auto a          = inst.src0;
	a.op_sel        = false;
	a.op_sel_hi     = true;
	auto b          = inst.src1;
	b.op_sel        = false;
	b.op_sel_hi     = true;
	const auto a_lo = ReadF16LaneAsF32(a, false);
	const auto a_hi = ReadF16LaneAsF32(a, true);
	const auto b_lo = ReadF16LaneAsF32(b, false);
	const auto b_hi = ReadF16LaneAsF32(b, true);
	const auto acc  = ReadMixF32(inst.dst);
	const auto lo   = IR::F32(ir.Emit(IR::ValueOpcode::FPFma32, {a_lo, b_lo, acc}));
	WriteOperand(DestinationOperand(inst), ir.Emit(IR::ValueOpcode::FPFma32, {a_hi, b_hi, lo}));
}

void Translator::V_CUBEID_F32(const Decoder::Instruction& inst) {
	return FloatCube(inst, 0u);
}

void Translator::V_CUBESC_F32(const Decoder::Instruction& inst) {
	return FloatCube(inst, 1u);
}

void Translator::V_CUBETC_F32(const Decoder::Instruction& inst) {
	return FloatCube(inst, 2u);
}

void Translator::V_CUBEMA_F32(const Decoder::Instruction& inst) {
	return FloatCube(inst, 3u);
}

void Translator::FloatCube(const Decoder::Instruction& inst, uint32_t result_kind) {
	const auto x  = ReadMixF32(inst.src0);
	const auto y  = ReadMixF32(inst.src1);
	const auto z  = ReadMixF32(inst.src2);
	const auto nx = IR::F32(ir.Emit(IR::ValueOpcode::FPNeg32, {x}));
	const auto ny = IR::F32(ir.Emit(IR::ValueOpcode::FPNeg32, {y}));
	const auto nz = IR::F32(ir.Emit(IR::ValueOpcode::FPNeg32, {z}));
	const auto ax = IR::F32(ir.Emit(IR::ValueOpcode::FPAbs32, {x}));
	const auto ay = IR::F32(ir.Emit(IR::ValueOpcode::FPAbs32, {y}));
	const auto az = IR::F32(ir.Emit(IR::ValueOpcode::FPAbs32, {z}));
	const auto z_face =
	    ir.LogicalAnd(IR::U1(ir.Emit(IR::ValueOpcode::FPOrdGreaterThanEqual32, {az, ax})),
	                  IR::U1(ir.Emit(IR::ValueOpcode::FPOrdGreaterThanEqual32, {az, ay})));
	const auto y_face = IR::U1(ir.Emit(IR::ValueOpcode::FPOrdGreaterThanEqual32, {ay, ax}));
	const auto x_neg = IR::U1(ir.Emit(IR::ValueOpcode::FPOrdLessThan32, {x, IR::Value::F32(0.0f)}));
	const auto y_neg = IR::U1(ir.Emit(IR::ValueOpcode::FPOrdLessThan32, {y, IR::Value::F32(0.0f)}));
	const auto z_neg = IR::U1(ir.Emit(IR::ValueOpcode::FPOrdLessThan32, {z, IR::Value::F32(0.0f)}));
	const auto select_face = [&](IR::F32 x_value, IR::F32 y_value, IR::F32 z_value) {
		return SelectF32(z_face, z_value, SelectF32(y_face, y_value, x_value));
	};
	IR::F32 result;
	switch (result_kind) {
		case 0u:
			result = select_face(
			    SelectF32(x_neg, IR::F32(IR::Value::F32(1.0f)), IR::F32(IR::Value::F32(0.0f))),
			    SelectF32(y_neg, IR::F32(IR::Value::F32(3.0f)), IR::F32(IR::Value::F32(2.0f))),
			    SelectF32(z_neg, IR::F32(IR::Value::F32(5.0f)), IR::F32(IR::Value::F32(4.0f))));
			break;
		case 1u: result = select_face(SelectF32(x_neg, z, nz), x, SelectF32(z_neg, nx, x)); break;
		case 2u: result = select_face(ny, SelectF32(y_neg, nz, z), ny); break;
		case 3u:
			result = IR::F32(
			    ir.Emit(IR::ValueOpcode::FPMul32, {select_face(x, y, z), IR::Value::F32(2.0f)}));
			break;
		default: EXIT("invalid cube result kind");
	}
	WriteOperand(DestinationOperand(inst), result);
}

} // namespace Libs::Graphics::ShaderRecompiler::Frontend
