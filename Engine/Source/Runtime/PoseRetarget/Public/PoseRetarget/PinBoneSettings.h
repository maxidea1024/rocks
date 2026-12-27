#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <PoseRetarget/PinBonePair.h>
#include <PoseRetarget/PinRotationMode.h>
#include <PoseRetarget/PinTranslationMode.h>
#include <PoseRetarget/RetargetSide.h>

namespace rocks {

// 본을 다른 본에 맞추는 step의 설정이다(Docs/Design/PoseRetarget 4.3절 — UE
// FIKRetargetPinBoneOpSettings). IK 본이나 소품 본을 손에 붙일 때 쓴다.
ROCKS_STRUCT()
struct PinBoneSettings {
    ROCKS_GENERATED_BODY()

    explicit PinBoneSettings(Allocator& allocator) noexcept : pins(allocator) {
    }

    // 적은 차례대로 맞춘다. 뒤의 짝은 앞의 짝이 옮긴 결과를 본다.
    ROCKS_PROPERTY(Edit, Category = "Bones") Array<PinBonePair> pins;
    ROCKS_PROPERTY(Edit, Category = "Bones") RetargetSide fromSide = RetargetSide::Target;

    ROCKS_PROPERTY(Edit, Category = "Channels") bool copiesTranslation = true;
    ROCKS_PROPERTY(Edit, Category = "Channels", EnableIf = "copiesTranslation")
    PinTranslationMode translationMode = PinTranslationMode::Position;
    ROCKS_PROPERTY(Edit, Category = "Channels") bool copiesRotation = true;
    ROCKS_PROPERTY(Edit, Category = "Channels", EnableIf = "copiesRotation")
    PinRotationMode rotationMode = PinRotationMode::Rotation;
    // 원본에는 크기가 없으므로 대상의 본에서만 복사한다.
    ROCKS_PROPERTY(Edit, Category = "Channels") bool copiesScale = true;
    // 거짓이면 아래의 본들은 메시에서 제자리에 남는다.
    ROCKS_PROPERTY(Edit, Category = "Channels") bool movesChildren = false;

    // 복사할 회전(rotationMode)의 축으로 더한다. copiesRotation이 꺼져 있어도 이 축이다. 복사하지
    // 않는 항목에는 듣지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Offset", Units = "Centimeters")
    Vec3 localOffset = Vec3::Zero();
    ROCKS_PROPERTY(Edit, Category = "Offset") Quatd localRotationOffset = Quatd::Identity();
    // 메시의 원점을 중심으로 돌린 뒤 옮긴다.
    ROCKS_PROPERTY(Edit, Category = "Offset", Units = "Centimeters")
    Vec3 globalOffset = Vec3::Zero();
    ROCKS_PROPERTY(Edit, Category = "Offset") Quatd globalRotationOffset = Quatd::Identity();
    // 복사한 크기에 곱한다.
    ROCKS_PROPERTY(Edit, Category = "Offset") Vec3 scaleOffset = Vec3::One();
};

} // namespace rocks
