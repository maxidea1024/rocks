#include "BakeMaterialStageReach.h"

#include "BakeContextTable.h"

#include <Core/Text/StringView.h>
#include <MaterialCompiler/MaterialIrModule.h>

namespace rocks::bake_material_stage_reach {

namespace {

using material::IrOp;
using material::IrValue;
using material::IrValueId;

// CustomizedUv Vertex 결과 slot이다(Translator.cpp CustomizedUvPins — UE MP_CustomizedUVs0–7).
constexpr StringView CustomizedUvPrefix = "CustomizedUv";
constexpr StringView NormalSlot = "Normal";

// slot이 "CustomizedUv" + 숫자 하나면 그 숫자를 channel에 둔다.
bool CustomizedUvChannel(StringView slot, uint32& channel) noexcept {
    if (slot.ByteCount() != CustomizedUvPrefix.ByteCount() + 1 ||
        !slot.StartsWith(CustomizedUvPrefix, StringComparison::CaseSensitive)) {
        return false;
    }

    const char digit = slot.Data()[CustomizedUvPrefix.ByteCount()];
    if (digit < '0' || digit > '9') {
        return false;
    }

    channel = static_cast<uint32>(digit - '0');
    return true;
}

// TexCoord 채널 피연산자가 상수면 그 채널을 channel에 둔다.
bool ConstantChannel(Span<const IrValue> values, const IrValue& texCoord,
                     uint32& channel) noexcept {
    if (texCoord.operandCount == 0 || texCoord.operands[0] >= values.Size()) {
        return false;
    }

    const IrValue& slot = values[texCoord.operands[0]];
    if (slot.op != IrOp::Constant || slot.type.scalar != material::IrScalar::UInt) {
        return false;
    }

    channel = static_cast<uint32>(slot.immediate[0]);
    return true;
}

} // namespace

} // namespace rocks::bake_material_stage_reach

namespace rocks::bake_material {

Result<void> FindBakeMaterialStageResults(const material::IrModule& module,
                                          BakeMaterialStageResults& out) noexcept {
    namespace reach = bake_material_stage_reach;
    out = BakeMaterialStageResults{};
    const usize count = module.Values().Size();
    uint32 present = 0;
    for (const material::IrResult& result : module.Results()) {
        const bool normal =
            result.entry == material::IrEntry::Normal && result.slot == reach::NormalSlot;
        uint32 channel = 0;
        const bool customized =
            result.entry == material::IrEntry::Vertex &&
            result.slot.StartsWith(reach::CustomizedUvPrefix, StringComparison::CaseSensitive);
        if (!normal && !customized) {
            continue;
        }

        if (result.value >= count) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (normal) {
            out.normal = result.value;
            continue;
        }

        if (!reach::CustomizedUvChannel(result.slot, channel) ||
            channel >= BakeMaterialTexCoordChannels) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        out.customizedUvs[channel] = result.value;
        present |= 1u << channel;
    }

    // 0..N−1 연속이다(present + 1이 2의 거듭제곱 — 빈 집합 포함).
    if ((present & (present + 1)) != 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

material::IrValueId PropagateBakeMaterialReach(Span<const material::IrValue> values,
                                               Span<uint8> marks, bool stopAtInterpolate,
                                               Span<const uint8> leaves,
                                               Span<const BakeFixedChoice> choices) noexcept {
    material::IrValueId violation = material::NoIrValue;
    for (usize index = values.Size(); index > 0; --index) {
        const material::IrValueId id = static_cast<material::IrValueId>(index - 1);
        if (marks[id] == 0) {
            continue;
        }

        const material::IrValue& value = values[id];
        if (value.operandCount > material::MaxIrOperands) {
            if (violation == material::NoIrValue) {
                violation = id;
            }

            continue;
        }

        // 픽셀 닿음은 Interpolate에서 멈추지만 피연산자 수·번호 검사는 그대로 한다(14.9.1절 범위
        // 검사).
        const bool stop = stopAtInterpolate && value.op == material::IrOp::Interpolate;
        if (stop && value.operandCount != 1) {
            if (violation == material::NoIrValue) {
                violation = id;
            }

            continue;
        }

        const bool leaf = id < leaves.Size() && leaves[id] != 0;
        for (uint32 at = 0; at < value.operandCount; ++at) {
            const material::IrValueId operand = value.operands[at];
            if (operand >= id) {
                if (violation == material::NoIrValue) {
                    violation = id;
                }

                continue;
            }

            if (!stop && !leaf && !SkipsBakeOperand(choices, id, at)) {
                marks[operand] = 1;
            }
        }
    }

    return violation;
}

material::IrValueId FindReachedEvaluatorContext(Span<const material::IrValue> values,
                                                Span<const uint8> marks,
                                                const BakeContextTable& table) noexcept {
    for (usize id = 0; id < values.Size(); ++id) {
        const material::IrValue& value = values[id];
        if (marks[id] != 0 && value.op == material::IrOp::Extern &&
            value.immediate[0] < table.Size() &&
            table.Rule(static_cast<usize>(value.immediate[0])).source ==
                BakeContextSource::Evaluator) {
            return static_cast<material::IrValueId>(id);
        }
    }

    return material::NoIrValue;
}

void MarkBakeMaterialVertexRoots(Span<const material::IrValue> values, Span<const uint8> pixel,
                                 const BakeMaterialStageResults& results, uint32 texCoordContext,
                                 BakeMaterialTexCoordSource texCoordSource,
                                 Span<uint8> vertex) noexcept {
    namespace reach = bake_material_stage_reach;
    for (usize index = 0; index < values.Size(); ++index) {
        if (pixel[index] == 0) {
            continue;
        }

        const material::IrValue& value = values[index];
        if (value.op == material::IrOp::Interpolate && value.operandCount == 1 &&
            value.operands[0] < index) {
            vertex[value.operands[0]] = 1;
            continue;
        }

        // Supply면 픽셀 TexCoord는 공급이라 CustomizedUv 결과를 읽지 않는다.
        if (texCoordSource != BakeMaterialTexCoordSource::Interpolated ||
            value.op != material::IrOp::Extern || value.immediate[0] != texCoordContext) {
            continue;
        }

        uint32 channel = 0;
        if (reach::ConstantChannel(values, value, channel)) {
            if (channel < BakeMaterialTexCoordChannels &&
                results.customizedUvs[channel] != material::NoIrValue) {
                vertex[results.customizedUvs[channel]] = 1;
            }

            continue;
        }

        for (const material::IrValueId customized : results.customizedUvs) {
            if (customized != material::NoIrValue) {
                vertex[customized] = 1;
            }
        }
    }
}

} // namespace rocks::bake_material
