#pragma once

#include <Core/Math/Vector3.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 조준이 시작하는 자리다(UE FGameplayAbilityTargetingLocationInfo — Docs/Design/Abilities 7.4절).
//
// 사용 예(총구에서 쏜다):
//   AbilityTargetSource source;
//   source.object = rifleMesh;
//   source.socket = muzzleName;
ROCKS_STRUCT()
struct AbilityTargetSource {
    ROCKS_GENERATED_BODY()

    // Actor나 SceneComponent다. null이면 능력의 몸 Actor다.
    ROCKS_NATIVE() ObjectHandle object {};
    // object의 socket이다. object가 Actor면 이 socket을 가진 첫 컴포넌트의 것이다. 비면 object의
    // 자리다.
    ROCKS_PROPERTY(Edit, Category = "Source") Name socket;
    // 그 자리의 방향으로 더 옮긴다(cm).
    ROCKS_PROPERTY(Edit, Category = "Source") Vec3d offset {};
};

} // namespace rocks
