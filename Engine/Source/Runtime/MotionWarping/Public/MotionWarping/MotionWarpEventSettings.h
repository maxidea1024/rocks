#pragma once

#include <Animation/Composition/BlendEasing.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Text/Name.h>
#include <Curves/TangentCurve.h>
#include <MotionWarping/MotionWarpPointSource.h>
#include <MotionWarping/MotionWarpRotationMethod.h>
#include <MotionWarping/MotionWarpRotationType.h>

namespace rocks {

// 구간 하나의 설정이다. 구간의 끝에서 Actor가 목표의 자리와 방향에 있게 한다(Docs/Design/
// MotionWarping 2.1절 — UE URootMotionModifier_SkewWarp).
struct MotionWarpEventSettings {
    explicit MotionWarpEventSettings(Allocator& allocator) noexcept
        : addedTranslationCurve(allocator) {
    }

    // 목표의 이름이다.
    Name target;

    // 목표에 놓을 기준점이다. None이면 root다.
    MotionWarpPointSource pointSource = MotionWarpPointSource::None;
    // Fixed일 때의 기준점이다. 메시 컴포넌트의 공간이고 root 트랙과 같다.
    Transform3f pointTransform = Transform3f::Identity();
    // Bone일 때의 본이다.
    Name pointBone;

    // 이동을 맞춘다.
    bool warpTranslation = true;
    // 높이는 애니메이션 그대로 둔다.
    bool ignoreHeight = true;
    // 참이면 발(메시의 원점)을, 거짓이면 Actor의 높이를 목표에 맞춘다.
    bool alignFeet = true;
    // 애니메이션에 이동이 없거나 갔다가 돌아올 때 목표까지의 거리를 나누는 곡선이다.
    BlendEasing addedTranslationEasing = BlendEasing::Hermite;
    // addedTranslationEasing이 Custom일 때의 커브다. 키가 있고 마지막 값이 1이어야 한다.
    TangentCurve addedTranslationCurve;
    // 원래 이동 속도의 몇 배까지 허용하는지다. 0이면 제한이 없다.
    float maxSpeedRatio = 0.0f;

    // 방향을 맞춘다.
    bool warpRotation = true;
    MotionWarpRotationType rotationType = MotionWarpRotationType::Target;
    MotionWarpRotationMethod rotationMethod = MotionWarpRotationMethod::Slerp;
    // 맞추기 시작한 자리부터 구간의 끝까지에서 이 비율 안에 회전을 마친다. (0, 1]
    float rotationTimeRatio = 1.0f;
    // 회전 속도의 상한이다(도/초, 애니메이션 시간). Slerp는 쓰지 않고, Scale에서 0은 제한 없음이다.
    float maxRotationRate = 0.0f;
    // 목표의 방향에 더하는 회전이다(World의 축).
    Rotator<double> rotationOffset;

    // 구간의 끝이 아니라 애니메이션의 움직임이 끝나는 자리에서 목표에 닿게 한다.
    bool arriveAtAnimationEnd = false;
};

} // namespace rocks
