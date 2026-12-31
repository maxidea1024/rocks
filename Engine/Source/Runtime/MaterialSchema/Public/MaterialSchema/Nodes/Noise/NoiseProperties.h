#pragma once

#include <MaterialSchema/Nodes/Noise/NoiseNodeEnums.h>
#include <MaterialSchema/Nodes/Vectors/VectorsNodeEnums.h>
#include <Meta/Annotations.h>

// Noise 노드의 속성이다(Docs/Design/MaterialSystem 19.6·19.13절, UE UMaterialExpressionNoise —
// RE/Public/Materials/MaterialExpressionNoise.h). 이름·기본값은 UE와 같다(b 접두를 떼고 camelCase).
namespace rocks::material {

ROCKS_STRUCT()
struct NoiseProperties {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Noise")
    PositionOrigin worldPositionOriginType = PositionOrigin::Absolute;
    ROCKS_PROPERTY(Edit, Category = "Noise") float scale = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Noise", SliderMin = 1, SliderMax = 4,
                   EnableIf = "noiseFunction == NoiseFunction::VoronoiALU")
    int32 quality = 1;
    ROCKS_PROPERTY(Edit, Category = "Noise", DisplayName = "Function")
    NoiseFunction noiseFunction = NoiseFunction::SimplexTex;
    ROCKS_PROPERTY(Edit, Category = "Noise") bool turbulence = true;
    ROCKS_PROPERTY(Edit, Category = "Noise", SliderMin = 1, SliderMax = 10) int32 levels = 6;
    ROCKS_PROPERTY(Edit, Category = "Noise") float outputMin = -1.0f;
    ROCKS_PROPERTY(Edit, Category = "Noise") float outputMax = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Noise", SliderMin = 2, SliderMax = 8) float levelScale = 2.0f;
    ROCKS_PROPERTY(Edit, Category = "Noise",
                   EnableIf =
                       "noiseFunction == NoiseFunction::GradientALU || noiseFunction == "
                       "NoiseFunction::ValueALU || noiseFunction == NoiseFunction::GradientTex || "
                       "noiseFunction == NoiseFunction::VoronoiALU")
    bool tiling = false;
    ROCKS_PROPERTY(Edit, Category = "Noise", SliderMin = 4,
                   EnableIf =
                       "tiling && (noiseFunction == NoiseFunction::GradientALU || noiseFunction == "
                       "NoiseFunction::ValueALU || noiseFunction == NoiseFunction::GradientTex || "
                       "noiseFunction == NoiseFunction::VoronoiALU)")
    uint32 repeatSize = 512;
};

} // namespace rocks::material
