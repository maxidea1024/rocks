#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <EditorBackend/WorldEditing/ActorDuplicate.h>
#include <EditorBackend/WorldEditing/PlacedPrefabs.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::editor {

// 복제하지 못하는 Actor 하나다.
struct ActorDuplicateRefused {
    ObjectHandle actor{};
    ActorDuplicateRefusal reason = ActorDuplicateRefusal::None;
    // reason이 PrefabInstance일 때의 자세한 까닭이다. 모르면 None이다.
    PlacedPrefabRefusal placed = PlacedPrefabRefusal::None;
};

// 고른 Actor를 복제할 것과 못 할 것으로 나눈 것이다. 둘 다 고른 차례이고 같은 Actor가 둘 있지
// 않다.
struct ActorDuplicatePlan {
    explicit ActorDuplicatePlan(Allocator& allocator) noexcept
        : actors(allocator), refused(allocator) {
    }

    Array<ObjectHandle> actors;
    Array<ActorDuplicateRefused> refused;
    // actors에 놓은 prefab 인스턴스의 Actor가 있는지다. 그 사본은 통째로만 옮길 수 있다.
    bool hasInstances = false;
};

// actors를 복제할 것과 못 할 것으로 나눠 out에 쓴다(Docs/Design/RocksStrata/
// 61-DuplicateCommand.ko.md 61.3절). DuplicateActorsRecorded는 하나라도 못 하면 전체를 거부하므로,
// 되는 것만 복제하려면 먼저 부른다.
//
// - 같은 Actor는 처음 것만 쓴다.
// - 혼자서는 복제할 수 없는 Actor(ClassRefuses)도 함께 고른 Actor의 일부이면 out.actors에 든다.
//   일부의 일부도 본다(Actor::AppendDuplicateParts).
// - 일부가 prefab 인스턴스의 것이거나 저장하지 않는 것이면 그 주인을 같은 까닭으로 거부한다.
//
// - 놓은 prefab 인스턴스의 Actor는 인스턴스의 지금 상태를 기록할 수 있는지 떠 본다. 못 하면 그
//   인스턴스의 Actor를 모두 PrefabInstance로 거부하고 까닭을 placed에 준다. 값이 드는 일이므로
//   메뉴를 켜고 끄는 데에는 CheckActorDuplicate를 쓴다.
//
// World를 바꾸지 않는다. 두 Actor가 같은 Actor를 일부라고 하는 것 같은 잘못된 데이터는 보지
// 않는다. 그런 목록은 DuplicateActorsRecorded가 거부한다.
//
// 사용 예:
//   ActorDuplicatePlan plan(allocator);
//   if (PlanActorDuplicate(world, selected, plan) && !plan.actors.IsEmpty()) {
//       copies = ... DuplicateActorsRecorded(history, world, plan.actors.View(), ...);
//   }
//
// 오류(out은 비어 있다): CheckActorDuplicate와 AppendDuplicateParts의 오류, 할당 실패.
//
// 스레드: World 게임 스레드 전용이다.
ROCKS_EDITORBACKEND_API Result<void>
PlanActorDuplicate(World& world, Span<const ObjectHandle> actors, ActorDuplicatePlan& out) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
