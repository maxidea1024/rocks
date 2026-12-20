#include "BakeMaterialWarpCaseBuilder.h"
#include "BakeMaterialTestInputs.h"
#include "BakeMaterialWarpCases.h"

#include <MaterialCompiler/MaterialContextValueType.h>
#include <MaterialCompiler/MaterialIrType.h>
#include <MaterialSchema/MaterialContextFeature.h>
#include <MaterialSchema/MaterialContextValue.h>
#include <MaterialSchema/MaterialStageMask.h>

namespace rocks::bake_material_warp {

namespace warp_case_builder_file {

// Int·UInt 담기의 반쪽 폭(16 bit)과 그 mask다.
constexpr uint32 PackHalfBits = 16;
constexpr uint32 PackHalfMask = 0xFFFFu;
// Preview 성분 수다.
constexpr uint8 PreviewComponents = 4;
// 성분 둘을 엮어 담는 값의 최대 성분 수다(Int·UInt·Double — 성분 하나가 Preview 두 칸).
constexpr uint8 MaxInterleavedComponents = 2;
// Double 담기 기준 A가 고르는 tile 배수의 범위(k = −3…3)와 올림 경계(k − ½)다. |결과| ≤ 3.5
// tile이면 |결과 − A| ≤ 2^20이라 1/16 단위까지 정확하다(14.9.2절 IG4a2c "Preview에 담기", 개정 40).
constexpr int32 PackTileReach = 3;
constexpr double PackTileHalf = 0.5;

// lowering의 문맥 값 빈도 규칙이다(LoweringContext.cpp:599–609 — 정점 기원 값은 Vertex, 픽셀 단계
// 전용 값은 Pixel, 그 밖은 Instance).
material::IrFrequency ContextFrequency(const material::MaterialContextValue& value) noexcept {
    const bool vertexOrigin = value.feature == material::MaterialContextFeature::Vertex ||
                              value.feature == material::MaterialContextFeature::Skin ||
                              value.feature == material::MaterialContextFeature::Particle ||
                              value.feature == material::MaterialContextFeature::SpeedTree;
    if ((value.stages & material::MaterialVertexStage) == 0) {
        return material::IrFrequency::Pixel;
    }

    return vertexOrigin ? material::IrFrequency::Vertex : material::IrFrequency::Instance;
}

} // namespace warp_case_builder_file

material::IrValueId WarpCaseBuilder::Take(Result<material::IrValueId> result) noexcept {
    if (!result) {
        return Fail(result.Error());
    }

    return result.Value();
}

material::IrType WarpCaseBuilder::TypeOf(material::IrValueId value) const noexcept {
    if (value == material::NoIrValue || value >= builder_.Values().Size()) {
        return material::IrFloat(1);
    }

    return builder_.Value(value).type;
}

material::IrValueId WarpCaseBuilder::Fail(ErrorCode error) noexcept {
    if (!failed_) {
        failed_ = true;
        error_ = error;
    }

    return material::NoIrValue;
}

material::IrValueId WarpCaseBuilder::Context(StringView name,
                                             Span<const material::IrValueId> arguments) noexcept {
    using namespace warp_case_builder_file;
    const uint32 index = bake_material_test::ContextIndex(name);
    const Span<const material::MaterialContextValue> table = material::MaterialContextValues();
    material::IrType type;
    if (index >= table.Size() || !material::MaterialContextValueIrType(table[index], type)) {
        return Fail(ErrorCode::NotFound);
    }

    return Take(builder_.Extern(index, material::IrExternVariant::Current, type,
                                ContextFrequency(table[index]), arguments));
}

material::IrValueId WarpCaseBuilder::TexCoord(uint32 channel) noexcept {
    const uint32 channels[] = {channel};
    const material::IrValueId arguments[] = {Take(builder_.UIntConstant(channels))};
    return Context("TexCoord", arguments);
}

material::IrValueId WarpCaseBuilder::VertexColor() noexcept {
    return Context("VertexColor", {});
}

material::IrValueId WarpCaseBuilder::WorldPosition() noexcept {
    return Context("WorldPosition", {});
}

material::IrValueId WarpCaseBuilder::TangentToWorld() noexcept {
    return Context("TangentToWorld", {});
}

material::IrValueId WarpCaseBuilder::CameraViewToTranslatedWorld() noexcept {
    return Context("CameraViewToTranslatedWorld", {});
}

material::IrValueId WarpCaseBuilder::PixelNormal() noexcept {
    return Context("PixelNormal", {});
}

material::IrValueId WarpCaseBuilder::Component(material::IrValueId value,
                                               uint8 component) noexcept {
    const uint8 components[] = {component};
    return Take(builder_.Swizzle(value, components));
}

material::IrValueId WarpCaseBuilder::Operand(uint32 index, uint8 components) noexcept {
    if (index >= WarpOperands || components == 0 || components > WarpOperandFloats) {
        return Fail(ErrorCode::InvalidArgument);
    }

    const material::IrValueId first = TexCoord(index * 2);
    if (components == 1) {
        return Component(first, 0);
    }

    if (components == 2) {
        return first;
    }

    const material::IrValueId second = TexCoord(index * 2 + 1);
    const material::IrValueId tail = components == 3 ? Component(second, 0) : second;
    return Take(builder_.Append(first, tail));
}

material::IrValueId WarpCaseBuilder::Typed(uint32 index, uint8 components,
                                           material::IrScalar scalar) noexcept {
    switch (scalar) {
    case material::IrScalar::Float:
        return Operand(index, components);
    case material::IrScalar::Int:
    case material::IrScalar::UInt:
        return Take(builder_.Convert(Operand(index, components), scalar));
    case material::IrScalar::Bool:
        return Take(builder_.Binary(material::IrOp::GreaterThan, Operand(index, components),
                                    Zero(components)));
    case material::IrScalar::Double: {
        if (components == 0 || components > WarpWorldComponents) {
            return Fail(ErrorCode::InvalidArgument);
        }

        uint8 swizzle[WarpWorldComponents] = {};
        for (uint8 component = 0; component < components; ++component) {
            swizzle[component] = static_cast<uint8>((index + component) % WarpWorldComponents);
        }

        return Take(builder_.Swizzle(WorldPosition(), Span<const uint8>(swizzle, components)));
    }
    default:
        return Fail(ErrorCode::InvalidArgument);
    }
}

material::IrValueId WarpCaseBuilder::FloatConstant(float value) noexcept {
    const float components[] = {value};
    return Take(builder_.FloatConstant(components));
}

material::IrValueId WarpCaseBuilder::FloatVector(const float* values, uint8 components) noexcept {
    return Take(builder_.FloatConstant(Span<const float>(values, components)));
}

material::IrValueId WarpCaseBuilder::Zero(uint8 components) noexcept {
    using namespace warp_case_builder_file;
    const float zeros[PreviewComponents] = {};
    if (components == 0 || components > PreviewComponents) {
        return Fail(ErrorCode::InvalidArgument);
    }

    return FloatVector(zeros, components);
}

material::IrValueId WarpCaseBuilder::IntegerConstant(material::IrScalar scalar, uint32 bits,
                                                     uint8 components) noexcept {
    using namespace warp_case_builder_file;
    if (components == 0 || components > PreviewComponents) {
        return Fail(ErrorCode::InvalidArgument);
    }

    if (scalar == material::IrScalar::Int) {
        const int32 value = static_cast<int32>(bits);
        const int32 values[PreviewComponents] = {value, value, value, value};
        return Take(builder_.IntConstant(Span<const int32>(values, components)));
    }

    const uint32 values[PreviewComponents] = {bits, bits, bits, bits};
    return Take(builder_.UIntConstant(Span<const uint32>(values, components)));
}

material::IrValueId WarpCaseBuilder::Interleave(material::IrValueId first,
                                                material::IrValueId second,
                                                uint8 components) noexcept {
    if (components == 1) {
        return Take(builder_.Append(Take(builder_.Append(first, second)), Zero(2)));
    }

    const material::IrValueId low =
        Take(builder_.Append(Component(first, 0), Component(second, 0)));
    const material::IrValueId high =
        Take(builder_.Append(Component(first, 1), Component(second, 1)));
    return Take(builder_.Append(low, high));
}

material::IrValueId WarpCaseBuilder::Pack(material::IrValueId value) noexcept {
    using namespace warp_case_builder_file;
    if (failed_) {
        return material::NoIrValue;
    }

    const material::IrType type = TypeOf(value);
    if (type.IsMatrix()) {
        return Fail(ErrorCode::InvalidArgument);
    }

    switch (type.scalar) {
    case material::IrScalar::Float:
        if (type.components == PreviewComponents) {
            return value;
        }

        return Take(
            builder_.Append(value, Zero(static_cast<uint8>(PreviewComponents - type.components))));
    case material::IrScalar::Bool:
        return Pack(Take(builder_.Convert(value, material::IrScalar::Float)));
    case material::IrScalar::Int:
    case material::IrScalar::UInt: {
        if (type.components > MaxInterleavedComponents) {
            return Fail(ErrorCode::InvalidArgument);
        }

        const material::IrValueId mask =
            IntegerConstant(type.scalar, PackHalfMask, type.components);
        const material::IrValueId shift =
            IntegerConstant(type.scalar, PackHalfBits, type.components);
        const material::IrValueId low =
            Take(builder_.Convert(Take(builder_.Binary(material::IrOp::BitwiseAnd, value, mask)),
                                  material::IrScalar::Float));
        const material::IrValueId shifted =
            Take(builder_.Binary(material::IrOp::BitShiftRight, value, shift));
        const material::IrValueId high =
            Take(builder_.Convert(Take(builder_.Binary(material::IrOp::BitwiseAnd, shifted, mask)),
                                  material::IrScalar::Float));
        return Interleave(low, high, type.components);
    }
    case material::IrScalar::Double: {
        if (type.components > MaxInterleavedComponents) {
            return Fail(ErrorCode::InvalidArgument);
        }

        // A = 결과에 가장 가까운 tile 배수다: −3 tile에서 시작해 (k − ½) tile 이상이면 k tile로
        // 올린다(Double 비교·Select는 CPU·GPU bit가 같아 담기가 대조를 흐리지 않는다).
        const auto splat = [this, &type](double constant) noexcept {
            const double values[MaxInterleavedComponents] = {constant, constant};
            return Take(builder_.DoubleConstant(Span<const double>(values, type.components)));
        };

        material::IrValueId base = splat(-PackTileReach * material::IrDoubleTileSize);
        for (int32 tile = -PackTileReach + 1; tile <= PackTileReach; ++tile) {
            const double multiple = static_cast<double>(tile);
            const material::IrValueId threshold =
                splat((multiple - PackTileHalf) * material::IrDoubleTileSize);
            const material::IrValueId reached =
                Take(builder_.Binary(material::IrOp::GreaterThanOrEquals, value, threshold));
            base =
                Take(builder_.Select(reached, splat(multiple * material::IrDoubleTileSize), base));
        }

        const material::IrValueId demoted =
            Take(builder_.Convert(value, material::IrScalar::Float));
        const material::IrValueId relative =
            Take(builder_.Convert(Take(builder_.Binary(material::IrOp::Subtract, value, base)),
                                  material::IrScalar::Float));
        return Interleave(demoted, relative, type.components);
    }
    default:
        return Fail(ErrorCode::InvalidArgument);
    }
}

material::IrValueId WarpCaseBuilder::PackRow(material::IrValueId matrix, uint32 row) noexcept {
    using namespace warp_case_builder_file;
    const material::IrType type = TypeOf(matrix);
    if (!type.IsMatrix() || row >= type.rows || type.rows > PreviewComponents) {
        return Fail(ErrorCode::InvalidArgument);
    }

    float basis[PreviewComponents] = {};
    basis[row] = 1.0f;
    const material::IrValueId vector = FloatVector(basis, type.rows);
    return Pack(Take(builder_.Binary(material::IrOp::MatrixMultiply, vector, matrix)));
}

void WarpCaseBuilder::AddResult(material::IrEntry entry, StringView slot,
                                material::IrValueId value) noexcept {
    if (extraCount_ >= MaxExtras) {
        Fail(ErrorCode::CapacityExceeded);
        return;
    }

    extras_[extraCount_++] = material::IrResult{entry, slot, value};
}

material::IrValueId BuildWarpUnary(WarpCaseBuilder& builder, const WarpCase& item) noexcept {
    const material::IrValueId x = builder.Typed(0, item.components, item.scalar);
    return builder.Pack(builder.Take(builder.Ir().Unary(item.op, x)));
}

material::IrValueId BuildWarpBinary(WarpCaseBuilder& builder, const WarpCase& item) noexcept {
    const material::IrValueId x = builder.Typed(0, item.components, item.scalar);
    const material::IrValueId y = builder.Typed(1, item.components, item.scalar);
    return builder.Pack(builder.Take(builder.Ir().Binary(item.op, x, y)));
}

material::IrValueId BuildWarpTernary(WarpCaseBuilder& builder, const WarpCase& item) noexcept {
    const material::IrValueId x = builder.Typed(0, item.components, item.scalar);
    const material::IrValueId y = builder.Typed(1, item.components, item.scalar);
    const material::IrValueId z = builder.Typed(2, item.components, item.scalar);
    return builder.Pack(builder.Take(builder.Ir().Ternary(item.op, x, y, z)));
}

} // namespace rocks::bake_material_warp
