#pragma once

#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 소유 Actor의 속도(cm/s)를 읽는다(UE AActor::GetVelocity — Docs/Design/Plume/08-Simulation/
// 08.22-Pu5hWorldAndComponent.ko.md 8.22.12절 PU5h3b1). 효과 컴포넌트 활성(warmup 첫 tick용)과
// subsystem phase 항목(첫 tick 전)이 같은 규칙으로 읽는다.
// 오류: Actor가 아니거나 사라짐은 With의 오류, 유한하지 않은 속도는 InvalidArgument.
Result<Vec3d> ReadOwnerVelocity(World& world, ObjectHandle actor) noexcept;

} // namespace rocks
