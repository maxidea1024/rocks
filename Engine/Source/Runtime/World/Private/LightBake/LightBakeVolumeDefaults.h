#pragma once

#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <World/Primitives/BoxComponent.h>

// 굽기 볼륨 Actor root 상자의 기본값(Docs/Design/Ignis 14.8.2절)이다. 이름 있는 namespace라 유니티
// 빌드에서 겹치지 않는다.
namespace rocks::light_bake_volume_defaults {

// root 상자 반폭(cm)이다(UE 기본 brush 200 cm 정육면체의 반).
inline constexpr double BoundsHalfExtent = 100.0;

// 영역 형상일 뿐이라 충돌하지 않는다.
inline constexpr const char* BoundsCollisionProfileName = "NoCollision";

// 상자를 영역 형상으로 둔다: 반폭 BoundsHalfExtent, 충돌 없음, 게임에서 숨김, Static. 오류: setter
// 오류를 그대로 돌려준다.
inline Result<void> ApplyBounds(BoxComponent& box) noexcept {
    if (auto profile = box.SetCollisionProfileName(StringView(BoundsCollisionProfileName));
        !profile) {
        return profile;
    }

    if (auto extent = box.SetBoxExtent(Vec3d(BoundsHalfExtent, BoundsHalfExtent, BoundsHalfExtent));
        !extent) {
        return extent;
    }

    box.SetHiddenInGame(true, false);
    box.SetMobility(ComponentMobility::Static);
    return Result<void>::Success();
}

} // namespace rocks::light_bake_volume_defaults
