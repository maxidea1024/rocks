#pragma once

#include <Animation/Blend/AnimationBlendAnalysisAngle.h>
#include <Animation/Blend/AnimationBlendAnalysisAxis.h>
#include <Animation/Blend/AnimationBlendAnalysisFunction.h>
#include <Animation/Blend/AnimationBlendAnalysisSpace.h>
#include <Animation/Blend/AnimationBlendAnalysisYaw.h>
#include <Core/Text/StringView.h>

// 애니메이션 블렌드 임포트 명세의 축 분석 설정 하나다(Docs/Design/UnrealExchange 23.5절 —
// AnimationBlendAnalysis). 기본값은 AnimationBlendAnalysis와 같다. 이름은 비어 있어도 된다.
namespace rocks {

struct BlendImportAnalysis {
    AnimationBlendAnalysisFunction function = AnimationBlendAnalysisFunction::None;
    AnimationBlendAnalysisAxis axis = AnimationBlendAnalysisAxis::PlusX;
    AnimationBlendAnalysisAngle angle = AnimationBlendAnalysisAngle::Pitch;
    StringView bone{};
    StringView socket{};
    AnimationBlendAnalysisSpace space = AnimationBlendAnalysisSpace::Component;
    StringView spaceBone{};
    StringView spaceSocket{};
    float startFraction = 0.0f;
    float endFraction = 1.0f;
    AnimationBlendAnalysisAxis boneForward = AnimationBlendAnalysisAxis::PlusX;
    AnimationBlendAnalysisAxis boneRight = AnimationBlendAnalysisAxis::PlusY;
    AnimationBlendAnalysisAxis characterForward = AnimationBlendAnalysisAxis::PlusY;
    AnimationBlendAnalysisAxis characterUp = AnimationBlendAnalysisAxis::PlusZ;
    AnimationBlendAnalysisYaw yawFrom = AnimationBlendAnalysisYaw::AimDirection;
};

} // namespace rocks
