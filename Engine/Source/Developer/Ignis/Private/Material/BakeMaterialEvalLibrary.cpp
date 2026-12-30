#include "BakeMaterialDoubleMath.h"
#include "BakeMaterialEvalFunctions.h"
#include "BakeMaterialNoise.h"

#include <MaterialCompiler/MaterialIrLibrary.h>

// 라이브러리 연산이다(Docs/Design/Ignis 14.9.2절 "라이브러리"). 즉시값 배치는
// MaterialIrLibrary.h이고 원문 인자 순서는 MaterialSourceWriter LibraryCall이다.
namespace rocks::bake_material_library {

namespace {

using bake_material::EvalBits;
using bake_material::EvalFloat;
using bake_material_noise::NoiseFloat3;
using material::IrValue;

constexpr uint32 NoiseOperands = 2;
constexpr uint32 VectorNoiseOperands = 1;
constexpr uint8 PositionComponents = 3;
constexpr uint8 VectorNoiseComponents = 4;

float LowWordFloat(uint64 packed) noexcept {
    return EvalFloat(static_cast<uint32>(packed & material::IrLibraryWordMask));
}

float HighWordFloat(uint64 packed) noexcept {
    return EvalFloat(static_cast<uint32>((packed >> material::IrLibraryHighWordShift) &
                                         material::IrLibraryWordMask));
}

int32 PackedByte(uint64 packed, uint32 shift) noexcept {
    return static_cast<int32>((packed >> shift) & material::IrLibraryByteMask);
}

bool PackedFlag(uint64 packed, uint32 shift) noexcept {
    return ((packed >> shift) & 1u) != 0;
}

// 원문은 정수 tile 크기를 float 리터럴로 낸다(WriterFloatBits(static_cast<float>(size))).
float PackedSize(uint64 packed) noexcept {
    return static_cast<float>(static_cast<uint32>((packed >> material::IrLibraryHighWordShift) &
                                                  material::IrLibraryWordMask));
}

bake_material_noise::BakeMaterialNoiseSettings NoiseSettings(const IrValue& value) noexcept {
    const uint64 packed = value.immediate[1];
    bake_material_noise::BakeMaterialNoiseSettings settings;
    settings.function = PackedByte(packed, 0);
    settings.quality = PackedByte(packed, material::IrLibraryQualityShift);
    settings.turbulence = PackedFlag(packed, material::IrLibraryNoiseTurbulenceShift);
    settings.tiling = PackedFlag(packed, material::IrLibraryNoiseTilingShift);
    settings.levels = static_cast<uint32>(PackedByte(packed, material::IrLibraryNoiseLevelsShift));
    settings.repeatSize = PackedSize(packed);
    settings.scale = LowWordFloat(value.immediate[2]);
    settings.levelScale = HighWordFloat(value.immediate[2]);
    settings.outputMin = LowWordFloat(value.immediate[3]);
    settings.outputMax = HighWordFloat(value.immediate[3]);
    return settings;
}

void Noise(const bake_material::BakeMaterialEvalContext& context, const IrValue& value,
           bake_material::BakeMaterialSlot out) noexcept {
    const bake_material_noise::BakeMaterialNoiseSettings settings = NoiseSettings(value);
    const bake_material::BakeMaterialSlot& position = context.Operand(value, 0);
    const bake_material::BakeMaterialSlot& filter = context.Operand(value, 1);
    const bool lowered = context.OperandValue(value, 0).type.scalar == material::IrScalar::Double;
    const uint32 lanes = context.Lanes(out);
    for (uint32 lane = 0; lane < lanes; ++lane) {
        const uint32* p = position.Lane(lane);
        const float filterWidth = EvalFloat(filter.Lane(lane)[0]);
        float result = 0.0f;
        if (lowered) {
            material::MaterialDoubleParts parts[PositionComponents];
            for (uint32 component = 0; component < PositionComponents; ++component) {
                parts[component] = bake_material::EvalReadDouble(p, component);
            }

            result = bake_material_noise::BakeMaterialNoiseDouble(parts, filterWidth, settings);
        } else {
            result = bake_material_noise::BakeMaterialNoise(
                NoiseFloat3{EvalFloat(p[0]), EvalFloat(p[1]), EvalFloat(p[2])}, filterWidth,
                settings);
        }

        out.Lane(lane)[0] = EvalBits(result);
    }
}

void VectorNoise(const bake_material::BakeMaterialEvalContext& context, const IrValue& value,
                 bake_material::BakeMaterialSlot out) noexcept {
    const uint64 packed = value.immediate[1];
    const int32 function = PackedByte(packed, 0);
    const int32 quality = PackedByte(packed, material::IrLibraryQualityShift);
    const bool tiling = PackedFlag(packed, material::IrLibraryVectorNoiseTilingShift);
    const float tileSize = PackedSize(packed);
    const bake_material::BakeMaterialSlot& position = context.Operand(value, 0);
    const uint32 lanes = context.Lanes(out);
    for (uint32 lane = 0; lane < lanes; ++lane) {
        const uint32* p = position.Lane(lane);
        const bake_material_noise::NoiseFloat4 result =
            bake_material_noise::BakeMaterialVectorNoise(
                NoiseFloat3{EvalFloat(p[0]), EvalFloat(p[1]), EvalFloat(p[2])}, quality, function,
                tiling, tileSize);
        const float components[VectorNoiseComponents] = {result.x, result.y, result.z, result.w};
        for (uint32 component = 0; component < VectorNoiseComponents; ++component) {
            out.Lane(lane)[component] = EvalBits(components[component]);
        }
    }
}

} // namespace

} // namespace rocks::bake_material_library

namespace rocks::bake_material {

bool LibrarySignatureMatches(Span<const material::IrValue> values,
                             const material::IrValue& value) noexcept {
    namespace library = bake_material_library;
    if (value.immediate[0] == static_cast<uint64>(material::IrLibraryFunction::Noise)) {
        if (value.operandCount != library::NoiseOperands || value.type != material::IrFloat(1)) {
            return false;
        }

        const material::IrType position = values[value.operands[0]].type;
        return (position == material::IrFloat(library::PositionComponents) ||
                position == material::IrDouble(library::PositionComponents)) &&
               values[value.operands[1]].type == material::IrFloat(1);
    }

    if (value.immediate[0] == static_cast<uint64>(material::IrLibraryFunction::VectorNoise)) {
        return value.operandCount == library::VectorNoiseOperands &&
               value.type == material::IrFloat(library::VectorNoiseComponents) &&
               values[value.operands[0]].type == material::IrFloat(library::PositionComponents);
    }

    return false;
}

Result<void> OpLibrary(const BakeMaterialEvalContext& context, const material::IrValue& value,
                       BakeMaterialSlot out) noexcept {
    // 서명은 Prepare가 이미 대조했다(LibrarySignatureMatches).
    if (value.immediate[0] == static_cast<uint64>(material::IrLibraryFunction::Noise)) {
        bake_material_library::Noise(context, value, out);
        return Result<void>::Success();
    }

    if (value.immediate[0] == static_cast<uint64>(material::IrLibraryFunction::VectorNoise)) {
        bake_material_library::VectorNoise(context, value, out);
        return Result<void>::Success();
    }

    return Result<void>::Failure(ErrorCode::TypeMismatch);
}

} // namespace rocks::bake_material
