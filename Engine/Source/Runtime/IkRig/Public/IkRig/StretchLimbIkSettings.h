#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <IkRig/StretchLimbIkBone.h>
#include <IkRig/StretchLimbSquashMode.h>
#include <Meta/Annotations.h>

namespace rocks {

// 늘이기 솔버의 설정이다(Docs/Design/IkRig 3.3절 — UE FIKRigStretchLimbSettings).
ROCKS_STRUCT()
struct StretchLimbIkSettings {
    ROCKS_GENERATED_BODY()

    explicit StretchLimbIkSettings(Allocator& allocator) noexcept : bones(allocator) {
    }

    // 사슬의 처음과 끝이다. 본이 둘부터 된다.
    ROCKS_PROPERTY(Edit, Category = "Stretch Limb") Name startBone;
    ROCKS_PROPERTY(Edit, Category = "Stretch Limb") Name endBone;
    ROCKS_PROPERTY(Edit, Category = "Stretch Limb") Name goal;
    ROCKS_PROPERTY(Edit, Category = "Stretch Limb") bool allowsStretching = true;
    // 원래 길이보다 더 늘어날 수 있는 거리다(cm). 음수면 끝이 없다.
    ROCKS_PROPERTY(Edit, Category = "Stretch Limb", Units = "Centimeters",
                   EnableIf = "allowsStretching")
    float maxStretchDistance = -1.0f;
    // 원래 길이의 이 비율까지는 늘이지 않고 편다(0.1–1).
    ROCKS_PROPERTY(Edit, Category = "Stretch Limb", Min = 0.1, Max = 1,
                   EnableIf = "allowsStretching")
    float stretchStartPercent = 0.95f;
    // 사슬 전체를 먼저 목표 쪽으로 돌린다.
    ROCKS_PROPERTY(Edit, Category = "Stretch Limb") bool orientsToGoal = true;
    // 끝 본을 목표의 회전으로 돌리는 정도다(0–1).
    ROCKS_PROPERTY(Edit, Category = "Stretch Limb", Min = 0, Max = 1) float endRotationAlpha = 1.0f;
    // 길이를 맞추려고 되풀이하는 수다(0–100).
    ROCKS_PROPERTY(Edit, Category = "Stretch Limb", Min = 0, Max = 100) int32 iterations = 8;
    ROCKS_PROPERTY(Edit, Category = "Stretch Limb")
    StretchLimbSquashMode squashMode = StretchLimbSquashMode::Uniform;
    // 완전히 접었을 때 바깥으로 미는 거리다(cm).
    ROCKS_PROPERTY(Edit, Category = "Stretch Limb", Units = "Centimeters",
                   EnableIf = "squashMode != StretchLimbSquashMode::None")
    float squashStrength = 50.0f;
    // 본마다 미는 방향이다. 적지 않은 본은 굽은 쪽으로 민다.
    ROCKS_PROPERTY(Edit, Category = "Stretch Limb",
                   EnableIf = "squashMode != StretchLimbSquashMode::None")
    Array<StretchLimbIkBone> bones;
};

} // namespace rocks
