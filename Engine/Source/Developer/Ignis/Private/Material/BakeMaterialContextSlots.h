#pragma once

#include "BakeMaterialBatch.h"
#include "BakeMaterialEvalCommon.h"
#include "BakeMaterialSlot.h"

#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <MaterialCompiler/MaterialIrValue.h>
#include <MaterialSchema/MaterialConstantProgram.h>
#include <MaterialSchema/MaterialDoubleSplit.h>
#include <Platform/PlatformMath.h>

// 문맥 값의 칸을 읽고 쓰는 도우미다(Docs/Design/Ignis 14.9.3절). 문맥 값을 채우는 .cpp들이 나눠
// 쓴다.
namespace rocks::bake_material_context_eval {

// 값 하나의 최대 원소 수다(Float4x4).
inline constexpr uint32 MaxElements = 16;
inline constexpr uint32 VectorComponents = 3;
inline constexpr uint32 MatrixSide = 4;

inline uint32 LaneCount(const bake_material::BakeMaterialBatch& batch,
                        bake_material::BakeMaterialSlot out) noexcept {
    return out.wide ? batch.laneCount : 1;
}

// values를 형 type의 칸에 쓴다(Double은 tile·offset, Bool은 0·1).
inline void Write(material::IrType type, const double* values, uint32* words) noexcept {
    const uint32 elements = bake_material::EvalElements(type);
    for (uint32 element = 0; element < elements; ++element) {
        const double value = values[element];
        switch (type.scalar) {
        case material::IrScalar::Float:
            words[element] = bake_material::EvalBits(static_cast<float>(value));
            break;
        case material::IrScalar::Double: {
            const material::MaterialDoubleParts parts = material::SplitMaterialDouble(value);
            words[element * bake_material::EvalDoubleWords] = bake_material::EvalBits(parts.tile);
            words[element * bake_material::EvalDoubleWords + 1] =
                bake_material::EvalBits(parts.offset);
            break;
        }
        case material::IrScalar::Bool:
            words[element] = value != 0.0 ? 1 : 0;
            break;
        default:
            // 정수 문맥 값의 굽기 값은 모두 0이다.
            words[element] = 0;
            break;
        }
    }
}

inline void WriteVector(material::IrType type, const Vec3d& value, uint32* words) noexcept {
    const double values[MaxElements] = {value.x, value.y, value.z};
    Write(type, values, words);
}

// 칸 하나를 성분 components개로 읽는다. 폭이 성분 수의 두 배면 Double(tile·offset)이다. 폭이 맞지
// 않으면 거짓이다.
inline bool Read(const bake_material::BakeMaterialSlot& slot, uint32 lane, uint32 components,
                 double* values) noexcept {
    const uint32* words = slot.Lane(lane);
    if (slot.width == components) {
        for (uint32 component = 0; component < components; ++component) {
            values[component] = bake_material::EvalFloat(words[component]);
        }

        return true;
    }

    if (slot.width != components * bake_material::EvalDoubleWords) {
        return false;
    }

    for (uint32 component = 0; component < components; ++component) {
        const uint32* parts = words + component * bake_material::EvalDoubleWords;
        const double tile = bake_material::EvalFloat(parts[0]);
        values[component] =
            tile * material::MaterialDoubleTileSize + bake_material::EvalFloat(parts[1]);
    }

    return true;
}

// 첫 인자를 벡터로 읽는다. 인자가 없거나 폭이 다르면 거짓이다.
inline bool ReadVector(Span<const bake_material::BakeMaterialSlot> arguments, uint32 lane,
                       Vec3d& out) noexcept {
    double values[VectorComponents] = {};
    if (arguments.IsEmpty() || !Read(arguments[0], lane, VectorComponents, values)) {
        return false;
    }

    out = Vec3d(values[0], values[1], values[2]);
    return true;
}

// 인자 0에 function(Vec3d) → Vec3d를 적용해 칸마다 쓴다.
template <typename Function>
Result<void> MapVector(const material::IrValue& value,
                       Span<const bake_material::BakeMaterialSlot> arguments,
                       const bake_material::BakeMaterialBatch& batch,
                       bake_material::BakeMaterialSlot out, Function function) noexcept {
    const uint32 lanes = LaneCount(batch, out);
    for (uint32 lane = 0; lane < lanes; ++lane) {
        Vec3d input;
        if (!ReadVector(arguments, lane, input)) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        WriteVector(value.type, function(input), out.Lane(lane));
    }

    return Result<void>::Success();
}

// 모든 칸에 같은 값을 쓴다.
inline void Broadcast(const material::IrValue& value, const double* values,
                      const bake_material::BakeMaterialBatch& batch,
                      bake_material::BakeMaterialSlot out) noexcept {
    const uint32 lanes = LaneCount(batch, out);
    for (uint32 lane = 0; lane < lanes; ++lane) {
        Write(value.type, values, out.Lane(lane));
    }
}

// 관측 위치가 camera(world cm)일 때 주기 scale의 원점이다: frac(−camera / scale) × scale
// (MaterialPassSupply.rsh MaterialPassPeriodicWorldOriginOf).
inline Vec3d PeriodicOrigin(const Vec3d& camera, const Vec3d& scale) noexcept {
    const auto wrap = [](double offset, double period) noexcept {
        const double ratio = offset / period;
        return (ratio - platform::PlatformMath::Floor(ratio)) * period;
    };

    return Vec3d(wrap(-camera.x, scale.x), wrap(-camera.y, scale.y), wrap(-camera.z, scale.z));
}

} // namespace rocks::bake_material_context_eval
