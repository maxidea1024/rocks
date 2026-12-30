#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 두 손의 목표를 무기에 맞추는 step의 설정이다(Docs/Design/PoseRetarget 4.2절 — UE
// FIKRetargetWeaponGoalsOpSettings). 본은 모두 대상의 것이다. 비운 본은 쓰지 않는다.
ROCKS_STRUCT()
struct WeaponGoalStepSettings {
    ROCKS_GENERATED_BODY()

    // 전체 세기다(0–1). 0이면 아무것도 하지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Weapon", Min = 0, Max = 1) float alpha = 1.0f;

    // 무기 본들과 총의 IK 본을 키운다.
    ROCKS_PROPERTY(Edit, Category = "Weapon") bool scalesWeapon = true;
    // 리타깃 pose의 크기에 곱한다(0.01 이상).
    ROCKS_PROPERTY(Edit, Category = "Weapon", Min = 0.01, EnableIf = "scalesWeapon")
    float weaponScale = 1.0f;

    // 총의 IK 본을 두 손 사이로 옮긴다. 0이면 왼손, 1이면 오른손이다.
    ROCKS_PROPERTY(Edit, Category = "Weapon", DisplayName = "Snap IK Hand Gun")
    bool snapsIkHandGun = true;
    ROCKS_PROPERTY(Edit, Category = "Weapon", Min = 0, Max = 1, EnableIf = "snapsIkHandGun")
    float gunHandAlpha = 1.0f;

    // 손의 목표를 손마다의 IK 본으로 섞는 세기다(0–1).
    ROCKS_PROPERTY(Edit, Category = "Hands", Min = 0, Max = 1) float leftHandAlpha = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Hands", Min = 0, Max = 1) float rightHandAlpha = 1.0f;

    // 손 본이다. 이 본에 놓인 IK 목표를 고친다.
    ROCKS_PROPERTY(Edit, Category = "Bones") Name leftHandBone;
    ROCKS_PROPERTY(Edit, Category = "Bones") Name rightHandBone;
    // 무기를 쥔 자리를 담은 본과, 무기에 대한 두 손의 자리를 담은 본이다.
    ROCKS_PROPERTY(Edit, Category = "Bones", DisplayName = "IK Hand Gun Bone") Name ikHandGunBone;
    ROCKS_PROPERTY(Edit, Category = "Bones", DisplayName = "Left IK Hand Bone")
    Name leftIkHandBone;
    ROCKS_PROPERTY(Edit, Category = "Bones", DisplayName = "Right IK Hand Bone")
    Name rightIkHandBone;
    // 무기가 붙는 본이다. 크기만 바꾼다.
    ROCKS_PROPERTY(Edit, Category = "Bones") Name leftWeaponBone;
    ROCKS_PROPERTY(Edit, Category = "Bones") Name rightWeaponBone;
    ROCKS_PROPERTY(Edit, Category = "Bones") Name leftHandAttachBone;
    ROCKS_PROPERTY(Edit, Category = "Bones") Name rightHandAttachBone;
    // 거짓이면 메시에 없는 본을 알리지 않는다. 무기가 없는 메시와 함께 쓸 때 끈다.
    ROCKS_PROPERTY(Edit, Category = "Bones") bool reportsMissingBones = true;
};

} // namespace rocks
