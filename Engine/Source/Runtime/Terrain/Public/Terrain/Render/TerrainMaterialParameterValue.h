#pragma once

#include <Core/Math/Color.h>
#include <Core/Text/Name.h>
#include <Object/AssetId.h>
#include <World/Materials/RenderMaterialScene.h>

namespace rocks {

// 실행 중에 지형 머티리얼에 주는 파라미터 값 하나다(Docs/Design/Terrain 14.7.4절 TN5f1).
// TerrainProxy가 이름마다 하나를 갖고, 그 component들의 머티리얼 instance를 만들 때마다 넣는다.
struct TerrainMaterialParameterValue {
    Name parameter;
    // Scalar, Vector, Texture 가운데 하나다. 나머지 두 값은 기본값이다.
    RuntimeMaterialValueKind kind = RuntimeMaterialValueKind::Scalar;
    float scalar = 0.0f;
    LinearColor vector;
    AssetId texture;

    static TerrainMaterialParameterValue Scalar(Name parameter, float value) noexcept {
        TerrainMaterialParameterValue result;
        result.parameter = parameter;
        result.scalar = value;
        return result;
    }

    static TerrainMaterialParameterValue Vector(Name parameter, const LinearColor& value) noexcept {
        TerrainMaterialParameterValue result;
        result.parameter = parameter;
        result.kind = RuntimeMaterialValueKind::Vector;
        result.vector = value;
        return result;
    }

    static TerrainMaterialParameterValue Texture(Name parameter, AssetId value) noexcept {
        TerrainMaterialParameterValue result;
        result.parameter = parameter;
        result.kind = RuntimeMaterialValueKind::Texture;
        result.texture = value;
        return result;
    }
};

} // namespace rocks
