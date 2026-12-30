#include "TerrainLoweringValues.h"
#include "TerrainNodeLowerings.h"

#include <Core/Move.h>
#include <DeterministicMath/DeterministicMath.h>
#include <TerrainMaterial/Nodes/TerrainLayerCoordsEnums.h>

// Terrain.LayerCoords의 번역이다(Docs/Design/Terrain 14.6.3절, UE
// UMaterialExpressionLandscapeLayerCoords::Compile).
namespace rocks::terrain_material {

namespace {

using material::IrValueId;
using material::MaterialDiagnosticCode;
using material::MaterialLoweringContext;
using material::NoIrValue;

// 지형 정점의 텍스처 좌표 배치다(03-Rendering 3.1절): 0 = layer XY, 1 = XZ, 2 = YZ. 3은
// weightmap이고 MaterialLoweringContext::WeightmapTextureCoordinate가 읽는다.
constexpr int64 LayerXyCoordinate = 0;
constexpr int64 LayerXzCoordinate = 1;
constexpr int64 LayerYzCoordinate = 2;
constexpr double HalfTurnDegrees = 180.0;

struct CoordsSettings {
    int64 mapping = 0;
    int64 customUv = 0;
    float scale = 0.0f;
    float rotation = 0.0f;
    float panU = 0.0f;
    float panV = 0.0f;
};

Result<bool> ReadCoordsSettings(MaterialLoweringContext& context, CoordsSettings& out) noexcept {
    auto mapping = context.ReadInteger("mappingType", 0, out.mapping);
    auto customUv = context.ReadInteger("customUvType", 0, out.customUv);
    if (!mapping || !customUv) {
        return !mapping ? Move(mapping) : Move(customUv);
    }

    struct FloatField {
        StringView name;
        float& value;
    };
    const FloatField fields[] = {{"mappingScale", out.scale},
                                 {"mappingRotation", out.rotation},
                                 {"mappingPanU", out.panU},
                                 {"mappingPanV", out.panV}};
    bool valid = mapping.Value() && customUv.Value();
    for (const FloatField& field : fields) {
        auto read = context.ReadFloat(field.name, 0.0f, field.value);
        if (!read) {
            return read;
        }

        valid = valid && read.Value();
    }

    return Result<bool>::Success(valid);
}

// 그대로 낼 좌표다. 값이 enum 밖이면 NoIrValue다(부르는 쪽이 진단한다).
Result<IrValueId> CustomCoordinate(MaterialLoweringContext& context,
                                   TerrainCustomUvType type) noexcept {
    switch (type) {
    case TerrainCustomUvType::CustomUv0:
        return context.TextureCoordinate(LayerXyCoordinate);
    case TerrainCustomUvType::CustomUv1:
        return context.TextureCoordinate(LayerXzCoordinate);
    case TerrainCustomUvType::CustomUv2:
        return context.TextureCoordinate(LayerYzCoordinate);
    case TerrainCustomUvType::WeightmapUv:
        return context.WeightmapTextureCoordinate();
    case TerrainCustomUvType::None:
        break;
    }

    return Result<IrValueId>::Success(NoIrValue);
}

// 변환하기 전의 좌표다. 값이 enum 밖이면 NoIrValue다(부르는 쪽이 진단한다).
IrValueId MappedCoordinate(MaterialLoweringContext& context, LoweringValues& values,
                           TerrainCoordMappingType type) noexcept {
    switch (type) {
    case TerrainCoordMappingType::Auto:
    case TerrainCoordMappingType::XY:
        return values.Take(context.TextureCoordinate(LayerXyCoordinate));
    case TerrainCoordMappingType::XZ:
        return values.Take(context.TextureCoordinate(LayerXzCoordinate));
    case TerrainCoordMappingType::YZ: {
        const uint8 second[] = {1};
        const IrValueId y = values.Take(
            context.Swizzle(values.Take(context.TextureCoordinate(LayerXyCoordinate)), second));
        const IrValueId z = values.Take(
            context.Swizzle(values.Take(context.TextureCoordinate(LayerXzCoordinate)), second));
        return values.Take(context.Append(y, z));
    }
    }

    return NoIrValue;
}

} // namespace

Result<void> LowerLayerCoords(MaterialLoweringContext& context) noexcept {
    CoordsSettings settings;
    auto read = ReadCoordsSettings(context, settings);
    if (!read || !read.Value()) {
        return read ? Result<void>::Success() : Result<void>::Failure(read.Error());
    }

    const auto customUv = static_cast<TerrainCustomUvType>(settings.customUv);
    if (customUv != TerrainCustomUvType::None) {
        auto uv = CustomCoordinate(context, customUv);
        if (!uv) {
            return Result<void>::Failure(uv.Error());
        }

        return uv.Value() != NoIrValue
                   ? context.Output("Result", uv.Value())
                   : context.Error(MaterialDiagnosticCode::InvalidProperty, StringView(),
                                   "Custom UV type is out of range");
    }

    LoweringValues values;
    const IrValueId base =
        MappedCoordinate(context, values, static_cast<TerrainCoordMappingType>(settings.mapping));
    if (values.Failed()) {
        return values.Failure();
    }

    if (base == NoIrValue) {
        return context.Error(MaterialDiagnosticCode::InvalidProperty, StringView(),
                             "Mapping type is out of range");
    }

    const double scale = settings.scale == 0.0f ? 1.0 : 1.0 / static_cast<double>(settings.scale);
    const double halfTurns = static_cast<double>(settings.rotation) / HalfTurnDegrees;
    const float cosine = static_cast<float>(deterministic::CosPi(halfTurns) * scale);
    const float sine = static_cast<float>(deterministic::SinPi(halfTurns) * scale);
    const float uAxis[] = {cosine, sine};
    // 0에서 빼므로 회전이 없을 때 음수 0이 되지 않는다.
    const float vAxis[] = {0.0f - sine, cosine};
    const float pan[] = {settings.panU, settings.panV};
    const IrValueId u = values.Take(context.Dot(base, values.Take(context.FloatConstant(uAxis))));
    const IrValueId v = values.Take(context.Dot(base, values.Take(context.FloatConstant(vAxis))));
    const IrValueId result = values.Take(
        context.Add(values.Take(context.Append(u, v)), values.Take(context.FloatConstant(pan))));
    return values.Failed() ? values.Failure() : context.Output("Result", result);
}

} // namespace rocks::terrain_material
