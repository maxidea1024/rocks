#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::material {

// 좌표 성분 하나에 붙는 인수의 최대 수다. 더 많으면 재지 않는다.
inline constexpr uint32 MaxMaterialTextureSampleFactors = 4;

// 텍스처 좌표의 배율에 곱하거나 나누는 파라미터다(Docs/Design/TextureStreaming 5.7.6절). 값은
// 인스턴스마다 다르므로 번역은 어느 파라미터인지만 적는다.
ROCKS_STRUCT()
struct MaterialTextureSampleFactor {
    ROCKS_GENERATED_BODY()

    // MaterialArtifact::parameters 번호다.
    ROCKS_PROPERTY() uint32 parameter = 0;
    // 파라미터 값의 성분이다(0–3).
    ROCKS_PROPERTY() uint8 component = 0;
    // 붙는 좌표 성분이다(MaterialTextureSample::slopes의 행).
    ROCKS_PROPERTY() uint8 row = 0;
    // 참이면 나눈다.
    ROCKS_PROPERTY() bool divides = false;
};

} // namespace rocks::material
