#pragma once

#include <Core/Math/Vector2.h>
#include <Core/Optional.h>
#include <Object/AssetId.h>

// 애니메이션 블렌드 임포트 명세의 표본 하나다(Docs/Design/UnrealExchange 23.5절 —
// AnimationBlendSample). 클립을 번호 대신 에셋 id로 가리킨다.
namespace rocks {

struct BlendImportSample {
    // AnimationClip 에셋이다(필수).
    AssetId clip{};
    // 축 값이다. 축이 하나면 y는 0이다.
    Vec2 position{};
    float rateScale = 1.0f;
    // 한 장만 쓰는 표본의 클립 시간(초)이다. 비어 있으면 클립을 재생한다.
    Optional<float> singleFrameTime{};
    // 편집기가 모든 표본을 분석할 때 이 표본도 옮기는지다. 편집기 데이터가 없는 빌드는 버린다.
    bool includeInAnalyzeAll = true;
};

} // namespace rocks
