#pragma once

#include <AbilityCues/CueAttach.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 연출을 놓을 자리다(UE FGameplayCueNotify_PlacementInfo — Docs/Design/Abilities 8.4절). 신호에
// 위치가 있으면 그 자리이고, 없으면 대상의 socket이다.
//
// 예(손에 붙은 불): socket = hand_r, attach = Target
ROCKS_STRUCT()
struct CuePlacement {
    ROCKS_GENERATED_BODY()

    // 대상의 소켓이나 뼈다. 비면 대상 컴포넌트의 자리다.
    ROCKS_PROPERTY(Edit, Category = "Placement") Name socket {};
    ROCKS_PROPERTY(Edit, Category = "Placement") CueAttach attach = CueAttach::None;
    // 켜면 회전이 늘 rotation이다. 붙인 뒤에도 대상을 따라 돌지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Placement") bool overrideRotation = false;
    ROCKS_PROPERTY(Edit, Category = "Placement") Rotator<double> rotation {};
    // 켜면 크기가 늘 scale이다. 붙인 뒤에도 대상을 따라 커지지 않는다. 끄면 대상의 크기를 따른다.
    ROCKS_PROPERTY(Edit, Category = "Placement") bool overrideScale = true;
    ROCKS_PROPERTY(Edit, Category = "Placement") Vec3d scale { 1.0, 1.0, 1.0 };
};

} // namespace rocks
