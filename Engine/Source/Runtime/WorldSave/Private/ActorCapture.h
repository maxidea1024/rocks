#pragma once

#include "SavedWorld.h"

#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class ConstructionContext;
class World;

} // namespace rocks

// Actor 하나의 상태를 읽고 쓰는 일이다. 레벨이 준 Actor와 게임이 만든 Actor가 함께 쓴다.
namespace rocks::world_save {

// 루트의 World 위치다. 부착과 Mobility는 보지 않는다. 루트가 없거나 위치를 Transform으로 나타낼 수
// 없으면(shear) 거짓이다.
bool MeasureRootWorld(World& world, ObjectHandle actor, Transform& out) noexcept;

// 부모 없는 Movable 루트의 World 위치다. 그런 루트가 아니면 거짓이다.
bool MeasureFreeRoot(World& world, ObjectHandle actor, Transform& out) noexcept;

// actor와 그 Component의 handle이다(Actor가 먼저).
Result<void> ListObjects(World& world, ObjectHandle actor, Array<ObjectHandle>& out) noexcept;

// actor의 저장 필드와 루트 위치를 모두 담는다. 게임이 붙인 Component와 지금 저장할 필드가 없는
// Component는 뺀다. 담지 못한 객체는 Error 로그를 남기고 건너뛴다. 실패는 할당뿐이다.
Result<void> CaptureWholeActor(Allocator& allocator, World& world, ObjectHandle actor,
                               const Guid& entity, SavedActor& out) noexcept;

// saved의 값을 공개 전 actor와 그 Component에 쓴다. 쓸 수 없는 객체의 값은 로그를 남기고 saved에서
// 뺀다. 지금 없는 객체의 값은 그대로 둔다. 실패는 transaction을 이어 갈 수 없을 때뿐이다.
Result<void> ApplySavedActor(Allocator& allocator, ConstructionContext& transaction,
                             ObjectHandle actor, const Guid& entity, SavedActor& saved) noexcept;

// saved의 값을 되돌린 객체마다 World에 알린다(World::NotifySavedValuesRestored). actor가 World에
// 들어온 뒤, 깨어나기 전에 부른다.
void NotifyRestoredObjects(World& world, ObjectHandle actor, const SavedActor& saved) noexcept;

} // namespace rocks::world_save
