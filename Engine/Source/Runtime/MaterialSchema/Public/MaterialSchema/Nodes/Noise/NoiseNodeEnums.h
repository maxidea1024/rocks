#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

// Noise 범주 노드 속성의 열거다(Docs/Design/MaterialSystem 19.13.2절). 값 번호와 뜻은
// UE 5.8 열거와 같고 이름은 UE 접두를 뗀 나머지다. UE의 숨은 값과 _MAX 표지는 두지 않는다. 저장
// 형식이라 바꾸지 않는다.
namespace rocks::material {

// NoiseFunction 값이다(UE ENoiseFunction — RE/Public/Materials/MaterialExpressionNoise.h).
ROCKS_ENUM()
enum class NoiseFunction : uint8 {
    SimplexTex ROCKS_ENUMERATOR(DisplayName = "Simplex - Texture Based") = 0,
    GradientTex ROCKS_ENUMERATOR(DisplayName = "Gradient - Texture Based") = 1,
    GradientTex3D ROCKS_ENUMERATOR(DisplayName = "Fast Gradient - 3D Texture") = 2,
    GradientALU ROCKS_ENUMERATOR(DisplayName = "Gradient - Computational") = 3,
    ValueALU ROCKS_ENUMERATOR(DisplayName = "Value - Computational") = 4,
    VoronoiALU ROCKS_ENUMERATOR(DisplayName = "Voronoi") = 5
};

// VectorNoiseFunction 값이다(UE EVectorNoiseFunction —
// RE/Public/Materials/MaterialExpressionVectorNoise.h).
ROCKS_ENUM()
enum class VectorNoiseFunction : uint8 {
    CellnoiseALU ROCKS_ENUMERATOR(DisplayName = "Cellnoise") = 0,
    VectorALU ROCKS_ENUMERATOR(DisplayName = "Perlin 3D Noise") = 1,
    GradientALU ROCKS_ENUMERATOR(DisplayName = "Perlin Gradient") = 2,
    CurlALU ROCKS_ENUMERATOR(DisplayName = "Perlin Curl") = 3,
    VoronoiALU ROCKS_ENUMERATOR(DisplayName = "Voronoi") = 4
};

} // namespace rocks::material
