#pragma once

#include <Animation/Blend/AnimationBlendAnalysisAngle.h>
#include <Animation/Blend/AnimationBlendAnalysisAxis.h>
#include <Animation/Blend/AnimationBlendAnalysisFunction.h>
#include <Animation/Blend/AnimationBlendAnalysisSpace.h>
#include <Animation/Blend/AnimationBlendAnalysisYaw.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 축 하나의 값을 클립에서 재는 설정이다(UE UAnalysisProperties와 그 파생 —
// Docs/Design/AnimationBlend 10.4절). 편집기만 쓴다. function이 쓰지 않는 칸은 화면에서 숨기고 값은
// 남긴다. 함수를 바꿨다가 되돌려도 앞의 값이 그대로다. 기본값은 UE와 같다.
//
// 사용 예(발의 속도로 걷기와 달리기를 놓기):
//   AnimationBlendAnalysis speed;
//   speed.function = AnimationBlendAnalysisFunction::Velocity;
//   speed.axis = AnimationBlendAnalysisAxis::MinusX;      // 땅에 닿은 발은 뒤로 간다
//   speed.bone = footName;
//   speed.endFraction = 0.5f;                             // 발이 닿아 있는 구간
ROCKS_STRUCT()
struct AnimationBlendAnalysis {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Analysis")
    AnimationBlendAnalysisFunction function = AnimationBlendAnalysisFunction::None;
    // 위치와 빠르기를 재는 함수가 값을 읽을 축이다.
    ROCKS_PROPERTY(Edit, Category = "Analysis",
                   ShowIf = "function == AnimationBlendAnalysisFunction::Position || "
                            "function == AnimationBlendAnalysisFunction::DeltaPosition || "
                            "function == AnimationBlendAnalysisFunction::Velocity || "
                            "function == AnimationBlendAnalysisFunction::AngularVelocity")
    AnimationBlendAnalysisAxis axis = AnimationBlendAnalysisAxis::PlusX;
    // 방향을 재는 함수가 값을 읽을 각이다.
    ROCKS_PROPERTY(Edit, Category = "Analysis",
                   ShowIf = "function == AnimationBlendAnalysisFunction::Orientation || "
                            "function == AnimationBlendAnalysisFunction::DeltaOrientation || "
                            "function == AnimationBlendAnalysisFunction::OrientationRate")
    AnimationBlendAnalysisAngle angle = AnimationBlendAnalysisAngle::Pitch;
    // 잴 자리다. socket이 있으면 그것을 쓰고 bone은 보지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Analysis",
                   ShowIf = "function != AnimationBlendAnalysisFunction::None")
    Name bone;
    ROCKS_PROPERTY(Edit, Category = "Analysis",
                   ShowIf = "function != AnimationBlendAnalysisFunction::None")
    Name socket;
    ROCKS_PROPERTY(Edit, Category = "Analysis",
                   ShowIf = "function != AnimationBlendAnalysisFunction::None")
    AnimationBlendAnalysisSpace space = AnimationBlendAnalysisSpace::Component;
    // space가 Component가 아닐 때의 기준 자리다. spaceSocket이 있으면 그것을 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Analysis", DisplayName = "Space Bone",
                   ShowIf = "function != AnimationBlendAnalysisFunction::None && "
                            "space != AnimationBlendAnalysisSpace::Component")
    Name spaceBone;
    ROCKS_PROPERTY(Edit, Category = "Analysis", DisplayName = "Space Socket",
                   ShowIf = "function != AnimationBlendAnalysisFunction::None && "
                            "space != AnimationBlendAnalysisSpace::Component")
    Name spaceSocket;
    // 클립에서 잴 구간이다(0에서 1). 끝이 처음보다 앞이면 처음과 같은 것으로 본다.
    ROCKS_PROPERTY(Edit, Category = "Analysis", DisplayName = "Start Time Fraction",
                   ShowIf = "function != AnimationBlendAnalysisFunction::None", Min = 0, Max = 1)
    float startFraction = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Analysis", DisplayName = "End Time Fraction",
                   ShowIf = "function != AnimationBlendAnalysisFunction::None", Min = 0, Max = 1)
    float endFraction = 1.0f;
    // 잴 본에서 앞과 오른쪽을 가리키는 축이다.
    ROCKS_PROPERTY(Edit, Category = "Analysis", DisplayName = "Bone Facing Axis",
                   ShowIf = "function == AnimationBlendAnalysisFunction::Orientation || "
                            "function == AnimationBlendAnalysisFunction::DeltaOrientation || "
                            "function == AnimationBlendAnalysisFunction::OrientationRate")
    AnimationBlendAnalysisAxis boneForward = AnimationBlendAnalysisAxis::PlusX;
    ROCKS_PROPERTY(Edit, Category = "Analysis", DisplayName = "Bone Right Axis",
                   ShowIf = "function == AnimationBlendAnalysisFunction::Orientation || "
                            "function == AnimationBlendAnalysisFunction::DeltaOrientation || "
                            "function == AnimationBlendAnalysisFunction::OrientationRate")
    AnimationBlendAnalysisAxis boneRight = AnimationBlendAnalysisAxis::PlusY;
    // 기준 자리에서 캐릭터의 앞과 위를 가리키는 축이다.
    ROCKS_PROPERTY(Edit, Category = "Analysis", DisplayName = "Character Facing Axis",
                   ShowIf = "function == AnimationBlendAnalysisFunction::Orientation || "
                            "function == AnimationBlendAnalysisFunction::DeltaOrientation || "
                            "function == AnimationBlendAnalysisFunction::OrientationRate")
    AnimationBlendAnalysisAxis characterForward = AnimationBlendAnalysisAxis::PlusY;
    ROCKS_PROPERTY(Edit, Category = "Analysis", DisplayName = "Character Up Axis",
                   ShowIf = "function == AnimationBlendAnalysisFunction::Orientation || "
                            "function == AnimationBlendAnalysisFunction::DeltaOrientation || "
                            "function == AnimationBlendAnalysisFunction::OrientationRate")
    AnimationBlendAnalysisAxis characterUp = AnimationBlendAnalysisAxis::PlusZ;
    ROCKS_PROPERTY(Edit, Category = "Analysis", DisplayName = "Yaw Calculation",
                   ShowIf = "function == AnimationBlendAnalysisFunction::Orientation || "
                            "function == AnimationBlendAnalysisFunction::DeltaOrientation || "
                            "function == AnimationBlendAnalysisFunction::OrientationRate")
    AnimationBlendAnalysisYaw yawFrom = AnimationBlendAnalysisYaw::AimDirection;
};

} // namespace rocks
