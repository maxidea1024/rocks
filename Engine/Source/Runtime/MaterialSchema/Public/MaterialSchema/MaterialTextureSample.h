#pragma once

#include <Base/Types.h>
#include <MaterialSchema/MaterialTextureSampleKind.h>
#include <Meta/Annotations.h>

namespace rocks::material {

// 좌표 성분의 최대 수다(3D 텍스처).
ROCKS_CONSTANT inline constexpr uint32 MaterialTextureSampleRows = 3;
// 계수의 수다(성분마다 U와 V).
ROCKS_CONSTANT inline constexpr uint32 MaterialTextureSampleSlopes = MaterialTextureSampleRows * 2;

// 머티리얼이 텍스처를 읽는 방식 하나다(Docs/Design/TextureStreaming 5.7.6절). 텍스처 스트리밍이
// 메시의 UV 밀도와 함께 화면에 필요한 mip을 정하는 데 쓴다. 셰이더는 읽지 않는다.
//
// Measured면 좌표의 r번째 성분이 slopes[2r] × U + slopes[2r + 1] × V + 상수다. 그 행에 붙은 인수
// (MaterialTextureSampleFactor)를 곱하거나 나눈 것이 실제 계수다. 배율은
// MaterialTextureSampleScale로 구한다.
ROCKS_STRUCT()
struct MaterialTextureSample {
    ROCKS_GENERATED_BODY()

    // MaterialArtifact::textures 번호다.
    ROCKS_PROPERTY() uint32 texture = 0;
    ROCKS_PROPERTY() MaterialTextureSampleKind kind = MaterialTextureSampleKind::Unmeasured;
    // 메시 UV 채널이다(0–7). 아래 필드와 함께 Measured일 때만 뜻이 있다.
    ROCKS_PROPERTY() uint8 uvChannel = 0;
    ROCKS_PROPERTY()
    float slopes[MaterialTextureSampleSlopes] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    // MaterialArtifact::textureSampleFactors의 범위다.
    ROCKS_PROPERTY() uint32 firstFactor = 0;
    ROCKS_PROPERTY() uint32 factorCount = 0;
};

} // namespace rocks::material
