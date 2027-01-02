#pragma once

#include "SavedFields.h"
#include "SavedWorld.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

} // namespace rocks

// 지금 World에 있는 Actor 하나의 처음 값을 쥐고 달라진 저장 필드를 담는 일이다(Docs/Design/
// SaveGame.ko.md 7.1절 SV-D25). 레벨이 준 Actor와 자식 Actor가 함께 쓴다.
namespace rocks::world_save {

// 저장 필드가 있는 객체 하나의 기준이다. handle 대신 이름 경로로 다시 찾는다(스크립트를 다시
// 읽으면 객체가 새로 만들어진다).
struct TrackedObject {
    explicit TrackedObject(Allocator& allocator) noexcept : path(allocator), baseline(allocator) {
    }

    String path;
    TypeId type;
    Array<SavedFieldHash> baseline;
    // 마지막으로 물었을 때 저장할 필드가 있었는지다(SV-D39).
    bool isUsed = false;
};

// actor와 그 Component 가운데 저장 필드가 있는 것을 처음 값과 함께 out에 적는다. restored는 방금
// 되돌린 값이다(없으면 null). 객체 하나를 담지 못해도 나머지는 담고 그 오류를 돌려준다.
Result<void> TrackSavedObjects(Allocator& allocator, World& world, ObjectHandle actor,
                               const Guid& entity, const SavedActor* restored,
                               Array<TrackedObject>& out) noexcept;

// 달라진 값을 out에 담는다. before(앞서 담은 상태, 없으면 null)에서는 읽지 못한 객체와 지금 없는
// 객체의 기록을 이어 간다. 결과는 지금 저장할 필드가 하나라도 있는지다. 실패는 할당뿐이다.
Result<bool> CaptureTrackedObjects(Allocator& allocator, World& world, ObjectHandle actor,
                                   const Guid& entity, Span<TrackedObject> tracked,
                                   const SavedActor* before, SavedActor& out) noexcept;

} // namespace rocks::world_save
