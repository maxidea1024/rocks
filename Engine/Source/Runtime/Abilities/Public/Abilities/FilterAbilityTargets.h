#pragma once

#include <Abilities/AbilityTargetData.h>
#include <Abilities/AbilityTargetFilter.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// data에서 filter에 맞는 것만 담은 새 목록이다(UE FilterTargetData — Docs/Design/Abilities 7.3절).
// 능력 안에서는 Ability::FilterTargets를 부른다. self는 filter.self가 가리키는 자신이다.
//
// 사라진 Actor는 filter와 상관없이 뺀다. Actor가 없는 HitResult(벽)는 filter의 self나
// requiredClass를 정했으면 맞지 않는 것으로 본다. AbilityTargetLocation과 게임이 만든 항목은 그대로
// 담는다.
//
// 오류: requiredClass가 등록되지 않은 클래스면 NotFound, Actor의 클래스가 아니면 InvalidArgument,
// 베낄 수 없는 항목이 있으면 Unsupported, 할당 실패.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_ABILITIES_API Result<AbilityTargetData>
FilterAbilityTargets(World& world, const AbilityTargetData& data, const AbilityTargetFilter& filter,
                     ObjectHandle self) noexcept;

} // namespace rocks
