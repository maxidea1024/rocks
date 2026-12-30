#pragma once

#include <Animation/ClipEventSettings.h>
#include <Animation/Composition/BlendEasing.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Text/Name.h>
#include <Curves/TangentCurve.h>
#include <MotionWarping/MotionWarpPointSource.h>
#include <MotionWarping/MotionWarpRotationMethod.h>
#include <MotionWarping/MotionWarpRotationType.h>

namespace rocks {

// 구간 하나의 설정이다. 길이가 있는 ClipEvent의 settings에 싣는다. 구간의 끝에서 Actor가 목표의
// 자리와 방향에 있게 한다(Docs/Design/MotionWarping 2.1절 — UE URootMotionModifier_SkewWarp).
//
// 사용 예(코드로 구간을 만들 때):
//   ClipEvent event;
//   event.time = 0.2f;
//   event.duration = 0.5f;
//   if (auto made = event.settings.Emplace<MotionWarpEventSettings>(types, allocator); !made) {...}
//   event.settings.Get<MotionWarpEventSettings>()->target = ledge;
ROCKS_STRUCT()
struct MotionWarpEventSettings : ClipEventSettings {
    ROCKS_GENERATED_BODY()

    explicit MotionWarpEventSettings(Allocator& allocator) noexcept
        : addedTranslationCurve(allocator) {
    }

    // 목표의 이름이다. 비어 있으면 쿠킹이 거부한다.
    ROCKS_PROPERTY(Edit, Category = "Target", DisplayName = "Warp Target Name",
                   Help = "Name of the target that the game sets on the motion warping component.")
    Name target;

    // 목표에 놓을 기준점이다. None이면 root다.
    ROCKS_PROPERTY(Edit, Category = "Warp Point", DisplayName = "Warp Point Provider",
                   Help = "The point of the animation that is placed on the target.")
    MotionWarpPointSource pointSource = MotionWarpPointSource::None;
    // Fixed일 때의 기준점이다. 메시 컴포넌트의 공간이고 root 트랙과 같다.
    ROCKS_PROPERTY(Edit, Category = "Warp Point", DisplayName = "Warp Point Transform",
                   ShowIf = "pointSource == MotionWarpPointSource::Fixed")
    Transform3f pointTransform = Transform3f::Identity();
    // Bone일 때의 본이다.
    ROCKS_PROPERTY(Edit, Category = "Warp Point", DisplayName = "Warp Point Bone",
                   ShowIf = "pointSource == MotionWarpPointSource::Bone")
    Name pointBone;

    // 이동을 맞춘다.
    ROCKS_PROPERTY(Edit, Category = "Translation") bool warpTranslation = true;
    // 높이는 애니메이션 그대로 둔다.
    ROCKS_PROPERTY(Edit, Category = "Translation", ShowIf = "warpTranslation",
                   Help = "Keeps the height of the animation.")
    bool ignoreHeight = true;
    // 참이면 발(메시의 원점)을, 거짓이면 Actor의 높이를 목표에 맞춘다.
    ROCKS_PROPERTY(Edit, Category = "Translation", ShowIf = "warpTranslation",
                   Help = "Aligns the feet with the target instead of the actor location.")
    bool alignFeet = true;
    // 애니메이션에 이동이 없거나 갔다가 돌아올 때 목표까지의 거리를 나누는 곡선이다.
    ROCKS_PROPERTY(Edit, Category = "Translation", ShowIf = "warpTranslation",
                   Help = "Spreads the distance to the target when the animation does not move.")
    BlendEasing addedTranslationEasing = BlendEasing::Hermite;
    // addedTranslationEasing이 Custom일 때의 커브다. 키가 있고 마지막 값이 1이어야 한다.
    ROCKS_PROPERTY(Edit, Category = "Translation",
                   ShowIf = "warpTranslation && addedTranslationEasing == BlendEasing::Custom")
    TangentCurve addedTranslationCurve;
    // 원래 이동 속도의 몇 배까지 허용하는지다. 0이면 제한이 없다.
    ROCKS_PROPERTY(Edit, Category = "Translation", Min = 0, ShowIf = "warpTranslation",
                   Help = "Limit as a multiple of the speed of the animation. 0 is no limit.")
    float maxSpeedRatio = 0.0f;

    // 방향을 맞춘다.
    ROCKS_PROPERTY(Edit, Category = "Rotation") bool warpRotation = true;
    ROCKS_PROPERTY(Edit, Category = "Rotation", ShowIf = "warpRotation")
    MotionWarpRotationType rotationType = MotionWarpRotationType::Target;
    ROCKS_PROPERTY(Edit, Category = "Rotation", ShowIf = "warpRotation")
    MotionWarpRotationMethod rotationMethod = MotionWarpRotationMethod::Slerp;
    // 맞추기 시작한 자리부터 구간의 끝까지에서 이 비율 안에 회전을 마친다. (0, 1]
    ROCKS_PROPERTY(Edit, Category = "Rotation", Min = 0, Max = 1, ShowIf = "warpRotation",
                   Help = "Share of the window in which the rotation finishes.")
    float rotationTimeRatio = 1.0f;
    // 회전 속도의 상한이다(도/초, 애니메이션 시간). Slerp는 쓰지 않고, Scale에서 0은 제한 없음이다.
    ROCKS_PROPERTY(Edit, Category = "Rotation", Min = 0, Units = "DegreesPerSecond",
                   ShowIf = "warpRotation && rotationMethod != MotionWarpRotationMethod::Slerp")
    float maxRotationRate = 0.0f;
    // 목표의 방향에 더하는 회전이다(World의 축).
    ROCKS_PROPERTY(Edit, Category = "Rotation", ShowIf = "warpRotation")
    Rotator<double> rotationOffset;

    // 구간의 끝이 아니라 애니메이션의 움직임이 끝나는 자리에서 목표에 닿게 한다.
    ROCKS_PROPERTY(Edit, Category = "Target",
                   Help = "Reaches the target where the motion of the animation ends instead of at "
                          "the end of the window.")
    bool arriveAtAnimationEnd = false;
};

} // namespace rocks
