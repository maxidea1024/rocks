#pragma once

#include <IgnisCore/Scene/BakeBlendMode.h>
#include <IgnisCore/Scene/BakeSurfaceChannels.h>

namespace rocks {

// 머티리얼 조합 하나의 표면이다(Docs/Design/Ignis 14.9.5·14.9.9절). BakeScene::materialCombos와
// 같은 번호다. 재질 공간 채널은 여기 있고 hit의 UV0으로 읽는다(SampleBakeSurfaceWrap). 인스턴스
// 공간 채널(BakeMaterialCombo::instanceChannels)은 여기 없고 BakeScene::instanceSurfaces에 있다.
// 나머지 필드는 두 공간 모두 여기 것을 쓴다.
struct BakeMaterialSurface {
    explicit BakeMaterialSurface(Allocator& allocator) noexcept : channels(allocator) {
    }

    BakeBlendMode blendMode = BakeBlendMode::Opaque;
    bool twoSided = false;
    // Translucent 계열이 색 투과 대신 alpha test 그림자를 만든다(유효 MaterialLightBakeSettings).
    bool castShadowAsMasked = false;
    // opacity 채널의 통과 기준이다(유효 opacityMaskClipValue — 표본한 값이 이보다 작으면 뚫린다).
    float opacityClip = 0.0f;
    // 머티리얼의 굽기 배율이다(유효 MaterialLightBakeSettings). 채널에는 곱하지 않은 값이 있고,
    // 표본할 때 인스턴스 배율과 함께 곱한다. 유한한 0 이상이다.
    float diffuseBoost = 1.0f;
    float emissiveBoost = 1.0f;
    BakeSurfaceChannels channels;
};

} // namespace rocks
