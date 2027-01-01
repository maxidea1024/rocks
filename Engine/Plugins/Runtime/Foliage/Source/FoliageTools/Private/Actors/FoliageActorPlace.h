#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

struct FoliageInstance;
class World;

// 칸의 월드 변환이 cell일 때 instance로 놓은 Actor의 월드 변환이다. 늘리고 돌린 칸이면 기울어지는
// 부분을 버리고 위치, 회전, 크기를 따로 구한다.
Transform FoliageActorTransform(const Transform& cell, const FoliageInstance& instance) noexcept;

// 칸(FoliageCellComponent)의 표가 entity로 적은 Actor다. World에 없으면 null이다.
ObjectHandle ResolveFoliageActor(World& world, ObjectHandle cell, Guid entity) noexcept;

// actor를 place로 옮긴다. 뿌리가 없는 Actor는 자리가 없으므로 그대로 두고 성공이다. 오류:
// World::With와 SceneComponent::SetWorldTransform의 오류.
Result<void> MoveFoliageActor(World& world, ObjectHandle actor, const Transform& place) noexcept;

// 월드 층(Actor::WorldLayers)을 out 뒤에 복사한다. 오류: 할당 실패.
Result<void> CopyFoliageLayers(Span<const SoftObjectRef<Object>> layers,
                               Array<SoftObjectRef<Object>>& out) noexcept;

// actor가 레벨에 저장되는 Actor인지다. 게임 중에 만들었거나 편집기가 잠시 보이는 것은 거짓이다.
bool IsSavedFoliageActor(World& world, ObjectHandle actor) noexcept;

// actor의 칸을 고친 것이 레벨에 저장되는지다. 프리팹에서 온 칸은 거짓이다. 프리팹과 그 override는
// 칸의 식생을 담지 않는다.
bool IsSavedFoliageCell(World& world, ObjectHandle actor) noexcept;

} // namespace rocks
