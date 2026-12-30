#pragma once

#include <MaterialSchema/Nodes/Noise/NoiseNodeEnums.h>
#include <MaterialSchema/Nodes/Vectors/VectorsNodeEnums.h>
#include <Meta/Annotations.h>

// Vector Noise 노드의 속성이다(Docs/Design/MaterialSystem 19.6·19.13절, UE
// UMaterialExpressionVectorNoise — RE/Public/Materials/MaterialExpressionVectorNoise.h).
// 이름·기본값은 UE와 같다(b 접두를 떼고 camelCase).
namespace rocks::material {

ROCKS_STRUCT()
struct VectorNoiseProperties {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Vector Noise")
    PositionOrigin worldPositionOriginType = PositionOrigin::Absolute;
    ROCKS_PROPERTY(Edit, Category = "Vector Noise", DisplayName = "Function")
    VectorNoiseFunction noiseFunction = VectorNoiseFunction::CellnoiseALU;
    ROCKS_PROPERTY(Edit, Category = "Vector Noise", SliderMin = 1, SliderMax = 4,
                   EnableIf = "noiseFunction == VectorNoiseFunction::VoronoiALU")
    int32 quality = 1;
    ROCKS_PROPERTY(Edit, Category = "Vector Noise") bool tiling = false;
    ROCKS_PROPERTY(Edit, Category = "Vector Noise", SliderMin = 4, EnableIf = "tiling")
    uint32 tileSize = 300;
};

} // namespace rocks::material
