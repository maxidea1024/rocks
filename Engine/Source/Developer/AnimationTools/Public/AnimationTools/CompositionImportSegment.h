#pragma once

#include <Base/Types.h>
#include <Object/AssetId.h>

// 컴포지션 임포트 명세의 세그먼트 하나다(Docs/Design/UnrealExchange 21.5절 —
// AnimationCompositionSegment). 클립을 번호 대신 에셋 id로 가리킨다.
namespace rocks {

struct CompositionImportSegment {
    // AnimationClip 에셋이다(필수).
    AssetId clip{};
    // 클립에서 쓰는 범위(클립 시간 기준 초)다.
    float clipStartTime = 0.0f;
    float clipEndTime = 0.0f;
    float playRate = 1.0f;
    uint32 loopCount = 1;
};

} // namespace rocks
