#pragma once

#include <Animation/Blend/AnimationBlendSmoothing.h>
#include <Base/Types.h>
#include <Core/Text/StringView.h>

// 애니메이션 블렌드 임포트 명세의 입력 축 하나다(Docs/Design/UnrealExchange 23.5절 —
// AnimationBlendAxis). 기본값은 AnimationBlendAxis와 같다.
namespace rocks {

struct BlendImportAxis {
    // 비어 있어도 된다.
    StringView name{};
    float min = 0.0f;
    float max = 100.0f;
    uint32 gridDivisions = 4;
    // 편집기가 표본을 눈금에 붙이는지다. 편집기 데이터가 없는 빌드는 버린다.
    bool snapToGrid = false;
    bool wrapInput = false;
    // 완화 설정이다. 재임포트가 보존할 수
    // 있다(AnimationBlendImportSpec::replaceSettingsOnReimport).
    AnimationBlendSmoothing smoothing = AnimationBlendSmoothing::Spring;
    float smoothingTime = 0.0f;
    float dampingRatio = 1.0f;
    float maxSpeed = 0.0f;
};

} // namespace rocks
